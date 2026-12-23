#ifndef ZIRAN_NATIVE_CALLBACKS_H
#define ZIRAN_NATIVE_CALLBACKS_H

/* Functions that the runner calls once for each item of an array.
 *
 * Where such a function has a leaf, the runner calls that instead of a body with a
 * frame. It finds the leaf in a table by the number of the function, so it need not
 * know who passed it. */

/* Whether the function is passed to a method that calls it so and has a leaf. */
static int callback_leaf(const NativeCalls *calls, uint32_t id) {
  if (!calls->storage || (calls->selected && !calls->selected[id])) {
    return 0;
  }
  if (!calls->storage->members) {
    calls->storage->members = member_table(calls);
  }
  return calls->storage->callbacks[id] && leaf_state(calls, id)->state >= LEAF_READY;
}

/* Write what the runner calls. It answers 0 where the leaf refuses. */
static void emit_callback(FILE *out, const NativeCalls *calls, uint32_t id) {
  uint32_t arity = calls->program->functions[id].arity;
  leaf_queue(calls, id);
  fprintf(out,
          "define hidden i32 @call_zx_%u(ptr %%ctx, ptr %%closure, ptr %%args, ptr "
          "%%out) {\n",
          id);
  for (uint32_t k = 0; k < arity; k++) {
    fprintf(out,
            "  %%a%u = getelementptr %%Value, ptr %%args, i32 %u\n"
            "  %%t%u = load i32, ptr %%a%u\n"
            "  %%p%u = getelementptr %%Value, ptr %%a%u, i32 0, i32 1\n"
            "  %%x%u = load i64, ptr %%p%u\n",
            k, k, k, k, k, k, k, k);
  }
  fprintf(out, "  %%r = call {i32, i64} @leaf_zx_%u(ptr %%ctx, ptr %%closure", id);
  for (uint32_t k = 0; k < arity; k++) {
    fprintf(out, ", i32 %%t%u, i64 %%x%u", k, k);
  }
  fputs(leaf_state(calls, id)->fresh ? ", ptr null" : "", out);
  fprintf(out,
          ")\n  %%t = extractvalue {i32, i64} %%r, 0\n"
          "  %%refused = icmp eq i32 %%t, %d\n"
          "  br i1 %%refused, label %%no, label %%yes\nno:\n  ret i32 0\nyes:\n"
          "  %%x = extractvalue {i32, i64} %%r, 1\n"
          "  store i32 %%t, ptr %%out\n"
          "  %%p = getelementptr %%Value, ptr %%out, i32 0, i32 1\n"
          "  store i64 %%x, ptr %%p\n  ret i32 1\n}\n",
          LEAF_REFUSED);
}

/* The table that zx/compiled.c reads. */
static void callback_table(FILE *out, const NativeCalls *calls, const char *linkage) {
  uint32_t count = 0, written = 0;
  for (uint32_t id = 0; id < calls->program->function_count; id++) {
    count += callback_leaf(calls, id) != 0;
  }
  fprintf(out,
          "@zx_leaf_count = %s constant i32 %u\n"
          "@zx_leaves = %s constant [%u x {i32, ptr}] ",
          linkage, count, linkage, count ? count : 1);
  for (uint32_t id = 0; id < calls->program->function_count; id++) {
    if (callback_leaf(calls, id)) {
      fprintf(out, "%s{i32, ptr} {i32 %u, ptr @call_zx_%u}", written++ ? ", " : "[", id,
              id);
    }
  }
  fputs(count ? "]\n" : "zeroinitializer\n", out);
}
#endif
