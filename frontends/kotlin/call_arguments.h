/* A trailing lambda is the final argument of the same call. Keep bare
 * arguments() separate for syntax such as require(test) { lazyMessage }. */
static Text call_arguments(Parser *p) {
  Text args = arguments(p);
  if (!p->newline && at(p, "{")) {
    Text last = lambda(p);
    return fmt(p, "%s%s%s", args, *args ? "," : "", last);
  }
  return args;
}
