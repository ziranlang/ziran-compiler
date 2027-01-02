#ifndef ZIRAN_IR_LINK_H
#define ZIRAN_IR_LINK_H
#include "typed_ir.h"

/* Use the same operand positions for reachability and relocation. Calls
 * and closures lead with a function ID. Arithmetic and unary intrinsics
 * may carry a single optional function after their fixed value arguments. */
static void ir_functions(IrWords *body, uint32_t limit, unsigned char *keep,
                         uint32_t *queue, uint32_t *count) {
  IrCursor cursor = {body->words + 1, body->words + body->size};
  for (uint32_t b = 0; b < body->words[0]; ++b) {
    uint32_t params, ops;
    ir_read_block(&cursor, &params, &ops);
    for (uint32_t i = 0; i < ops; ++i) {
      uint32_t op, type, n;
      uint32_t *a = ir_read_op(&cursor, &op, &type, &n);
      uint32_t *ref = NULL;
      if (op == ZX01_CALL || op == ZX01_CLOSURE) {
        if (!n) {
          zx_error("missing IR function reference");
        }
        ref = a;
      } else if (op == ZX01_INTRINSIC) {
        ZxWireIntrinsic schema;
        if (!n || !zx_wire_intrinsic(a[0], &schema) ||
            !zx_wire_intrinsic_shape(schema, n, type, n > 1 ? a[1] : 0)) {
          zx_error("invalid IR intrinsic during linking");
        }
        const char *role = strchr(schema.roles, 'f');
        if (role && (size_t)(role - schema.roles) < n - 1) {
          ref = a + 1 + (role - schema.roles);
        }
      }
      if (!ref) {
        continue;
      }
      if (*ref >= limit) {
        zx_error("invalid IR function reference");
      }
      if (!keep) {
        if (queue[*ref] == UINT32_MAX) {
          zx_error("unlinked IR function");
        }
        *ref = queue[*ref];
      } else if (!keep[*ref]) {
        keep[*ref] = 1;
        queue[(*count)++] = *ref;
      }
    }
  }
  if (cursor.at != cursor.end) {
    zx_error("trailing IR words");
  }
}

#endif
