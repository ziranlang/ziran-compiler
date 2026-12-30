/* Without thread creation or suspension, each successful monitor entry
 * pushes the actual reference, including reentrant entries. finally unwinds
 * the stack on return, break and exceptions. */
const char jvm_monitors[] =
    "const $javaLocks: unknown[] = []; "
    "function $holdsLock(value: unknown): boolean { "
    "  if (value == null) throw new Error('NullPointerException'); "
    "  for (let i = $javaLocks.length - 1; i >= 0; i--) "
    "    if ($javaLocks[i] === value) return true; "
    "  return false; "
    "} "
    "function $enter(value: unknown) { "
    "  if (value == null) throw new Error('NullPointerException'); "
    "  $javaLocks.push(value); "
    "} "
    "function $exit() { $javaLocks.pop(); } "
    "function $notify(value: unknown, all: boolean) { "
    "  if (!$holdsLock(value)) throw new Error('IllegalMonitorStateException'); "
    "} ";
