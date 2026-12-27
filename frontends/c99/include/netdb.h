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

#define NETDB_INTERNAL (-1)
#define NETDB_SUCCESS 0
#define EAI_ADDRFAMILY 1
#define EAI_AGAIN 2
#define EAI_BADFLAGS 3
#define EAI_FAIL 4
#define EAI_FAMILY 5
#define EAI_MEMORY 6
#define EAI_NODATA 7
#define EAI_NONAME 8
#define EAI_SERVICE 9
#define EAI_SOCKTYPE 10
#define EAI_SYSTEM 11
#define EAI_BADHINTS 12
#define EAI_PROTOCOL 13
#define EAI_OVERFLOW 14
#define EAI_MAX 15

static inline const char *gai_strerror(int code) {
  static const char *const messages[] = {"Success",
                                         "Address family for hostname not supported",
                                         "Temporary failure in name resolution",
                                         "Invalid value for ai_flags",
                                         "Non-recoverable failure in name resolution",
                                         "ai_family not supported",
                                         "Memory allocation failure",
                                         "No address associated with hostname",
                                         "hostname nor servname provided, or not known",
                                         "servname not supported for ai_socktype",
                                         "ai_socktype not supported",
                                         "System error returned in errno",
                                         "Invalid value for hints",
                                         "Resolved protocol is unknown",
                                         "Argument buffer overflow"};
  return code >= 0 && code < EAI_MAX ? messages[code] : "Unknown error";
}

static inline const char *hstrerror(int code) {
  static const char *const messages[] = {
      "Resolver Error 0 (no error)", "Unknown host", "Host name lookup failure",
      "Unknown server error", "No address associated with name"};
  if (code < 0) {
    return "Resolver internal error";
  }
  return code <= NO_DATA ? messages[code] : "Unknown resolver error";
}
#endif
