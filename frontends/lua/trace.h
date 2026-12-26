/* The portable trace target is the same register machine as the surrounding
 * program. Addresses exposed to the guest are function indices, never host
 * process addresses. The trace cache belongs to the compatibility library. */
static ZxValue instruction_rows(ZxRuntime *r, ZxFunction *fn) {
  ZxValue rows = zx_array(r, NULL, 0);
  for (uint32_t i = 0; i < fn->length; i++) {
    ZxInstruction op = fn->code[i];
    ZxValue row = zx_array(r, NULL, 0);
    zx_array_push(r, row, zx_number(op.op));
    for (uint32_t j = 0; j < op.count; j++) {
      zx_array_push(r, row, zx_number(op.args[j]));
    }
    zx_array_push(r, rows, row);
  }
  return rows;
}

static ZxValue inspect_chunk(ZxRuntime *r, ZxProgram *p, LuaModule *lua, int nested) {
  LuaFunction *source = lua->chunk;
  if (nested) {
    LuaNode *node = source->body;
    while (node->kind == LUA_LOCAL_STATEMENT) {
      node = node->next;
    }
    source = node->list->function;
  }
  ZxFunction *fn = &p->functions[p->modules[1].init + nested];
  ZxValue strings = zx_array(r, NULL, 0), numbers = zx_array(r, NULL, 0);
  for (uint32_t i = 0; i < fn->length; i++) {
    ZxInstruction op = fn->code[i];
    if (op.op == ZX_OP_STRING) {
      ZxHeap *s = p->strings[op.args[1]].heap;
      zx_array_push(r, strings, zx_string(r, s->text, s->length));
    } else if (op.op == ZX_OP_NUMBER) {
      uint64_t bits = op.args[1] | ((uint64_t)op.args[2] << 32);
      double value;
      memcpy(&value, &bits, sizeof value);
      zx_array_push(r, numbers, zx_number(value));
    }
  }
  ZxValue facts[] = {zx_number(source->nparams),
                     zx_boolean(source->vararg),
                     zx_number(fn->registers),
                     instruction_rows(r, fn),
                     strings,
                     numbers};
  return zx_array(r, facts, 6);
}

static ZxValue code_address(ZxRuntime *r, ZxValue self, const ZxValue *args,
                            size_t count) {
  (void)self;
  if (!count || args[0].type != ZX_FUNCTION ||
      args[0].heap->function >= r->program.function_count) {
    return zx_void();
  }
  return zx_number(args[0].heap->function);
}

/* Specialize the recurrence and the direction guard once the loop is hot.
 * All inputs are checked by the caller. A guard exit returns the final
 * accumulator to the enclosing frame. No arithmetic is reassociated. */
static ZxValue compile_trace(ZxRuntime *r, ZxValue self, const ZxValue *args,
                             size_t count) {
  (void)self;
  if (count != 3 || args[0].type != ZX_NUMBER ||
      !(args[0].number >= 0 && args[0].number <= 3) || args[1].type != ZX_BOOLEAN ||
      args[2].type != ZX_BOOLEAN) {
    return zx_void();
  }
  uint32_t op = (uint32_t)args[0].number;
  int reversed = args[1].number != 0, ascending = args[2].number != 0;
  ZxValue native = zx_native(r, zx_utf8(r, "lua.load"));
  Loader *loader = zx_userdata_data(native.heap->items[0], &loader_class);
  ZxProgram *p = &r->program;
  uint32_t *slot = &loader->kernels[op + 4 * reversed + 8 * ascending];
  uint32_t guard = 5;
  if (!*slot) {
    p->functions = reserve(loader, p->functions, &loader->functions, p->function_count,
                           1, sizeof *p->functions);
    uint32_t index = p->function_count++;
    ZxFunction *fn = p->functions + index;
    *fn =
        (ZxFunction){.module = p->root, .name = p->modules[p->root].id, .registers = 5};
    CodeBuffer buffer = {0};
    for (uint32_t i = 0; i < 4; i++) {
      emit(&buffer, fn, ZX_OP_ARGUMENT, &i, 1, 1, i);
    }
    uint32_t header = fn->length;
    emit(&buffer, fn, ZX_OP_ARITH, (uint32_t[]){ascending ? 9 : 11, 1, 2}, 3, 1, 4);
    if (fn->length != guard) {
      zx_error("invalid trace guard");
    }
    emit(&buffer, fn, ZX_OP_BRANCH, (uint32_t[]){4, 0}, 2, 0, 0);
    emit(&buffer, fn, ZX_OP_ARITH, (uint32_t[]){op, reversed ? 1 : 0, reversed ? 0 : 1},
         3, 1, 0);
    emit(&buffer, fn, ZX_OP_ARITH, (uint32_t[]){0, 1, 3}, 3, 1, 1);
    emit(&buffer, fn, ZX_OP_JUMP, &header, 1, 0, 0);
    fn->code[guard].args[1] = fn->length;
    emit(&buffer, fn, ZX_OP_RETURN, (uint32_t[]){0}, 1, 0, 0);
    *slot = index + 1;
  }
  uint32_t index = *slot - 1;
  ZxFunction *fn = p->functions + index;
  r->interpreted = 1;
  /* Serialize exactly the instruction records installed above, with a
   * little-endian opcode, operand count and operands for every row. */
  unsigned char bytes[256];
  size_t at = 0;
  for (uint32_t i = 0; i < fn->length; i++) {
    ZxInstruction ins = fn->code[i];
    if (at + 2 + 4 * ins.count > sizeof bytes) {
      zx_error("trace record overflow");
    }
    bytes[at++] = (unsigned char)ins.op;
    bytes[at++] = (unsigned char)ins.count;
    for (uint32_t j = 0; j < ins.count; j++) {
      for (unsigned k = 0; k < 4; k++) {
        bytes[at++] = (unsigned char)(ins.args[j] >> (8 * k));
      }
    }
  }
  ZxValue trace[] = {zx_closure(r, index, NULL, 0), instruction_rows(r, fn),
                     zx_byte_string(r, (const char *)bytes, at), zx_number(index),
                     zx_number(guard)};
  return zx_array(r, trace, 5);
}
