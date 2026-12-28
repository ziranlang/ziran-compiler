#ifndef ZIRAN_C99_ANDROID_CONFIGURATION_H
#define ZIRAN_C99_ANDROID_CONFIGURATION_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

/* Resource qualifiers from the Android NDK configuration.h API. */
enum {
  ACONFIGURATION_ORIENTATION_ANY = 0x0000,
  ACONFIGURATION_ORIENTATION_PORT = 0x0001,
  ACONFIGURATION_ORIENTATION_LAND = 0x0002,
  ACONFIGURATION_ORIENTATION_SQUARE = 0x0003,
  ACONFIGURATION_TOUCHSCREEN_ANY = 0x0000,
  ACONFIGURATION_TOUCHSCREEN_NOTOUCH = 0x0001,
  ACONFIGURATION_TOUCHSCREEN_STYLUS = 0x0002,
  ACONFIGURATION_TOUCHSCREEN_FINGER = 0x0003,
  ACONFIGURATION_DENSITY_DEFAULT = 0,
  ACONFIGURATION_DENSITY_LOW = 120,
  ACONFIGURATION_DENSITY_MEDIUM = 160,
  ACONFIGURATION_DENSITY_TV = 213,
  ACONFIGURATION_DENSITY_HIGH = 240,
  ACONFIGURATION_DENSITY_XHIGH = 320,
  ACONFIGURATION_DENSITY_XXHIGH = 480,
  ACONFIGURATION_DENSITY_XXXHIGH = 640,
  ACONFIGURATION_DENSITY_ANY = 0xfffe,
  ACONFIGURATION_DENSITY_NONE = 0xffff,
  ACONFIGURATION_KEYBOARD_ANY = 0x0000,
  ACONFIGURATION_KEYBOARD_NOKEYS = 0x0001,
  ACONFIGURATION_KEYBOARD_QWERTY = 0x0002,
  ACONFIGURATION_KEYBOARD_12KEY = 0x0003,
  ACONFIGURATION_NAVIGATION_ANY = 0x0000,
  ACONFIGURATION_NAVIGATION_NONAV = 0x0001,
  ACONFIGURATION_NAVIGATION_DPAD = 0x0002,
  ACONFIGURATION_NAVIGATION_TRACKBALL = 0x0003,
  ACONFIGURATION_NAVIGATION_WHEEL = 0x0004,
  ACONFIGURATION_KEYSHIDDEN_ANY = 0x0000,
  ACONFIGURATION_KEYSHIDDEN_NO = 0x0001,
  ACONFIGURATION_KEYSHIDDEN_YES = 0x0002,
  ACONFIGURATION_KEYSHIDDEN_SOFT = 0x0003,
  ACONFIGURATION_NAVHIDDEN_ANY = 0x0000,
  ACONFIGURATION_NAVHIDDEN_NO = 0x0001,
  ACONFIGURATION_NAVHIDDEN_YES = 0x0002,
  ACONFIGURATION_SCREENSIZE_ANY = 0x00,
  ACONFIGURATION_SCREENSIZE_SMALL = 0x01,
  ACONFIGURATION_SCREENSIZE_NORMAL = 0x02,
  ACONFIGURATION_SCREENSIZE_LARGE = 0x03,
  ACONFIGURATION_SCREENSIZE_XLARGE = 0x04,
  ACONFIGURATION_SCREENLONG_ANY = 0x00,
  ACONFIGURATION_SCREENLONG_NO = 0x1,
  ACONFIGURATION_SCREENLONG_YES = 0x2,
  ACONFIGURATION_SCREENROUND_ANY = 0x00,
  ACONFIGURATION_SCREENROUND_NO = 0x1,
  ACONFIGURATION_SCREENROUND_YES = 0x2,
  ACONFIGURATION_WIDE_COLOR_GAMUT_ANY = 0x00,
  ACONFIGURATION_WIDE_COLOR_GAMUT_NO = 0x1,
  ACONFIGURATION_WIDE_COLOR_GAMUT_YES = 0x2,
  ACONFIGURATION_HDR_ANY = 0x00,
  ACONFIGURATION_HDR_NO = 0x1,
  ACONFIGURATION_HDR_YES = 0x2,
  ACONFIGURATION_UI_MODE_TYPE_ANY = 0x00,
  ACONFIGURATION_UI_MODE_TYPE_NORMAL = 0x01,
  ACONFIGURATION_UI_MODE_TYPE_DESK = 0x02,
  ACONFIGURATION_UI_MODE_TYPE_CAR = 0x03,
  ACONFIGURATION_UI_MODE_TYPE_TELEVISION = 0x04,
  ACONFIGURATION_UI_MODE_TYPE_APPLIANCE = 0x05,
  ACONFIGURATION_UI_MODE_TYPE_WATCH = 0x06,
  ACONFIGURATION_UI_MODE_TYPE_VR_HEADSET = 0x07,
  ACONFIGURATION_UI_MODE_NIGHT_ANY = 0x00,
  ACONFIGURATION_UI_MODE_NIGHT_NO = 0x1,
  ACONFIGURATION_UI_MODE_NIGHT_YES = 0x2,
  ACONFIGURATION_SCREEN_WIDTH_DP_ANY = 0x0000,
  ACONFIGURATION_SCREEN_HEIGHT_DP_ANY = 0x0000,
  ACONFIGURATION_SMALLEST_SCREEN_WIDTH_DP_ANY = 0x0000,
  ACONFIGURATION_LAYOUTDIR_ANY = 0x00,
  ACONFIGURATION_LAYOUTDIR_LTR = 0x01,
  ACONFIGURATION_LAYOUTDIR_RTL = 0x02,
  ACONFIGURATION_MCC = 0x0001,
  ACONFIGURATION_MNC = 0x0002,
  ACONFIGURATION_LOCALE = 0x0004,
  ACONFIGURATION_TOUCHSCREEN = 0x0008,
  ACONFIGURATION_KEYBOARD = 0x0010,
  ACONFIGURATION_KEYBOARD_HIDDEN = 0x0020,
  ACONFIGURATION_NAVIGATION = 0x0040,
  ACONFIGURATION_ORIENTATION = 0x0080,
  ACONFIGURATION_DENSITY = 0x0100,
  ACONFIGURATION_SCREEN_SIZE = 0x0200,
  ACONFIGURATION_VERSION = 0x0400,
  ACONFIGURATION_SCREEN_LAYOUT = 0x0800,
  ACONFIGURATION_UI_MODE = 0x1000,
  ACONFIGURATION_SMALLEST_SCREEN_SIZE = 0x2000,
  ACONFIGURATION_LAYOUTDIR = 0x4000,
  ACONFIGURATION_SCREEN_ROUND = 0x8000,
  ACONFIGURATION_COLOR_MODE = 0x10000,
  ACONFIGURATION_GRAMMATICAL_GENDER = 0x20000,
  ACONFIGURATION_MNC_ZERO = 0xffff,
  ACONFIGURATION_GRAMMATICAL_GENDER_ANY = 0,
  ACONFIGURATION_GRAMMATICAL_GENDER_NEUTER = 1,
  ACONFIGURATION_GRAMMATICAL_GENDER_FEMININE = 2,
  ACONFIGURATION_GRAMMATICAL_GENDER_MASCULINE = 3,
};

