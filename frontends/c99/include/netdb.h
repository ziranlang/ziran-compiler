#ifndef ZIRAN_NETDB_H
#define ZIRAN_NETDB_H
#define HOST_NOT_FOUND 1
#define TRY_AGAIN 2
#define NO_RECOVERY 3
#define NO_DATA 4
int __c_host_error;

static inline int *__get_h_errno(void) {
  return &__c_host_error;
}

#define h_errno (*__get_h_errno())
#endif
