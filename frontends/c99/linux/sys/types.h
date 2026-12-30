/* The C library makes register_t an int for compilers other than GCC, but its programs
 * and the kernel use a long. */
#ifdef __ziran_register_t
#include_next <sys/types.h>
#else
#define __ziran_register_t
#define register_t __ziran_other_register_t
#include_next <sys/types.h>
#undef register_t
typedef long register_t;
#endif
