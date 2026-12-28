/* A trailing lambda is the final argument of the same call. Keep bare
 * arguments() separate for syntax such as require(test) { lazyMessage }. */
static Text named_arguments(Parser *p, Text label) {
  unsigned count = 0;
  Text args = counted_arguments(p, label, &count);
  if (!p->newline && at(p, "{")) {
    Text slots = argument_slots(p, label);
    size_t length = strlen(slots);
    if (length && (slots[length - 1] == 'f' || slots[length - 1] == 's')) {
      while (count + 1 < length && slots[count] == 'd') {
        args = fmt(p, "%s%sundefined", args, *args ? "," : "");
        count++;
      }
    }
    Text last = named_lambda(
        p, *slots && slots[strlen(slots) - 1] == 's' ? SUSPEND_LAMBDA : 0, label);
    return fmt(p, "%s%s%s", args, *args ? "," : "", last);
  }
  return args;
}

static Text call_arguments(Parser *p) {
  return named_arguments(p, NULL);
}
