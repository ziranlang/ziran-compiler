/* A trailing lambda is the final argument of the same call. Keep bare
 * arguments() separate for syntax such as require(test) { lazyMessage }. */
static Text named_arguments(Parser *p, Text label) {
  Text args = argument_list(p, label);
  if (!p->newline && at(p, "{")) {
    Text slots = argument_slots(p, label);
    Text last = named_lambda(
        p, *slots && slots[strlen(slots) - 1] == 's' ? SUSPEND_LAMBDA : 0, label);
    return fmt(p, "%s%s%s", args, *args ? "," : "", last);
  }
  return args;
}

static Text call_arguments(Parser *p) {
  return named_arguments(p, NULL);
}
