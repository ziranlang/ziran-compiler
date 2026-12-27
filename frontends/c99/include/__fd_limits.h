#ifndef ZIRAN_C99_FD_LIMITS_H
#define ZIRAN_C99_FD_LIMITS_H

/* A lowered limit prevents new descriptors, but retains all open slots.
 * Only an explicit update shadows the limit inherited from the provider. */
struct __c_nofile_limit {
  unsigned long long current, maximum;
  int changed;
};
struct __c_nofile_limit __c_nofile;

static inline int __c_fd_ceiling(int capacity) {
  if (__c_nofile.changed && __c_nofile.current < (unsigned)capacity) {
    return (int)__c_nofile.current;
  }
  return capacity;
}
#endif
