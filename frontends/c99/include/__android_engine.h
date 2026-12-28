#ifndef ZIRAN_C99_ANDROID_ENGINE_H
#define ZIRAN_C99_ANDROID_ENGINE_H
#include <stdint.h>
#include <stddef.h>

/* OpenSL ES and OpenMAX AL share an Android engine. The two public ID
 * structures have a common initial sequence including the six node bytes. */
struct SLInterfaceID_ {
  uint32_t time_low;
  uint16_t time_mid, time_hi_and_version, clock_seq;
  uint8_t node[6];
};

struct XAInterfaceID_ {
  uint32_t time_low;
  uint16_t time_mid, time_hi_and_version, clock_seq;
  uint8_t node[6];
};

typedef union {
  struct SLInterfaceID_ sl;
  struct XAInterfaceID_ xa;
} __c_android_iid;

static const __c_android_iid __c_sl_iid_androidbufferqueuesource = {
    {0x7fc1a460u, 0xeec1, 0x11df, 0xa306, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_sl_iid_androideffectcapabilities = {
    {0x6a4f6d60u, 0xb5e6, 0x11df, 0xbb3b, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_sl_iid_dynamicinterfacemanagement = {
    {0x63936540u, 0xf775, 0x11db, 0x9cc4, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_sl_iid_engine = {
    {0x8d97c260u, 0xddd4, 0x11db, 0x958f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_sl_iid_null = {
    {0xec7178ecu, 0xe5e1, 0x4432, 0xa3f4, {0x46, 0x57, 0xe6, 0x79, 0x52, 0x10}}};
static const __c_android_iid __c_sl_iid_object = {
    {0x79216360u, 0xddd7, 0x11db, 0xac16, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_xa_iid_engine = {
    {0x45c58f40u, 0xdf04, 0x11db, 0x9e76, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};
static const __c_android_iid __c_xa_iid_videodecodercapabilities = {
    {0xd18cb200u, 0xe616, 0x11dc, 0xab01, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}}};

/* Both query APIs enumerate this mixed list in the same order. */
static const __c_android_iid *const __c_android_engine_ids[] = {
    &__c_sl_iid_object,
    &__c_sl_iid_dynamicinterfacemanagement,
    &__c_sl_iid_engine,
    &__c_xa_iid_engine,
    &__c_sl_iid_androideffectcapabilities,
    &__c_xa_iid_videodecodercapabilities,
};

static inline uint32_t __c_android_engine_count(uint32_t *out) {
  if (!out) {
    return 2;
  }
  *out = sizeof(__c_android_engine_ids) / sizeof(__c_android_engine_ids[0]);
  return 0;
}

static inline const __c_android_iid *__c_android_engine_id(uint32_t index) {
  uint32_t count;
  __c_android_engine_count(&count);
  return index < count ? __c_android_engine_ids[index] : NULL;
}
#endif