/* This is image-local state. Keep packed qualifiers independent and apply
 * the NDK field widths on writes without exposing a device struct layout. */
typedef struct AConfiguration {
  uint16_t mcc, mnc, density, sdk, width, height, smallest;
  uint8_t orientation, touchscreen, keyboard, navigation;
  uint8_t keys_hidden, nav_hidden, size, long_screen, round_screen;
  uint8_t mode_type, night, direction, gender;
  char language[2], country[2];
} AConfiguration;

static inline AConfiguration *AConfiguration_new(void) {
  return (AConfiguration *)calloc(1, sizeof(AConfiguration));
}

static inline void AConfiguration_delete(AConfiguration *config) {
  free(config);
}

static inline void AConfiguration_copy(AConfiguration *dest, AConfiguration *src) {
  *dest = *src;
}

#define __c_config_field(name, member, mask)                                           \
  static inline int32_t AConfiguration_get##name(AConfiguration *config) {             \
    return config->member;                                                             \
  }                                                                                    \
  static inline void AConfiguration_set##name(AConfiguration *config, int32_t value) { \
    config->member = value & (mask);                                                   \
  }

// clang-format off
__c_config_field(Mcc, mcc, 0xffff)
__c_config_field(Mnc, mnc, 0xffff)
__c_config_field(Orientation, orientation, 0xff)
__c_config_field(Touchscreen, touchscreen, 0xff)
__c_config_field(Density, density, 0xffff)
__c_config_field(Keyboard, keyboard, 0xff)
__c_config_field(Navigation, navigation, 0xff)
__c_config_field(KeysHidden, keys_hidden, 3)
__c_config_field(NavHidden, nav_hidden, 3)
__c_config_field(SdkVersion, sdk, 0xffff)
__c_config_field(ScreenSize, size, 15)
__c_config_field(ScreenLong, long_screen, 3)
__c_config_field(ScreenRound, round_screen, 3)
__c_config_field(UiModeType, mode_type, 15)
__c_config_field(UiModeNight, night, 3)
__c_config_field(ScreenWidthDp, width, 0xffff)
__c_config_field(ScreenHeightDp, height, 0xffff)
__c_config_field(SmallestScreenWidthDp, smallest, 0xffff)
__c_config_field(LayoutDirection, direction, 3)
__c_config_field(GrammaticalGender, gender, 3)
// clang-format on
#undef __c_config_field

                                        static inline void AConfiguration_setLanguage(
                                            AConfiguration *config, const char *code) {
  memcpy(config->language, code, 2);
}

