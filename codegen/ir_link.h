#ifndef ZIRAN_IR_LINK_H
#define ZIRAN_IR_LINK_H
#include "encode.h"

/* Direct bodies are traced before function IDs are compacted. Module IDs
 * and slot numbers survive compaction, so record those for the register
 * inliner. A foreign entry invalidates every private binding in its module. */
typedef struct {
  IrWords hosts, bindings;
} IrLinkEffects;

static void ir_record_binding(IrLinkEffects *effects, uint32_t module, uint32_t slot) {
  uint32_t *pair = ir_reserve(&effects->bindings, 2);
  pair[0] = module;
  pair[1] = slot;
}

static void ir_invalidate_binding(uint32_t **bindings, uint32_t module, uint32_t slot) {
  if (slot == UINT32_MAX) {
    free(bindings[module]);
    bindings[module] = NULL;
  } else if (bindings[module]) {
    bindings[module][slot] = 0;
  }
}

/* Index relocation sites during reachability. Each pair is an owning
 * function ID and an operand word offset, stable across buffer growth. */
static void ir_link_site(IrWords *sites, uint32_t owner, const IrWords *body,
                         const uint32_t *operand) {
  uint32_t *pair = ir_reserve(sites, 2);
  pair[0] = owner;
  pair[1] = (uint32_t)(operand - body->words);
}

static void ir_trace_body(const IrFunction *direct, uint32_t owner, const ZxProgram *p,
                          unsigned char *keep, uint32_t *queue, uint32_t *count,
                          IrWords *functions, IrLinkEffects *effects) {
  uint32_t limit = p->function_count;
  const IrWords *body = &direct[owner].body;
  IrCursor cursor = {body->words + 1, body->words + body->size};
  for (uint32_t b = 0; b < body->words[0]; ++b) {
    uint32_t params, ops;
    ir_read_block(&cursor, &params, &ops);
    for (uint32_t i = 0; i < ops; ++i) {
      uint32_t op, type, n;
      const uint32_t *a = ir_read_op(&cursor, &op, &type, &n);
      if (op == ZX01_HOST_BIND) {
        if (n != 1 || type != ZX01_FN) {
          zx_error("invalid IR host binding");
        }
        ir_link_site(&effects->hosts, owner, body, a);
        continue;
      }
      if (op == ZX01_GLOBAL_SET) {
        if (n != 3 || a[0] >= p->module_count || a[1] >= p->modules[a[0]].slots ||
            a[0] != p->functions[owner].module) {
          zx_error("invalid IR global write");
        }
        if (owner != p->modules[a[0]].init) {
          ir_record_binding(effects, a[0], a[1]);
        }
        continue;
      }
      const uint32_t *ref = NULL;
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
      uint32_t module = p->functions[*ref].module;
      if (module >= p->module_count) {
        zx_error("invalid IR function owner");
      }
      if (module != p->functions[owner].module) {
        ir_record_binding(effects, module, UINT32_MAX);
      }
      if (*count < limit) {
        ir_link_site(functions, owner, body, ref);
      }
      if (!keep[*ref]) {
        keep[*ref] = 1;
        queue[(*count)++] = *ref;
      }
    }
  }
  if (cursor.at != cursor.end) {
    zx_error("trailing IR words");
  }
}

/* Function targets still use original IDs. Host bindings are resolved after
 * compaction, so only their owner IDs move here. */
static void ir_remap_sites(IrFunction *direct, const IrWords *functions, IrWords *hosts,
                           const uint32_t *remap) {
  for (size_t i = 0; i < functions->size; i += 2) {
    uint32_t *ref = direct[functions->words[i]].body.words + functions->words[i + 1];
    if (remap[*ref] == UINT32_MAX) {
      zx_error("unlinked IR function");
    }
    *ref = remap[*ref];
  }
  for (size_t i = 0; i < hosts->size; i += 2) {
    hosts->words[i] = remap[hosts->words[i]];
  }
}

#endif
