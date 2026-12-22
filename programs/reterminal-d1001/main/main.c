#include <assert.h>
#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "d1001_board.h"
#include "d1001_fs.h"
#include "d1001_hot_push.h"
#include "d1001_wifi.h"
#include "esp_async_memcpy.h"
#include "esp_cache.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_ops.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "sdkconfig.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "display_move.h"
#include "hot_state.h"
#include "inputs.h"
#include "pocket/audio.h"
#include "pocket/d1001.h"
#include "pocket/device.h"
#include "pocket/display_esp_dpi.h"
#include "pocket/guest_idf.h"
#include "pocket/http_esp.h"
#include "pocket/package_source.h"
#include "pocket/runner.h"
#include "pocket/screen_geometry.h"
#include "pocket/worker_esp.h"
#include "pocket/worker_ui.h"
#include "pocket_quickjs_abi.h"
#include "packages.h"
#include "pocket_profile.h"
#include "worker_package.h"
#include "pocketjs/esp32p4_ppa_lanes.h"
#include "pocketjs/esp32p4_ppa_status.h"
#include "pocketjs_bundle_app.h"

#define D1001_PRESENT_SCALE 1U
#define D1001_GUEST_HEAP (8U * 1024U * 1024U)
#define D1001_GUEST_STACK (192U * 1024U)
#define D1001_GUEST_STACK_LIMIT (144U * 1024U)
#define D1001_HOT_OPERATION_TIMEOUT_MS 10000U

static const char *TAG = "pocketjs_d1001";
static portMUX_TYPE rotate_mux = portMUX_INITIALIZER_UNLOCKED;

typedef struct {
  d1001_board_handles board;
  pocket_runtime *runtime;
  pocket_guest_idf *guest;
  pocket_render_esp_ppa *renderers[2];
  pocketjs_esp32p4_ppa_t *ppa[2];
  pocketjs_esp32p4_ppa_lanes_t *lanes;
  pocket_display_esp_dpi *display;
  async_memcpy_handle_t copy;
  size_t strip_bytes;
  bool landscape;
  volatile bool rotate_pending;
  volatile bool rotate_landscape;
  pocket_runner_t *runner;
  pocket_http_esp *http;
  pocket_worker_node http_node;
  pocket_worker_esp *worker;
  pocket_worker_ui *worker_ui;
  uint32_t worker_generation;
  bool hot_started;
  TaskHandle_t app_task;
  SemaphoreHandle_t hot_request_lock;
  SemaphoreHandle_t hot_done;
  volatile uint32_t hot_operation;
  d1001_hot_phase hot_phase;
  esp_err_t hot_result;
  d1001_inputs inputs;
  d1001_package package;
} d1001_host;

static esp_err_t create_display(d1001_host *host) {
  const uint32_t width = d1001_screen_raster_width(host->landscape);
  const uint32_t height = d1001_screen_raster_height(host->landscape);
  const uint32_t strip_rows = d1001_screen_strip_rows(host->landscape);
  host->strip_bytes = (size_t)width * strip_rows * 2U;
  const pocket_display_esp_dpi_config display_config = {
      .struct_size = sizeof(display_config),
      .framebuffer = host->board.framebuffer,
      .panel_width = D1001_PANEL_WIDTH,
      .panel_height = D1001_PANEL_HEIGHT,
      .role = POCKET_DISPLAY_ROLE_PRIMARY,
      .width = width,
      .height = height,
      .turned = host->landscape,
      .scale = D1001_PRESENT_SCALE,
      .origin_x = 0,
      .origin_y = 0,
      .strip_rows = strip_rows,
      .row_alignment = 4,
      .frame_buffer_budget = 2U * host->strip_bytes,
      .copy = host->copy,
      .move_copy = host->copy,
  };
  host->display = pocket_display_esp_dpi_create(&display_config);
  if (host->display == NULL)
    return ESP_ERR_NO_MEM;
  if (pocket_display_esp_dpi_buffer_bytes(host->display) !=
          2U * host->strip_bytes ||
      2U * host->strip_bytes > 128U * 1024U) {
    pocket_display_esp_dpi_destroy(host->display);
    host->display = NULL;
    return ESP_ERR_INVALID_SIZE;
  }
  ESP_LOGI(TAG, "raster %ux%u, logical %ux%u at density 2, strips 2 x %u bytes",
           (unsigned)width, (unsigned)height,
           (unsigned)d1001_screen_logical_width(host->landscape),
           (unsigned)d1001_screen_logical_height(host->landscape),
           (unsigned)host->strip_bytes);
  return ESP_OK;
}

