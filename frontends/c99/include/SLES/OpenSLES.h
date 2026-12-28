#ifndef ZIRAN_C99_OPENSLES_H
#define ZIRAN_C99_OPENSLES_H
#include <__android_engine.h>

typedef uint8_t SLuint8;
typedef uint16_t SLuint16;
typedef uint32_t SLuint32;
typedef SLuint32 SLresult;
typedef const struct SLInterfaceID_ *SLInterfaceID;
#define SL_RESULT_SUCCESS ((SLuint32)0)
#define SL_RESULT_PARAMETER_INVALID ((SLuint32)2)

static const struct SLInterfaceID_ __c_sl_iid_3dcommit = {
    0x3564ad80u, 0xdd0f, 0x11db, 0x9e19, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DCOMMIT = &__c_sl_iid_3dcommit;
static const struct SLInterfaceID_ __c_sl_iid_3ddoppler = {
    0xb45c9a80u, 0xddd2, 0x11db, 0xb028, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DDOPPLER = &__c_sl_iid_3ddoppler;
static const struct SLInterfaceID_ __c_sl_iid_3dgrouping = {
    0xebe844e0u, 0xddd2, 0x11db, 0xb510, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DGROUPING = &__c_sl_iid_3dgrouping;
static const struct SLInterfaceID_ __c_sl_iid_3dlocation = {
    0x2b878020u, 0xddd3, 0x11db, 0x8a01, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DLOCATION = &__c_sl_iid_3dlocation;
static const struct SLInterfaceID_ __c_sl_iid_3dmacroscopic = {
    0x5089aec0u, 0xddd3, 0x11db, 0x9ad3, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DMACROSCOPIC = &__c_sl_iid_3dmacroscopic;
static const struct SLInterfaceID_ __c_sl_iid_3dsource = {
    0x70bc7b00u, 0xddd3, 0x11db, 0xa873, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_3DSOURCE = &__c_sl_iid_3dsource;
static const struct SLInterfaceID_ __c_sl_iid_audiodecodercapabilities = {
    0x3fe5a3a0u, 0xfcc6, 0x11db, 0x94ac, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_AUDIODECODERCAPABILITIES =
    &__c_sl_iid_audiodecodercapabilities;
static const struct SLInterfaceID_ __c_sl_iid_audioencoder = {
    0xd7d5af7au, 0x351c, 0x41a6, 0x94ec, {0x1a, 0xc9, 0x5c, 0x71, 0x82, 0x2c}};
const SLInterfaceID SL_IID_AUDIOENCODER = &__c_sl_iid_audioencoder;
static const struct SLInterfaceID_ __c_sl_iid_audioencodercapabilities = {
    0x0f52a340u, 0xfcd1, 0x11db, 0xa993, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_AUDIOENCODERCAPABILITIES =
    &__c_sl_iid_audioencodercapabilities;
static const struct SLInterfaceID_ __c_sl_iid_audioiodevicecapabilities = {
    0xb2564dc0u, 0xddd3, 0x11db, 0xbd62, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_AUDIOIODEVICECAPABILITIES =
    &__c_sl_iid_audioiodevicecapabilities;
static const struct SLInterfaceID_ __c_sl_iid_bassboost = {
    0x0634f220u, 0xddd4, 0x11db, 0xa0fc, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_BASSBOOST = &__c_sl_iid_bassboost;
static const struct SLInterfaceID_ __c_sl_iid_bufferqueue = {
    0x2bc99cc0u, 0xddd4, 0x11db, 0x8d99, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_BUFFERQUEUE = &__c_sl_iid_bufferqueue;
static const struct SLInterfaceID_ __c_sl_iid_devicevolume = {
    0xe1634760u, 0xf3e2, 0x11db, 0x9ca9, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_DEVICEVOLUME = &__c_sl_iid_devicevolume;
const SLInterfaceID SL_IID_DYNAMICINTERFACEMANAGEMENT =
    &__c_sl_iid_dynamicinterfacemanagement.sl;
static const struct SLInterfaceID_ __c_sl_iid_dynamicsource = {
    0xc55cc100u, 0x038b, 0x11dc, 0xbb45, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_DYNAMICSOURCE = &__c_sl_iid_dynamicsource;
static const struct SLInterfaceID_ __c_sl_iid_effectsend = {
    0x56e7d200u, 0xddd4, 0x11db, 0xaefb, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_EFFECTSEND = &__c_sl_iid_effectsend;
const SLInterfaceID SL_IID_ENGINE = &__c_sl_iid_engine.sl;
static const struct SLInterfaceID_ __c_sl_iid_enginecapabilities = {
    0x8320d0a0u, 0xddd5, 0x11db, 0xa1b1, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ENGINECAPABILITIES = &__c_sl_iid_enginecapabilities;
static const struct SLInterfaceID_ __c_sl_iid_environmentalreverb = {
    0xc2e5d5f0u, 0x94bd, 0x4763, 0x9cac, {0x4e, 0x23, 0x4d, 0x06, 0x83, 0x9e}};
const SLInterfaceID SL_IID_ENVIRONMENTALREVERB = &__c_sl_iid_environmentalreverb;
static const struct SLInterfaceID_ __c_sl_iid_equalizer = {
    0x0bed4300u, 0xddd6, 0x11db, 0x8f34, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_EQUALIZER = &__c_sl_iid_equalizer;
static const struct SLInterfaceID_ __c_sl_iid_led = {
    0x2cc1cd80u, 0xddd6, 0x11db, 0x807e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_LED = &__c_sl_iid_led;
static const struct SLInterfaceID_ __c_sl_iid_metadataextraction = {
    0xaa5b1f80u, 0xddd6, 0x11db, 0xac8e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_METADATAEXTRACTION = &__c_sl_iid_metadataextraction;
static const struct SLInterfaceID_ __c_sl_iid_metadatatraversal = {
    0xc43662c0u, 0xddd6, 0x11db, 0xa7ab, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_METADATATRAVERSAL = &__c_sl_iid_metadatatraversal;
static const struct SLInterfaceID_ __c_sl_iid_midimessage = {
    0xddf4a820u, 0xddd6, 0x11db, 0xb174, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_MIDIMESSAGE = &__c_sl_iid_midimessage;
static const struct SLInterfaceID_ __c_sl_iid_midimutesolo = {
    0x039eaf80u, 0xddd7, 0x11db, 0x9a02, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_MIDIMUTESOLO = &__c_sl_iid_midimutesolo;
static const struct SLInterfaceID_ __c_sl_iid_miditempo = {
    0x1f347400u, 0xddd7, 0x11db, 0xa7ce, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_MIDITEMPO = &__c_sl_iid_miditempo;
static const struct SLInterfaceID_ __c_sl_iid_miditime = {
    0x3da51de0u, 0xddd7, 0x11db, 0xaf70, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_MIDITIME = &__c_sl_iid_miditime;
static const struct SLInterfaceID_ __c_sl_iid_mutesolo = {
    0x5a28ebe0u, 0xddd7, 0x11db, 0x8220, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_MUTESOLO = &__c_sl_iid_mutesolo;
const SLInterfaceID SL_IID_NULL = &__c_sl_iid_null.sl;
const SLInterfaceID SL_IID_OBJECT = &__c_sl_iid_object.sl;
static const struct SLInterfaceID_ __c_sl_iid_outputmix = {
    0x97750f60u, 0xddd7, 0x11db, 0x92b1, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_OUTPUTMIX = &__c_sl_iid_outputmix;
static const struct SLInterfaceID_ __c_sl_iid_pitch = {
    0xc7e8ee00u, 0xddd7, 0x11db, 0xa42c, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_PITCH = &__c_sl_iid_pitch;
static const struct SLInterfaceID_ __c_sl_iid_play = {
    0xef0bd9c0u, 0xddd7, 0x11db, 0xbf49, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_PLAY = &__c_sl_iid_play;
static const struct SLInterfaceID_ __c_sl_iid_playbackrate = {
    0x2e3b2a40u, 0xddda, 0x11db, 0xa349, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_PLAYBACKRATE = &__c_sl_iid_playbackrate;
static const struct SLInterfaceID_ __c_sl_iid_prefetchstatus = {
    0x2a41ee80u, 0xddd8, 0x11db, 0xa41f, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_PREFETCHSTATUS = &__c_sl_iid_prefetchstatus;
static const struct SLInterfaceID_ __c_sl_iid_presetreverb = {
    0x47382d60u, 0xddd8, 0x11db, 0xbf3a, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_PRESETREVERB = &__c_sl_iid_presetreverb;
static const struct SLInterfaceID_ __c_sl_iid_ratepitch = {
    0x61b62e60u, 0xddda, 0x11db, 0x9eb8, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_RATEPITCH = &__c_sl_iid_ratepitch;
static const struct SLInterfaceID_ __c_sl_iid_record = {
    0xc5657aa0u, 0xdddb, 0x11db, 0x82f7, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_RECORD = &__c_sl_iid_record;
static const struct SLInterfaceID_ __c_sl_iid_seek = {
    0xd43135a0u, 0xdddc, 0x11db, 0xb458, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_SEEK = &__c_sl_iid_seek;
static const struct SLInterfaceID_ __c_sl_iid_threadsync = {
    0xf6ac6b40u, 0xdddc, 0x11db, 0xa62e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_THREADSYNC = &__c_sl_iid_threadsync;
static const struct SLInterfaceID_ __c_sl_iid_vibra = {
    0x169a8d60u, 0xdddd, 0x11db, 0x923d, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_VIBRA = &__c_sl_iid_vibra;
static const struct SLInterfaceID_ __c_sl_iid_virtualizer = {
    0x37cc2c00u, 0xdddd, 0x11db, 0x8577, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_VIRTUALIZER = &__c_sl_iid_virtualizer;
static const struct SLInterfaceID_ __c_sl_iid_visualization = {
    0xe46b26a0u, 0xdddd, 0x11db, 0x8afd, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_VISUALIZATION = &__c_sl_iid_visualization;
static const struct SLInterfaceID_ __c_sl_iid_volume = {
    0x09e8ede0u, 0xddde, 0x11db, 0xb4f6, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_VOLUME = &__c_sl_iid_volume;

static inline SLresult slQueryNumSupportedEngineInterfaces(SLuint32 *count) {
  return __c_android_engine_count(count);
}

static inline SLresult slQuerySupportedEngineInterfaces(SLuint32 index,
                                                        SLInterfaceID *out) {
  if (!out) {
    return SL_RESULT_PARAMETER_INVALID;
  }
  const __c_android_iid *id = __c_android_engine_id(index);
  *out = id ? &id->sl : NULL;
  return id ? SL_RESULT_SUCCESS : SL_RESULT_PARAMETER_INVALID;
}
#endif
