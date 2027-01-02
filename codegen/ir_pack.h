#ifndef ZIRAN_IR_PACK_H
#define ZIRAN_IR_PACK_H
#include "typed_ir.h"

/* Serialize only after all counts, operands and aliases are resolved. */
static void ir_pack_words(IrWords *image, const uint32_t *words, size_t length) {
  if (!words || image->words == words || !length || !words[0]) {
    zx_error("invalid IR body for serialization");
  }
  IrCursor cursor = {words + 1, words + length};
  uint32_t blocks = words[0], next = 0;
  *ir_reserve(image, 1) = blocks;
  for (uint32_t b = 0; b < blocks; b++) {
    uint32_t params, ops;
    const uint32_t *types = ir_read_block(&cursor, &params, &ops);
    next += params;
    size_t first = image->size, at = first * 4;
    /* The encoder leaves the destination untouched if the prefix does not
       fit. Size it separately only when we need to grow the image. */
    size_t prefix = zx01_encode_block((unsigned char *)image->words + at,
                                      image->capacity * 4 - at, types, params, ops);
    if (!prefix) {
      prefix = zx01_encode_block(NULL, 0, types, params, ops);
      if (!prefix || prefix > (UINT32_MAX & ~3u) - at) {
        zx_error("invalid ZX01 block prefix");
      }
      ir_reserve(image, (prefix + 3) / 4);
      if (zx01_encode_block((unsigned char *)image->words + at, prefix, types, params,
                            ops) != prefix) {
        zx_error("invalid ZX01 block prefix");
      }
    }
    at += prefix;
    for (uint32_t i = 0; i < ops; i++) {
      uint32_t op, type, n;
      const uint32_t *src = ir_read_op(&cursor, &op, &type, &n);
      /* The header and count need at most seven bytes. Only grow when the
       * widest possible record would cross the current allocation. */
      if (image->capacity * 4 - at < 7 || n > (image->capacity * 4 - at - 7) / 4) {
        size_t size = zx01_encode_instruction(NULL, 0, op, type, src, n, next);
        if (!size || size > (UINT32_MAX & ~3u) - at) {
          zx_error("ZX01 instruction too large");
        }
        ir_reserve(image, (at + size + 3) / 4 - image->size);
      }
      size_t span =
          zx01_encode_instruction((unsigned char *)image->words + at,
                                  image->capacity * 4 - at, op, type, src, n, next);
      if (!span) {
        zx_error("invalid ZX01 instruction");
      }
      at += span;
      next += type != ZX01_VOID;
    }
    size_t padding = (0u - at) & 3u;
    unsigned char *data = (unsigned char *)image->words;
    memset(data + at, 0, padding);
    image->size = (at + padding) / 4;
    /* Other tables are still host words until the image is finalized. */
    const uint32_t one = 1;
    if (!*(const unsigned char *)&one) {
      for (size_t i = first; i < image->size; i++) {
        image->words[i] = zx_image_word(data + 4 * i);
      }
    }
  }
  if (cursor.at != cursor.end) {
    zx_error("inconsistent ZX01 function body");
  }
}

static inline void ir_pack(IrWords *image, const IrWords *body) {
  ir_pack_words(image, body->words, body->size);
}

#endif
