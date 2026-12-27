#ifndef ZIRAN_C99_ANDROID_API_LEVEL_H
#define ZIRAN_C99_ANDROID_API_LEVEL_H
#include <sys/system_properties.h>
#include <stdlib.h>

static inline int android_get_device_api_level(void) {
  char value[PROP_VALUE_MAX];
  if (__system_property_get("ro.build.version.sdk", value) < 1) {
    return -1;
  }
  int level = atoi(value);
  return level > 0 ? level : -1;
}
#endif