static void start_display(d1001_host *host) {
  ESP_ERROR_CHECK(d1001_board_init(&host->board));
  const size_t frame_bytes =
      D1001_PANEL_WIDTH * D1001_PANEL_HEIGHT * sizeof(uint16_t);
  memset(host->board.framebuffer, 0, frame_bytes);
  ESP_ERROR_CHECK(esp_cache_msync(host->board.framebuffer, frame_bytes,
                                  ESP_CACHE_MSYNC_FLAG_DIR_C2M));
  ESP_ERROR_CHECK(esp_lcd_panel_disp_on_off(host->board.panel, true));
  ESP_ERROR_CHECK(d1001_board_backlight_set(100));

  async_memcpy_config_t copy_config = ASYNC_MEMCPY_DEFAULT_CONFIG();
  copy_config.backlog = 12;
  copy_config.dma_burst_size = 64;
  ESP_ERROR_CHECK(esp_async_memcpy_install_gdma_axi(&copy_config, &host->copy));
  ESP_ERROR_CHECK(create_display(host));
}

static bool network_online(void *context) {
  (void)context;
  return d1001_wifi_online();
}

static void start_worker_http(d1001_host *host) {
  if (host->http != NULL)
    return;
  const pocket_http_esp_config config = {
      .struct_size = sizeof(config),
      .online = network_online,
      .memory_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
      .task_stack_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
      .task_core = 1,
      /* The request task emits facts consumed by the worker. Keep it above
       * the worker (priority 3) so an early error cannot make close(BUSY)
       * starve the task before it publishes SLOT_DONE. */
      .task_priority = 4,
  };
  host->http = pocket_http_esp_create(&config);
  assert(host->http != NULL);
  host->http_node = (pocket_worker_node){
      .struct_size = sizeof(host->http_node),
      .kind = POCKET_WORKER_HTTP,
      .name = "http",
      .driver = pocket_http_esp_driver(host->http),
  };
}

static bool package_has_feature(const d1001_package *package, const char *name) {
  bool enabled = false;
  return pocket_idf_package_feature(&package->facts, name, &enabled) ==
             POCKET_PACKAGE_OPEN_OK &&
         enabled;
}

static void before_tick(void *context) {
  d1001_host *host = context;
  if (host->worker_ui != NULL)
    assert(pocket_worker_ui_latch(host->worker_ui) == POCKET_WORKER_OK);
  if (package_has_feature(&host->package, "audio.pcm"))
    pocket_audio_latch();
}

static void rotation_requested(void *context, bool landscape) {
  d1001_host *host = context;
  taskENTER_CRITICAL(&rotate_mux);
  host->rotate_landscape = landscape;
  host->rotate_pending = true;
  taskEXIT_CRITICAL(&rotate_mux);
  xTaskNotifyGive(host->app_task);
}

static void interrupt_guest(void *context) {
  d1001_host *host = context;
  if (host->guest != NULL)
    pocket_guest_idf_interrupt(host->guest);
}

