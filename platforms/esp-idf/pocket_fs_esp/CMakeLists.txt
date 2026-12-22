# Ported from pocket-m5 pocket_system. Upstream pocketjs removed
# engine/host-services in 89162fb7 (#704), so fs.{c,h} and jscan.{c,h} are
# vendored unmodified from pocketjs@becc0e21b678384ec31efa2b4f8d0be3aeefad5f
# (MIT License) under src/vendor.
set(shared "${CMAKE_CURRENT_LIST_DIR}/src/vendor")

idf_component_register(
    SRCS
        "src/d1001_fs.c"
        "src/d1001_qjs.c"
        "src/d1001_slot.c"
        "${shared}/fs.c"
        "${shared}/jscan.c"
    INCLUDE_DIRS "include"
    PRIV_INCLUDE_DIRS "src" "${shared}"
    REQUIRES quickjs-ng
    PRIV_REQUIRES fatfs freertos log spi_flash vfs wear_levelling
    REQUIRED_IDF_TARGETS esp32p4
)

target_compile_options(${COMPONENT_LIB} PRIVATE -Wall -Wextra -Werror)
