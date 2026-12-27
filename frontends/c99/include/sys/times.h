#ifndef ZIRAN_SYS_TIMES_H
#define ZIRAN_SYS_TIMES_H
#include <__resources.h>
#include <__clock_type.h>

struct tms {
  clock_t tms_utime, tms_stime, tms_cutime, tms_cstime;
};

static inline clock_t times(struct tms *out) {
  zx_value data;
  if (__c_resources(3, 0, 0, &data) < 0) {
    return (clock_t)-1;
  }
  if (out) {
    out->tms_utime = (clock_t)__c_info_field(data, 2);
    out->tms_stime = (clock_t)__c_info_field(data, 3);
    out->tms_cutime = (clock_t)__c_info_field(data, 4);
    out->tms_cstime = (clock_t)__c_info_field(data, 5);
  }
  return (clock_t)__c_info_field(data, 1);
}
#endif