static esp_err_t start_guest(d1001_host *host) {
  esp_err_t err = pocket_audio_setup(host->board.system_i2c);
  if (err != ESP_OK)
    return err;
  pocket_runtime_config config = {
      .struct_size = sizeof(config),
      .host_abi = pocket_profile.host_abi,
      .tick_hz = pocket_profile.tick_hz,
      .heap_limit = D1001_GUEST_HEAP,
      .frame_buffer_budget = 2U * host->strip_bytes,
      .profile = pocket_profile.facts,
  };
  memcpy(config.profile_hash, pocket_profile.profile_hash, 32);
  host->runtime = pocket_runtime_create(&config);
  if (host->runtime == NULL)
    return ESP_ERR_NO_MEM;

  const pocket_guest_idf_config guest_config = {
      .heap_limit = D1001_GUEST_HEAP,
      .stack_limit = D1001_GUEST_STACK_LIMIT,
      .prefer_psram = true,
  };
  host->guest = pocket_guest_idf_create(&guest_config);
  if (host->guest == NULL)
    return ESP_ERR_NO_MEM;
  if (pocket_runtime_set_guest(host->runtime, pocket_guest_idf_vtable(),
                               host->guest) != POCKET_STATUS_OK)
    return ESP_FAIL;
  if (pocket_runtime_set_package_source(
          host->runtime, pocket_memory_package_vtable(),
          &host->package.source) != POCKET_STATUS_OK)
    return ESP_FAIL;
  err = d1001_inputs_init(&host->board, host->runtime, &host->inputs);
  if (err != ESP_OK)
    return err;
  d1001_screen_set_rotation_callback(host->inputs.screen, rotation_requested,
                                     host);

  JSContext *realm = pocket_guest_idf_context(host->guest);
  if (realm == NULL)
    return ESP_ERR_INVALID_STATE;
  if (package_has_feature(&host->package, "audio.pcm")) {
    err = pocket_audio_install(realm);
    if (err != ESP_OK)
      return err;
  }
  if (package_has_feature(&host->package, "data.fs")) {
    err = d1001_fs_install(realm);
    if (err != ESP_OK)
      return err;
  }
  if (package_has_feature(&host->package, "system.device")) {
    err = pocket_device_install(realm);
    if (err != ESP_OK)
      return err;
  }
  err = d1001_wifi_install(realm);
  if (err != ESP_OK)
    return err;
  err = d1001_panel_install(realm, &host->board);
  if (err != ESP_OK)
    return err;

  const char *worker_source = NULL;
  size_t worker_source_size = 0;
  const uint8_t *worker_bytecode = NULL;
  size_t worker_bytecode_size = 0;
  (void)d1001_package_worker(&host->package, &worker_source,
                             &worker_source_size);
  (void)d1001_package_worker_bytecode(&host->package, &worker_bytecode,
                                      &worker_bytecode_size);
  if (worker_source != NULL || worker_bytecode != NULL) {
    const pocket_worker_esp_config worker_config = {
        .struct_size = sizeof(worker_config),
        .generation = ++host->worker_generation,
        .nodes = &host->http_node,
        .node_count = 1,
        .source = worker_source,
        .source_size = worker_source_size,
        .bytecode = worker_bytecode,
        .bytecode_size = worker_bytecode_size,
        .engine_abi = POCKET_QUICKJS_ENGINE_ABI_ESP_IDF_QUICKJS_NG_0_14_0,
        .heap_limit = 1024U * 1024U,
        .stack_limit = 16U * 1024U,
        .task_stack_size = 24U * 1024U,
        .task_core = 1,
        .task_priority = 3,
        .defer_turns = true,
        .heap_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
        .task_stack_caps = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT,
    };
    err = pocket_worker_esp_start(&worker_config, &host->worker);
    if (err != ESP_OK)
      return err;
    host->worker_ui = pocket_worker_ui_attach(
        realm, pocket_worker_esp_core(host->worker));
    if (host->worker_ui == NULL)
      return ESP_ERR_NO_MEM;
  }

  const pocket_ppa_config ppa_config = {
      .struct_size = sizeof(ppa_config),
      .scale = pocket_profile.facts->display->raster_density,
      .min_fill_pixels = 1024,
      .min_blend_pixels = 256,
      .min_srm_pixels = 256,
      .mask_budget = host->strip_bytes / 2U,
  };
  for (size_t i = 0; i < 2U; ++i) {
    err = pocketjs_esp32p4_ppa_create(&host->ppa[i]);
    if (err != ESP_OK)
      return err;
    host->renderers[i] = pocket_render_esp_ppa_create(
        &ppa_config, pocketjs_esp32p4_ppa_status_ops(host->ppa[i]));
    if (host->renderers[i] == NULL)
      return ESP_ERR_NO_MEM;
  }
  err = pocketjs_esp32p4_ppa_lanes_create(host->renderers[0],
                                          host->renderers[1], 1, 4,
                                          &host->lanes);
  if (err != ESP_OK)
    return err;
  const pocket_renderer_id renderer = pocket_runtime_add_renderer(
      host->runtime, pocketjs_esp32p4_ppa_lanes_vtable(), host->lanes);
  if (renderer == POCKET_RENDERER_INVALID)
    return ESP_FAIL;
  d1001_move_tracker_init();
  if (pocket_runtime_add_display(host->runtime,
                                 d1001_move_tracker_vtable(), host->display,
                                 renderer) != POCKET_STATUS_OK)
    return ESP_FAIL;

  const int32_t boot = pocket_runtime_boot(host->runtime);
  if (boot != POCKET_STATUS_OK) {
    ESP_LOGE(TAG, "boot status=%" PRId32 ": %s", boot,
             pocket_guest_idf_error(host->guest));
    return ESP_FAIL;
  }
  if (host->worker != NULL)
    pocket_worker_esp_resume(host->worker);

  pocket_runner_config_t runner_config;
  pocket_runner_config_defaults(&runner_config);
  runner_config.task_stack_bytes = D1001_GUEST_STACK;
  runner_config.task_stack_caps = MALLOC_CAP_SPIRAM;
  runner_config.task_core = 0;
  runner_config.before_tick = before_tick;
  runner_config.interrupt = interrupt_guest;
  runner_config.user_data = host;
  return pocket_runner_start(host->runtime, &runner_config, &host->runner);
}

