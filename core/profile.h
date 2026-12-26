#ifndef ZIRAN_COMPILER_PROFILE_H
#define ZIRAN_COMPILER_PROFILE_H
#include <stdint.h>

/* Tokens remain safe when a speculative frontend error longjmps past a scope.
 * Times distinguish inclusive time from time outside measured children. */
typedef struct CompilerProfile {
  uint64_t token;
} CompilerProfile;

void compiler_profile_enter(CompilerProfile *, const char *phase, const char *module);
void compiler_profile_leave(CompilerProfile *);
void compiler_profile_count(const char *name, uint64_t count);
int compiler_profile_enabled(void);
#endif
