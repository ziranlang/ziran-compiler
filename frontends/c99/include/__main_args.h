/* Parsed only for a two-argument main, after the user's translation unit.
 * Keep this independent of user macros, typedefs and forced includes. */
__zx_value __zxv_value_service(const char *);
__zx_value __zxv_call1(__zx_value, __zx_value);
__zx_value __zxv_null(void);
__zx_value __zxv_number(double);
__zx_value __zxv_get(__zx_value, __zx_value);
double __zxv_length(__zx_value);
char *__zxv_utf8(__zx_value);
void *__c_calloc(unsigned int, unsigned int);
const char *__progname;

static int __c_start_main(void) {
  __zx_value words = __zxv_call1(__zxv_value_service("process"), __zxv_null());
  double length = __zxv_length(words);
  if (length > 4294967295u / sizeof(char *) - 1) {
    return 1;
  }
  int argc = (int)length;
  /* Both the vector and its writable strings must survive until exit handlers
   * have run. The image owns them for the rest of its lifetime. */
  char **argv = __c_calloc(argc + 1, sizeof(char *));
  if (!argv) {
    return 1;
  }
  for (int i = 0; i < argc; ++i) {
    argv[i] = __zxv_utf8(__zxv_get(words, __zxv_number(i)));
    if (!argv[i]) {
      return 1;
    }
  }
  if (argc) {
    __progname = argv[0];
    for (char *p = argv[0]; *p; ++p) {
      if (*p == '/') {
        __progname = p + 1;
      }
    }
  }
  return main(argc, argv);
}