static void stop_guest(d1001_host *host) {
  if (host->runner != NULL) {
    while (pocket_runner_stop(host->runner) == ESP_ERR_TIMEOUT)
      vTaskDelay(pdMS_TO_TICKS(10));
    host->runner = NULL;
  }
  if (host->worker_ui != NULL) {
    pocket_worker_ui_detach(host->worker_ui);
    host->worker_ui = NULL;
  }
  if (host->worker != NULL) {
    while (pocket_worker_esp_stop(host->worker, 1000) == ESP_ERR_TIMEOUT)
      vTaskDelay(pdMS_TO_TICKS(10));
    host->worker = NULL;
  }
  pocket_audio_teardown();
  if (package_has_feature(&host->package, "data.fs"))
    d1001_fs_teardown();
  d1001_panel_teardown();
  if (host->runtime != NULL) {
    pocket_runtime_destroy(host->runtime);
    host->runtime = NULL;
  }
  if (host->guest != NULL) {
    pocket_guest_idf_destroy(host->guest);
    host->guest = NULL;
  }
  if (host->lanes != NULL) {
    pocketjs_esp32p4_ppa_lanes_destroy(host->lanes);
    host->lanes = NULL;
  }
  for (size_t i = 0; i < 2U; ++i) {
    if (host->renderers[i] != NULL)
      pocket_render_esp_ppa_destroy(host->renderers[i]);
    if (host->ppa[i] != NULL)
      pocketjs_esp32p4_ppa_destroy(host->ppa[i]);
  }
  memset(host->renderers, 0, sizeof host->renderers);
  memset(host->ppa, 0, sizeof host->ppa);
  memset(&host->inputs, 0, sizeof host->inputs);
  pocket_display_esp_dpi_destroy(host->display);
  host->display = NULL;
}

static void select_package_internal(d1001_host *host);

