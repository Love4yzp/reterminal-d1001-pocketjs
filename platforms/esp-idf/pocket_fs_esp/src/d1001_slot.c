#include "d1001_slot.h"

#include <stdint.h>
#include <string.h>

/* Compact FIPS 180-4 SHA-256 so slot derivation works identically on ESP-IDF 6.x
 * (which removed mbedtls/sha256.h in favor of PSA Crypto) and host C tests. */
static const uint32_t SHA256_K[64] = {
    0x428a2f98U, 0x71374491U, 0xb5c0fbcfU, 0xe9b5dba5U, 0x3956c25bU,
    0x59f111f1U, 0x923f82a4U, 0xab1c5ed5U, 0xd807aa98U, 0x12835b01U,
    0x243185beU, 0x550c7dc3U, 0x72be5d74U, 0x80deb1feU, 0x9bdc06a7U,
    0xc19bf174U, 0xe49b69c1U, 0xefbe4786U, 0x0fc19dc6U, 0x240ca1ccU,
    0x2de92c6fU, 0x4a7484aaU, 0x5cb0a9dcU, 0x76f988daU, 0x983e5152U,
    0xa831c66dU, 0xb00327c8U, 0xbf597fc7U, 0xc6e00bf3U, 0xd5a79147U,
    0x06ca6351U, 0x14292967U, 0x27b70a85U, 0x2e1b2138U, 0x4d2c6dfcU,
    0x53380d13U, 0x650a7354U, 0x766a0abbU, 0x81c2c92eU, 0x92722c85U,
    0xa2bfe8a1U, 0xa81a664bU, 0xc24b8b70U, 0xc76c51a3U, 0xd192e819U,
    0xd6990624U, 0xf40e3585U, 0x106aa070U, 0x19a4c116U, 0x1e376c08U,
    0x2748774cU, 0x34b0bcb5U, 0x391c0cb3U, 0x4ed8aa4aU, 0x5b9cca4fU,
    0x682e6ff3U, 0x748f82eeU, 0x78a5636fU, 0x84c87814U, 0x8cc70208U,
    0x90befffaU, 0xa4506cebU, 0xbef9a3f7U, 0xc67178f2U,
};

static uint32_t rotr(uint32_t value, uint32_t shift) {
  return (value >> shift) | (value << (32U - shift));
}

typedef struct {
  uint32_t state[8];
  uint64_t bit_len;
  uint8_t block[64];
  size_t block_len;
} sha256_ctx;

static void sha256_init(sha256_ctx *ctx) {
  ctx->state[0] = 0x6a09e667U;
  ctx->state[1] = 0xbb67ae85U;
  ctx->state[2] = 0x3c6ef372U;
  ctx->state[3] = 0xa54ff53aU;
  ctx->state[4] = 0x510e527fU;
  ctx->state[5] = 0x9b05688cU;
  ctx->state[6] = 0x1f83d9abU;
  ctx->state[7] = 0x5be0cd19U;
  ctx->bit_len = 0;
  ctx->block_len = 0;
}

static void sha256_compress(sha256_ctx *ctx, const uint8_t block[64]) {
  uint32_t w[64];
  for (size_t i = 0; i < 16U; ++i) {
    w[i] = ((uint32_t)block[i * 4U] << 24) |
           ((uint32_t)block[i * 4U + 1U] << 16) |
           ((uint32_t)block[i * 4U + 2U] << 8) |
           (uint32_t)block[i * 4U + 3U];
  }
  for (size_t i = 16U; i < 64U; ++i) {
    const uint32_t s0 = rotr(w[i - 15U], 7U) ^ rotr(w[i - 15U], 18U) ^
                        (w[i - 15U] >> 3U);
    const uint32_t s1 = rotr(w[i - 2U], 17U) ^ rotr(w[i - 2U], 19U) ^
                        (w[i - 2U] >> 10U);
    w[i] = w[i - 16U] + s0 + w[i - 7U] + s1;
  }

  uint32_t a = ctx->state[0];
  uint32_t b = ctx->state[1];
  uint32_t c = ctx->state[2];
  uint32_t d = ctx->state[3];
  uint32_t e = ctx->state[4];
  uint32_t f = ctx->state[5];
  uint32_t g = ctx->state[6];
  uint32_t h = ctx->state[7];

  for (size_t i = 0; i < 64U; ++i) {
    const uint32_t s1 = rotr(e, 6U) ^ rotr(e, 11U) ^ rotr(e, 25U);
    const uint32_t ch = (e & f) ^ ((~e) & g);
    const uint32_t temp1 = h + s1 + ch + SHA256_K[i] + w[i];
    const uint32_t s0 = rotr(a, 2U) ^ rotr(a, 13U) ^ rotr(a, 22U);
    const uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    const uint32_t temp2 = s0 + maj;

    h = g;
    g = f;
    f = e;
    e = d + temp1;
    d = c;
    c = b;
    b = a;
    a = temp1 + temp2;
  }

  ctx->state[0] += a;
  ctx->state[1] += b;
  ctx->state[2] += c;
  ctx->state[3] += d;
  ctx->state[4] += e;
  ctx->state[5] += f;
  ctx->state[6] += g;
  ctx->state[7] += h;
}

static void sha256_update(sha256_ctx *ctx, const uint8_t *data, size_t len) {
  for (size_t i = 0; i < len; ++i) {
    ctx->block[ctx->block_len++] = data[i];
    if (ctx->block_len == 64U) {
      sha256_compress(ctx, ctx->block);
      ctx->bit_len += 512U;
      ctx->block_len = 0;
    }
  }
}

static void sha256_final(sha256_ctx *ctx, uint8_t digest[32]) {
  const uint64_t total_bits = ctx->bit_len + (uint64_t)ctx->block_len * 8U;
  ctx->block[ctx->block_len++] = 0x80U;
  if (ctx->block_len > 56U) {
    while (ctx->block_len < 64U)
      ctx->block[ctx->block_len++] = 0;
    sha256_compress(ctx, ctx->block);
    ctx->block_len = 0;
  }
  while (ctx->block_len < 56U)
    ctx->block[ctx->block_len++] = 0;
  for (size_t i = 0; i < 8U; ++i)
    ctx->block[56U + i] = (uint8_t)(total_bits >> ((7U - i) * 8U));
  sha256_compress(ctx, ctx->block);

  for (size_t i = 0; i < 8U; ++i) {
    digest[i * 4U] = (uint8_t)(ctx->state[i] >> 24);
    digest[i * 4U + 1U] = (uint8_t)(ctx->state[i] >> 16);
    digest[i * 4U + 2U] = (uint8_t)(ctx->state[i] >> 8);
    digest[i * 4U + 3U] = (uint8_t)ctx->state[i];
  }
}

bool d1001_slot_for_app_id(const char *app_id, size_t app_id_len, char out[17]) {
  if (app_id == NULL || app_id_len == 0U || out == NULL)
    return false;
  static const char HEX[] = "0123456789abcdef";
  sha256_ctx ctx;
  sha256_init(&ctx);
  sha256_update(&ctx, (const uint8_t *)app_id, app_id_len);
  uint8_t digest[32];
  sha256_final(&ctx, digest);
  for (size_t i = 0; i < 8U; ++i) {
    out[i * 2U] = HEX[digest[i] >> 4];
    out[i * 2U + 1U] = HEX[digest[i] & 0x0fU];
  }
  out[16] = '\0';
  return true;
}
