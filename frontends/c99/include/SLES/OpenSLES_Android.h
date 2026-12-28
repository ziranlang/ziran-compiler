#ifndef ZIRAN_C99_OPENSLES_ANDROID_H
#define ZIRAN_C99_OPENSLES_ANDROID_H
#include <SLES/OpenSLES.h>

static const struct SLInterfaceID_ __c_sl_iid_androidacousticechocancellation = {
    0x7b491460u, 0x8d4d, 0x11e0, 0xbd61, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDACOUSTICECHOCANCELLATION =
    &__c_sl_iid_androidacousticechocancellation;
static const struct SLInterfaceID_ __c_sl_iid_androidautomaticgaincontrol = {
    0x0a8abfe0u, 0x654c, 0x11e0, 0xba26, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDAUTOMATICGAINCONTROL =
    &__c_sl_iid_androidautomaticgaincontrol;
const SLInterfaceID SL_IID_ANDROIDBUFFERQUEUESOURCE =
    &__c_sl_iid_androidbufferqueuesource.sl;
static const struct SLInterfaceID_ __c_sl_iid_androidconfiguration = {
    0x89f6a7e0u, 0xbeac, 0x11df, 0x8b5c, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDCONFIGURATION = &__c_sl_iid_androidconfiguration;
static const struct SLInterfaceID_ __c_sl_iid_androideffect = {
    0xae12da60u, 0x99ac, 0x11df, 0xb456, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDEFFECT = &__c_sl_iid_androideffect;
const SLInterfaceID SL_IID_ANDROIDEFFECTCAPABILITIES =
    &__c_sl_iid_androideffectcapabilities.sl;
static const struct SLInterfaceID_ __c_sl_iid_androideffectsend = {
    0x7be462c0u, 0xbc43, 0x11df, 0x8670, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDEFFECTSEND = &__c_sl_iid_androideffectsend;
static const struct SLInterfaceID_ __c_sl_iid_androidnoisesuppression = {
    0x58b4b260u, 0x8e06, 0x11e0, 0xaa8e, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDNOISESUPPRESSION =
    &__c_sl_iid_androidnoisesuppression;
static const struct SLInterfaceID_ __c_sl_iid_androidsimplebufferqueue = {
    0x198e4940u, 0xc5d7, 0x11df, 0xa2a6, {0x00, 0x02, 0xa5, 0xd5, 0xc5, 0x1b}};
const SLInterfaceID SL_IID_ANDROIDSIMPLEBUFFERQUEUE =
    &__c_sl_iid_androidsimplebufferqueue;
#endif