#if CONFIG_D1001_HOT_PUSH
static esp_err_t run_hot_operation(d1001_host *host, uint32_t operation) {
  if (operation != 1U && operation != 2U)
    return ESP_ERR_INVALID_ARG;
  if (host->app_task == NULL || host->hot_request_lock == NULL)
    return ESP_ERR_INVALID_STATE;
  if (xSemaphoreTake(host->hot_request_lock, portMAX_DELAY) != pdTRUE)
    return ESP_ERR_INVALID_STATE;
  esp_err_t result = ESP_ERR_INVALID_STATE;
  /* A repeated stop is idempotent; the phase machine leaves an already
   * stopped runtime alone. A timed-out completion semaphore is intentionally
   * left for the app task to release; a later request cleans it up. */
  if (host->hot_operation == 0U) {
    if (host->hot_done != NULL) {
      vSemaphoreDelete(host->hot_done);
      host->hot_done = NULL;
    }
    host->hot_done = xSemaphoreCreateBinary();
    if (host->hot_done == NULL) {
      result = ESP_ERR_NO_MEM;
    } else {
      host->hot_result = ESP_OK;
      host->hot_operation = operation;
      xTaskNotifyGive(host->app_task);
      if (xSemaphoreTake(host->hot_done,
                         pdMS_TO_TICKS(D1001_HOT_OPERATION_TIMEOUT_MS)) ==
          pdTRUE) {
        vSemaphoreDelete(host->hot_done);
        host->hot_done = NULL;
        result = host->hot_result;
      } else {
        result = ESP_ERR_TIMEOUT;
      }
    }
  }
  xSemaphoreGive(host->hot_request_lock);
  return result;
}

static esp_err_t stop_hot_push(void *context) {
  return run_hot_operation(context, 1U);
}

static esp_err_t restart_hot_push(void *context) {
  return run_hot_operation(context, 2U);
}
#endif

static void start_hot_push(d1001_host *host) {
#if CONFIG_D1001_HOT_PUSH
  if (host->hot_started || !d1001_wifi_online())
    return;
  const d1001_hot_push_config config = {
      .facts = pocket_profile.facts,
      .host_abi = pocket_profile.host_abi,
      .profile_hash = pocket_profile.profile_hash,
      .context = host,
      .stop = stop_hot_push,
      .restart = restart_hot_push,
  };
  const esp_err_t status = d1001_hot_push_start(&config);
  if (status != ESP_OK)
    ESP_LOGW(TAG, "hot push unavailable: %s", esp_err_to_name(status));
  host->hot_started = true;
#else
  (void)host;
#endif
}

static void log_framebuffer_sample(const d1001_host *host) {
  const size_t frame_bytes =
      D1001_PANEL_WIDTH * D1001_PANEL_HEIGHT * sizeof(uint16_t);
  ESP_ERROR_CHECK(esp_cache_msync(host->board.framebuffer, frame_bytes,
                                  ESP_CACHE_MSYNC_FLAG_DIR_M2C));
  const uint16_t *fb = host->board.framebuffer;
  ESP_LOGI(TAG,
           "framebuffer_rgb565 (0,0)=%04x (128,128)=%04x (400,100)=%04x (796,1276)=%04x",
           fb[0], fb[128U * D1001_PANEL_WIDTH + 128U],
           fb[100U * D1001_PANEL_WIDTH + 400U],
           fb[1276U * D1001_PANEL_WIDTH + 796U]);
  uint32_t different_pairs = 0;
  for (uint32_t y = 0; y < D1001_PANEL_HEIGHT; ++y) {
    for (uint32_t x = 0; x < D1001_PANEL_WIDTH; x += 2U) {
      const uint16_t *pair = fb + (size_t)y * D1001_PANEL_WIDTH + x;
      if (pair[0] != pair[1])
        ++different_pairs;
    }
  }
  ESP_LOGI(TAG, "high_res_even_pairs_different=%" PRIu32, different_pairs);
}

typedef struct {
  d1001_host *host;
  SemaphoreHandle_t done;
} package_selection_work;

static void select_package_task(void *context) {
  package_selection_work *work = context;
  d1001_package_release(&work->host->package);
  d1001_package_select_for(&work->host->package, work->host->landscape);
  xSemaphoreGive(work->done);
  vTaskDelete(NULL);
}

static void select_package_internal(d1001_host *host) {
  package_selection_work work = {
      .host = host,
      .done = xSemaphoreCreateBinary(),
  };
  assert(work.done != NULL);
  const BaseType_t created =
      xTaskCreate(select_package_task, "d1001_package", 16384, &work, 4, NULL);
  assert(created == pdPASS);
  xSemaphoreTake(work.done, portMAX_DELAY);
  vSemaphoreDelete(work.done);
}

