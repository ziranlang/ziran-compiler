#ifndef ZIRAN_JAVA_PARSER_H
#define ZIRAN_JAVA_PARSER_H
#include "../../core/source.h"
const char *java_sdk_binary_name(Arena *, const char *root, const char *canonical);
const char *java_sdk_constant(Arena *, const char *root, const char *key);
extern const struct Language java_language;
const char *java_calendar_source(Source *, const char *);
const char *java_monitor_source(void);
const char *java_jdk_profile(void);
const char *const *java_network_sources(void);
#endif
