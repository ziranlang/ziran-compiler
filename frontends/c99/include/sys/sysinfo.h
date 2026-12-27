#ifndef ZIRAN_SYS_SYSINFO_H
#define ZIRAN_SYS_SYSINFO_H
#include <__host_info.h>

#define SI_LOAD_SHIFT 16

struct sysinfo {
  long uptime;
  unsigned long loads[3], totalram, freeram, sharedram, bufferram, totalswap, freeswap;
  unsigned short procs, pad;
  unsigned long totalhigh, freehigh;
  unsigned mem_unit;
};

static inline int sysinfo(struct sysinfo *info) {
  if (!info) {
    errno = EFAULT;
    return -1;
  }
  zx_value data;
  if (__c_machine(1, 0, &data) < 0) {
    return -1;
  }
  info->uptime = (long)__c_info_field(data, 1);
  for (int i = 0; i < 3; i++) {
    info->loads[i] = (unsigned long)__c_info_field(data, 2 + i);
  }
  info->totalram = (unsigned long)__c_info_field(data, 5);
  info->freeram = (unsigned long)__c_info_field(data, 6);
  info->sharedram = (unsigned long)__c_info_field(data, 7);
  info->bufferram = (unsigned long)__c_info_field(data, 8);
  info->totalswap = (unsigned long)__c_info_field(data, 9);
  info->freeswap = (unsigned long)__c_info_field(data, 10);
  info->procs = (unsigned short)__c_info_field(data, 11);
  info->pad = 0;
  info->totalhigh = (unsigned long)__c_info_field(data, 12);
  info->freehigh = (unsigned long)__c_info_field(data, 13);
  info->mem_unit = (unsigned)__c_info_field(data, 14);
  return 0;
}

static inline int get_nprocs_conf(void) {
  return (int)__c_conf_value(2);
}

static inline int get_nprocs(void) {
  return (int)__c_conf_value(3);
}

static inline long __c_memory_pages(int available) {
  long page = __c_conf_value(0);
  struct sysinfo info;
  if (page <= 0 || sysinfo(&info) < 0) {
    return -1;
  }
  unsigned long units = available ? info.freeram + info.bufferram : info.totalram;
  return (long)(units * info.mem_unit / (unsigned long)page);
}

static inline long get_phys_pages(void) {
  return __c_memory_pages(0);
}

static inline long get_avphys_pages(void) {
  return __c_memory_pages(1);
}
#endif