/* Embedded fallback only has a portrait layout. Rotation and hot restart share
 * this guard so a landscape UI never boots against the portrait package. */
static void select_package_for_orientation(d1001_host *host) {
  select_package_internal(host);
  if (!d1001_should_force_portrait(host->landscape, host->package.external))
    return;
  ESP_LOGW(TAG, "landscape needs an installed package; staying portrait");
  host->landscape = false;
  d1001_screen_set_landscape(d1001_screen_get(), false);
  select_package_internal(host);
}

#if CONFIG_D1001_HOT_PUSH
static esp_err_t restart_runtime(d1001_host *host) {
  if (host->runtime != NULL || host->runner != NULL || host->display != NULL)
    stop_guest(host);
  host->hot_phase =
      d1001_hot_phase_apply(host->hot_phase, D1001_HOT_EVENT_RESTART_BEGIN);
  select_package_for_orientation(host);
  esp_err_t err = ESP_OK;
  if (package_has_feature(&host->package, "data.fs")) {
    err = d1001_fs_init(host->package.slot);
    if (err != ESP_OK)
      return err;
  }
  if (package_has_feature(&host->package, "system.device")) {
    err = pocket_device_setup();
    if (err != ESP_OK)
      return err;
  }
  err = create_display(host);
  if (err != ESP_OK)
    return err;
  return start_guest(host);
}
#endif

