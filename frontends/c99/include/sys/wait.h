#ifndef ZIRAN_C99_SYS_WAIT_H
#define ZIRAN_C99_SYS_WAIT_H

#include <__id_types.h>

#define WNOHANG 1
#define WUNTRACED 2
#define WSTOPPED WUNTRACED
#define WEXITED 4
#define WCONTINUED 8
#define WNOWAIT 0x01000000

typedef enum { P_ALL, P_PID, P_PGID } idtype_t;

/* Linux wait words carry the terminating signal in bits 0..6. Both zero
 * (exit) and 127 (stop or continuation) fall outside the signal range. */
#define WTERMSIG(status) ((status) & 0x7f)
#define WIFEXITED(status) (WTERMSIG(status) == 0)
#define WIFSIGNALED(status) ((unsigned)(WTERMSIG(status) - 1) < 126u)
#define WEXITSTATUS(status) (((status) >> 8) & 0xff)
#define WIFSTOPPED(status) (((status) & 0xff) == 0x7f)
#define WSTOPSIG(status) WEXITSTATUS(status)
#define WIFCONTINUED(status) ((status) == 0xffff)
#define WCOREDUMP(status) ((status) & 0x80)

#endif