static inline void AConfiguration_getLanguage(AConfiguration *config, char *code) {
  memcpy(code, config->language, 2);
}

static inline void AConfiguration_setCountry(AConfiguration *config, const char *code) {
  memcpy(config->country, code, 2);
}

static inline void AConfiguration_getCountry(AConfiguration *config, char *code) {
  memcpy(code, config->country, 2);
}

static inline int32_t AConfiguration_diff(AConfiguration *a, AConfiguration *b) {
  int32_t bits = 0;
  if (a->mcc != b->mcc) {
    bits |= ACONFIGURATION_MCC;
  }
  if (a->mnc != b->mnc) {
    bits |= ACONFIGURATION_MNC;
  }
  if (memcmp(a->language, b->language, 2) || memcmp(a->country, b->country, 2)) {
    bits |= ACONFIGURATION_LOCALE;
  }
  if (a->orientation != b->orientation) {
    bits |= ACONFIGURATION_ORIENTATION;
  }
  if (a->touchscreen != b->touchscreen) {
    bits |= ACONFIGURATION_TOUCHSCREEN;
  }
  if (a->density != b->density) {
    bits |= ACONFIGURATION_DENSITY;
  }
  if (a->keyboard != b->keyboard) {
    bits |= ACONFIGURATION_KEYBOARD;
  }
  if (a->navigation != b->navigation) {
    bits |= ACONFIGURATION_NAVIGATION;
  }
  if (a->keys_hidden != b->keys_hidden || a->nav_hidden != b->nav_hidden) {
    bits |= ACONFIGURATION_KEYBOARD_HIDDEN;
  }
  if (a->sdk != b->sdk) {
    bits |= ACONFIGURATION_VERSION;
  }
  if (a->width != b->width || a->height != b->height) {
    bits |= ACONFIGURATION_SCREEN_SIZE;
  }
  if (a->smallest != b->smallest) {
    bits |= ACONFIGURATION_SMALLEST_SCREEN_SIZE;
  }
  if (a->size != b->size || a->long_screen != b->long_screen) {
    bits |= ACONFIGURATION_SCREEN_LAYOUT;
  }
  if (a->round_screen != b->round_screen) {
    bits |= ACONFIGURATION_SCREEN_ROUND;
  }
  if (a->direction != b->direction) {
    bits |= ACONFIGURATION_LAYOUTDIR;
  }
  if (a->mode_type != b->mode_type || a->night != b->night) {
    bits |= ACONFIGURATION_UI_MODE;
  }
  if (a->gender != b->gender) {
    bits |= ACONFIGURATION_GRAMMATICAL_GENDER;
  }
  return bits;
}

#include <android/__configuration_match.h>
#endif