static void run_app(void *context) {
  static d1001_host host;
  host.app_task = xTaskGetCurrentTaskHandle();
#if CONFIG_D1001_HOT_PUSH
  host.hot_request_lock = xSemaphoreCreateMutex();
  assert(host.hot_request_lock != NULL);
#endif
  host.package = *(d1001_package *)context;
  start_display(&host);
  if (package_has_feature(&host.package, "system.device"))
    ESP_ERROR_CHECK(pocket_device_setup());
  d1001_wifi_start();
  start_worker_http(&host);
  ESP_ERROR_CHECK(start_guest(&host));
  ESP_LOGI(TAG, "app started");

  bool sample_pending = true;
  pocket_runner_stats_t last = {.struct_size = sizeof(last)};
  int64_t logged = esp_timer_get_time();
  for (;;) {
    (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(5000));
#if CONFIG_D1001_HOT_PUSH
    if (host.hot_operation != 0U) {
      const uint32_t operation = host.hot_operation;
      esp_err_t result = ESP_OK;
      if (operation == 1U) {
        host.hot_phase =
            d1001_hot_phase_apply(host.hot_phase, D1001_HOT_EVENT_STOP);
        if (host.runtime != NULL || host.runner != NULL ||
            host.display != NULL)
          stop_guest(&host);
        ESP_LOGI(TAG, "runtime stopped for hot push");
      } else if (operation == 2U) {
        result = restart_runtime(&host);
        if (result == ESP_OK) {
          host.hot_phase = d1001_hot_phase_apply(host.hot_phase,
                                                 D1001_HOT_EVENT_RESTART_OK);
          taskENTER_CRITICAL(&rotate_mux);
          const bool rotate_waiting = host.rotate_pending;
          taskEXIT_CRITICAL(&rotate_mux);
          if (rotate_waiting)
            xTaskNotifyGive(host.app_task);
          last = (pocket_runner_stats_t){.struct_size = sizeof(last)};
          logged = esp_timer_get_time();
          sample_pending = true;
          ESP_LOGI(TAG, "runtime restarted without chip reset");
        } else {
          host.hot_phase = d1001_hot_phase_apply(
              host.hot_phase, D1001_HOT_EVENT_RESTART_FAIL);
          stop_guest(&host);
          ESP_LOGE(TAG, "runtime restart failed: %s",
                   esp_err_to_name(result));
        }
      } else {
        result = ESP_ERR_INVALID_ARG;
      }
      host.hot_result = result;
      if (host.hot_done != NULL)
        (void)xSemaphoreGive(host.hot_done);
      /* Clear last: a timed-out waiter may still observe the completion. */
      host.hot_operation = 0U;
      continue;
    }
#endif
    /* A hot-push write owns the stopped guest. Never start a runtime between
     * stop and restart; a rotation requested now is serviced after restart. */
    if (d1001_hot_phase_active(host.hot_phase))
      continue;
    taskENTER_CRITICAL(&rotate_mux);
    const bool rotate_pending = host.rotate_pending;
    bool landscape = host.rotate_landscape;
    host.rotate_pending = false;
    taskEXIT_CRITICAL(&rotate_mux);
    if (rotate_pending) {
      stop_guest(&host);
      host.landscape = landscape;
      d1001_screen_set_landscape(d1001_screen_get(), landscape);
      /* Partition mmap/unmap disables flash caches, so it must run on an
       * internal-stack task rather than the PSRAM-backed runtime task. */
      select_package_for_orientation(&host);
      esp_err_t err = ESP_OK;
      /* stop_guest unbound data.fs; rebind it or the app loses its HA config. */
      if (package_has_feature(&host.package, "data.fs"))
        err = d1001_fs_init(host.package.slot);
      if (err == ESP_OK)
        err = create_display(&host);
      if (err == ESP_OK)
        err = start_guest(&host);
      if (err != ESP_OK) {
        ESP_LOGE(TAG, "runtime rotation failed: %s", esp_err_to_name(err));
        stop_guest(&host);
        continue;
      }
      last = (pocket_runner_stats_t){.struct_size = sizeof(last)};
      logged = esp_timer_get_time();
      sample_pending = true;
      ESP_LOGI(TAG, "runtime rotated without chip reset");
      continue;
    }
    start_hot_push(&host);
    if (host.runner == NULL)
      continue;

    pocket_runner_stats_t stats = {.struct_size = sizeof(stats)};
    ESP_ERROR_CHECK(pocket_runner_stats(host.runner, &stats));
    const int64_t now = esp_timer_get_time();
    const uint32_t frames = stats.frames - last.frames;
    const uint32_t dma_caps = MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL;
    const size_t dma_largest = heap_caps_get_largest_free_block(dma_caps);
    const size_t dma_free = heap_caps_get_free_size(dma_caps);
    const size_t dma_minimum = heap_caps_get_minimum_free_size(dma_caps);
    const d1001_move_stats moves = d1001_move_tracker_read();
    ESP_LOGI(TAG, "internal_dma_largest_free=%u free=%u minimum=%u bytes",
             (unsigned)dma_largest, (unsigned)dma_free,
             (unsigned)dma_minimum);
    ESP_LOGI(TAG,
             "frames=%" PRIu32 " fps=%.1f skipped=%" PRIu32
             " errors=%" PRIu32 " max_frame_ms=%.2f",
             stats.frames, frames * 1e6 / (double)(now - logged),
             stats.frames_skipped - last.frames_skipped,
             stats.frame_errors - last.frame_errors,
             stats.max_frame_us / 1000.0);
    ESP_LOGI(TAG, "moves_ok=%" PRIu32 " moves_unsupported=%" PRIu32
                  " move_errors=%" PRIu32 " move_pixels=%" PRIu64
                  " move_total_us=%" PRIu64 " move_max_us=%" PRIu32,
             moves.ok, moves.unsupported, moves.errors, moves.pixels,
             moves.total_us, moves.max_us);
    if (sample_pending) {
      log_framebuffer_sample(&host);
      sample_pending = false;
    }
    last = stats;
    logged = now;
  }
}

void app_main(void) {
  static d1001_package package;
  d1001_package_select(&package);
  if (package_has_feature(&package, "data.fs"))
    ESP_ERROR_CHECK(d1001_fs_init(package.slot));
  const BaseType_t created = xTaskCreatePinnedToCoreWithCaps(
      run_app, "pocketjs_d1001", D1001_GUEST_STACK, &package, 1, NULL, 0,
      MALLOC_CAP_SPIRAM);
  assert(created == pdPASS);
}
