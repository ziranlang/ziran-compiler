#ifndef ZIRAN_C99_OPENMAXAL_H
#define ZIRAN_C99_OPENMAXAL_H
#include <__android_engine.h>

typedef uint8_t XAuint8;
typedef uint16_t XAuint16;
typedef uint32_t XAuint32;
typedef XAuint32 XAresult;
typedef const struct XAInterfaceID_ *XAInterfaceID;
#define XA_RESULT_SUCCESS ((XAuint32)0)
#define XA_RESULT_PARAMETER_INVALID ((XAuint32)2)

static const struct XAInterfaceID_ __c_xa_iid_audiodecodercapabilities = {
    0xdeac0cc0u, 0x3995, 0x11dc, 0x8872, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_AUDIODECODERCAPABILITIES =
    &__c_xa_iid_audiodecodercapabilities;
static const struct XAInterfaceID_ __c_xa_iid_audioencoder = {
    0xebbab900u, 0x3997, 0x11dc, 0x891f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_AUDIOENCODER = &__c_xa_iid_audioencoder;
static const struct XAInterfaceID_ __c_xa_iid_audioencodercapabilities = {
    0x83fbc600u, 0x3998, 0x11dc, 0x8f6d, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_AUDIOENCODERCAPABILITIES =
    &__c_xa_iid_audioencodercapabilities;
static const struct XAInterfaceID_ __c_xa_iid_audioiodevicecapabilities = {
    0x2b276d00u, 0xf775, 0x11db, 0xa963, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_AUDIOIODEVICECAPABILITIES =
    &__c_xa_iid_audioiodevicecapabilities;
static const struct XAInterfaceID_ __c_xa_iid_camera = {
    0xc7b84d20u, 0xdf00, 0x11db, 0xba87, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_CAMERA = &__c_xa_iid_camera;
static const struct XAInterfaceID_ __c_xa_iid_cameracapabilities = {
    0x01cab1c0u, 0xe86a, 0x11db, 0xa5b9, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_CAMERACAPABILITIES = &__c_xa_iid_cameracapabilities;
static const struct XAInterfaceID_ __c_xa_iid_configextension = {
    0x6dc22ea0u, 0xdf03, 0x11db, 0xbed7, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_CONFIGEXTENSION = &__c_xa_iid_configextension;
static const struct XAInterfaceID_ __c_xa_iid_devicevolume = {
    0x4bb44020u, 0xf775, 0x11db, 0xad03, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_DEVICEVOLUME = &__c_xa_iid_devicevolume;
static const struct XAInterfaceID_ __c_xa_iid_dynamicinterfacemanagement = {
    0x6e2340c0u, 0xf775, 0x11db, 0x85da, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_DYNAMICINTERFACEMANAGEMENT =
    &__c_xa_iid_dynamicinterfacemanagement;
static const struct XAInterfaceID_ __c_xa_iid_dynamicsource = {
    0xc88d5480u, 0x3a12, 0x11dc, 0x80a2, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_DYNAMICSOURCE = &__c_xa_iid_dynamicsource;
const XAInterfaceID XA_IID_ENGINE = &__c_xa_iid_engine.xa;
static const struct XAInterfaceID_ __c_xa_iid_equalizer = {
    0x7ad86d40u, 0xf775, 0x11db, 0xbc77, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_EQUALIZER = &__c_xa_iid_equalizer;
static const struct XAInterfaceID_ __c_xa_iid_imagecontrols = {
    0xf46de3e0u, 0xdf03, 0x11db, 0x92f1, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_IMAGECONTROLS = &__c_xa_iid_imagecontrols;
static const struct XAInterfaceID_ __c_xa_iid_imagedecodercapabilities = {
    0xc333e7a0u, 0xe616, 0x11dc, 0xa93e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_IMAGEDECODERCAPABILITIES =
    &__c_xa_iid_imagedecodercapabilities;
static const struct XAInterfaceID_ __c_xa_iid_imageeffects = {
    0xb865bca0u, 0xdf04, 0x11db, 0xbab9, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_IMAGEEFFECTS = &__c_xa_iid_imageeffects;
static const struct XAInterfaceID_ __c_xa_iid_imageencoder = {
    0xcd49f140u, 0xdf04, 0x11db, 0x8888, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_IMAGEENCODER = &__c_xa_iid_imageencoder;
static const struct XAInterfaceID_ __c_xa_iid_imageencodercapabilities = {
    0xc19f0640u, 0xe86f, 0x11db, 0xb2d2, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_IMAGEENCODERCAPABILITIES =
    &__c_xa_iid_imageencodercapabilities;
static const struct XAInterfaceID_ __c_xa_iid_led = {
    0xa534d920u, 0xf775, 0x11db, 0x8b70, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_LED = &__c_xa_iid_led;
static const struct XAInterfaceID_ __c_xa_iid_metadataextraction = {
    0x5df4fda0u, 0xf776, 0x11db, 0xabc5, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_METADATAEXTRACTION = &__c_xa_iid_metadataextraction;
static const struct XAInterfaceID_ __c_xa_iid_metadatainsertion = {
    0x49a14d60u, 0xdf05, 0x11db, 0x9191, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_METADATAINSERTION = &__c_xa_iid_metadatainsertion;
static const struct XAInterfaceID_ __c_xa_iid_metadatatraversal = {
    0x73ffb0e0u, 0xf776, 0x11db, 0xa00e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_METADATATRAVERSAL = &__c_xa_iid_metadatatraversal;
const XAInterfaceID XA_IID_NULL = &__c_sl_iid_null.xa;
static const struct XAInterfaceID_ __c_xa_iid_object = {
    0x82f5a5a0u, 0xf776, 0x11db, 0x9700, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_OBJECT = &__c_xa_iid_object;
static const struct XAInterfaceID_ __c_xa_iid_outputmix = {
    0xb25b6fa0u, 0xf776, 0x11db, 0xb86b, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_OUTPUTMIX = &__c_xa_iid_outputmix;
static const struct XAInterfaceID_ __c_xa_iid_play = {
    0xb9c293e0u, 0xf776, 0x11db, 0x80df, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_PLAY = &__c_xa_iid_play;
static const struct XAInterfaceID_ __c_xa_iid_playbackrate = {
    0xc36f1440u, 0xf776, 0x11db, 0xac48, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_PLAYBACKRATE = &__c_xa_iid_playbackrate;
static const struct XAInterfaceID_ __c_xa_iid_prefetchstatus = {
    0xcceac0a0u, 0xf776, 0x11db, 0xbb9c, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_PREFETCHSTATUS = &__c_xa_iid_prefetchstatus;
static const struct XAInterfaceID_ __c_xa_iid_radio = {
    0xb316ad80u, 0xdf05, 0x11db, 0xb5b6, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_RADIO = &__c_xa_iid_radio;
static const struct XAInterfaceID_ __c_xa_iid_rds = {
    0xb80f42c0u, 0xdf05, 0x11db, 0x92a5, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_RDS = &__c_xa_iid_rds;
static const struct XAInterfaceID_ __c_xa_iid_record = {
    0xd7948cc0u, 0xf776, 0x11db, 0x8a3b, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_RECORD = &__c_xa_iid_record;
static const struct XAInterfaceID_ __c_xa_iid_seek = {
    0xee6a3120u, 0xf776, 0x11db, 0xb518, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_SEEK = &__c_xa_iid_seek;
static const struct XAInterfaceID_ __c_xa_iid_snapshot = {
    0xdb1b6dc0u, 0xdf05, 0x11db, 0x8c01, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_SNAPSHOT = &__c_xa_iid_snapshot;
static const struct XAInterfaceID_ __c_xa_iid_streaminformation = {
    0x3a628fe0u, 0x1238, 0x11de, 0xad9f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_STREAMINFORMATION = &__c_xa_iid_streaminformation;
static const struct XAInterfaceID_ __c_xa_iid_threadsync = {
    0xf3599ea0u, 0xf776, 0x11db, 0xb3ea, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_THREADSYNC = &__c_xa_iid_threadsync;
static const struct XAInterfaceID_ __c_xa_iid_vibra = {
    0xfe374c00u, 0xf776, 0x11db, 0xa8f0, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_VIBRA = &__c_xa_iid_vibra;
const XAInterfaceID XA_IID_VIDEODECODERCAPABILITIES =
    &__c_xa_iid_videodecodercapabilities.xa;
static const struct XAInterfaceID_ __c_xa_iid_videoencoder = {
    0x9444db60u, 0xdf06, 0x11db, 0xb311, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_VIDEOENCODER = &__c_xa_iid_videoencoder;
static const struct XAInterfaceID_ __c_xa_iid_videoencodercapabilities = {
    0x5aef2760u, 0xe872, 0x11db, 0x849f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_VIDEOENCODERCAPABILITIES =
    &__c_xa_iid_videoencodercapabilities;
static const struct XAInterfaceID_ __c_xa_iid_videopostprocessing = {
    0x898b6820u, 0x7e6e, 0x11dd, 0x8caf, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_VIDEOPOSTPROCESSING = &__c_xa_iid_videopostprocessing;
static const struct XAInterfaceID_ __c_xa_iid_volume = {
    0x088ba520u, 0xf777, 0x11db, 0xa5e3, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const XAInterfaceID XA_IID_VOLUME = &__c_xa_iid_volume;

static inline XAresult xaQueryNumSupportedEngineInterfaces(XAuint32 *count) {
  return __c_android_engine_count(count);
}

static inline XAresult xaQuerySupportedEngineInterfaces(XAuint32 index,
                                                        XAInterfaceID *out) {
  if (!out) {
    return XA_RESULT_PARAMETER_INVALID;
  }
  const __c_android_iid *id = __c_android_engine_id(index);
  *out = id ? &id->xa : NULL;
  return id ? XA_RESULT_SUCCESS : XA_RESULT_PARAMETER_INVALID;
}
#endif
