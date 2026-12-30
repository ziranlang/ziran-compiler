#ifndef ZIRAN_JVM_H
#define ZIRAN_JVM_H
#include "../../core/source.h"

typedef enum { JAVA_JDK, JAVA_ANDROID_JAR, JAVA_ANDROID_SOURCE } JavaProfile;

typedef struct {
  const char *canonical, *binary;
  int modifiers;
} SdkType;

const char *sdk_tables(Arena *arena, const char *root);
size_t sdk_count(const char *table);
const char *sdk_name(const char *table, size_t index);
size_t sdk_lower_bound(const char *table, const char *name);
const char *sdk_record(Arena *arena, const char *root, const char *key);
const char *jvm_sdk_constant(Arena *arena, const char *root, const char *key);
const char *jvm_jdk_profile(void);
JavaProfile java_profile(void);
const char *sdk_metadata(Arena *arena, const char *root, char tag, const char *name);
const SdkType *sdk_type(Arena *arena, const char *root, const char *name);
const char *jvm_sdk_binary_name(Arena *arena, const char *root, const char *canonical);

/* Keep generated names in the caller's serial sequence. */
typedef struct JvmEnum JvmEnum;

typedef struct {
  Arena *arena;
  const char *root;
  JvmEnum *types;
  unsigned serial;
  int calendar, amounts;
} Jvm;

const char *jvm_enum(Jvm *, const char *owner);
const char *jvm_enum_member(Jvm *, const char *owner, const char *field);
const char *jvm_enum_source(Jvm *);
const char *jvm_calendar(Jvm *, int epoch_only);
const char *jvm_calendar_source(Source *, const char *root);
const char *const *jvm_network_sources(void);
extern const char jvm_monitors[];
extern const char jvm_network_value_support[];
extern const char jvm_java_point_support[];
extern const char jvm_java_text_support[];
extern const char jvm_pipeline_support[];
extern const char jvm_builder_support[];
extern const char jvm_amount_support[];
#endif
