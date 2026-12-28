#ifndef ZIRAN_C99_ANDROID_CONFIGURATION_MATCH_H
#define ZIRAN_C99_ANDROID_CONFIGURATION_MATCH_H

/* NDK locale setters expose only packed language and country codes. Android
 * treats Tagalog and Filipino as equivalent when filtering resources. */
static inline unsigned __c_config_code(const char *code) {
  return ((unsigned char)code[0] << 8) | (unsigned char)code[1];
}

static inline unsigned __c_config_language(const char *code) {
  unsigned lang = __c_config_code(code);
  return lang == 0xad05 ? ('t' << 8) | 'l' : lang;
}

static inline int32_t AConfiguration_match(AConfiguration *a, AConfiguration *r) {
  if (__c_config_code(a->language) || __c_config_code(a->country)) {
    if (__c_config_language(a->language) != __c_config_language(r->language)) {
      return 0;
    }
    if (a->country[0] && memcmp(a->country, r->country, 2)) {
      return 0;
    }
  }
  if (a->smallest > r->smallest || a->height > r->height || a->width > r->width ||
      a->size > r->size || a->sdk > r->sdk) {
    return 0;
  }
  if (a->keys_hidden && a->keys_hidden != r->keys_hidden &&
      !(a->keys_hidden == ACONFIGURATION_KEYSHIDDEN_NO &&
        r->keys_hidden == ACONFIGURATION_KEYSHIDDEN_SOFT)) {
    return 0;
  }
  /* Density is always eligible for scaling. */
#define __c_eligible(field) (!a->field || a->field == r->field)
  return __c_eligible(mcc) && __c_eligible(mnc) && __c_eligible(gender) &&
         __c_eligible(direction) && __c_eligible(long_screen) &&
         __c_eligible(round_screen) && __c_eligible(orientation) &&
         __c_eligible(mode_type) && __c_eligible(night) && __c_eligible(touchscreen) &&
         __c_eligible(nav_hidden) && __c_eligible(keyboard) && __c_eligible(navigation);
#undef __c_eligible
}

/* Android 9 prefers downscaling when the request falls between densities.
 * Widen the products for the full range of unsigned density qualifiers. */
static inline int __c_config_density(int a, int b, int target) {
  if (a == ACONFIGURATION_DENSITY_ANY || b == ACONFIGURATION_DENSITY_ANY) {
    return a == ACONFIGURATION_DENSITY_ANY;
  }
  if (!a) {
    a = ACONFIGURATION_DENSITY_MEDIUM;
  }
  if (!b) {
    b = ACONFIGURATION_DENSITY_MEDIUM;
  }
  if (!target || target == ACONFIGURATION_DENSITY_ANY) {
    target = ACONFIGURATION_DENSITY_MEDIUM;
  }
  int high = a >= b ? a : b, low = a >= b ? b : a;
  if (target >= high) {
    return a >= b;
  }
  if (target <= low) {
    return a < b;
  }
  int prefer_low = (int64_t)(2 * low - target) * high > (int64_t)target * target;
  return prefer_low ? a < b : a >= b;
}

/* Both candidates have passed match. With no request only the presence of a
 * qualifier matters, in resource priority order. Density has no specificity. */
static inline int32_t AConfiguration_isBetterThan(AConfiguration *a, AConfiguration *b,
                                                  AConfiguration *r) {
#define __c_specific(field)                                                            \
  if (!!a->field != !!b->field)                                                        \
  return !!a->field
  __c_specific(mcc);
  __c_specific(mnc);
  if (!r) {
    __c_specific(language[0]);
    __c_specific(country[0]);
  } else if (r->language[0] || r->country[0]) {
    if (a->language[0] && !b->language[0]) {
      return 1;
    }
    if (__c_config_language(a->language) == __c_config_language(b->language)) {
      if (a->country[0] && !b->country[0]) {
        return 1;
      }
      if (!memcmp(a->country, b->country, 2) && !memcmp(a->language, r->language, 2) &&
          memcmp(b->language, r->language, 2)) {
        return 1;
      }
    }
  }
  __c_specific(gender);
  __c_specific(direction);
  if (r) {
    if (a->smallest != b->smallest) {
      return a->smallest > b->smallest;
    }
    /* Requested dimensions cancel when comparing the two total distances. */
    int delta = r->width ? (int)a->width - b->width : 0;
    if (r->height) {
      delta += (int)a->height - b->height;
    }
    if (delta) {
      return delta > 0;
    }
    if (a->size != b->size && r->size) {
      int normal = r->size >= ACONFIGURATION_SCREENSIZE_NORMAL
                       ? ACONFIGURATION_SCREENSIZE_NORMAL
                       : 0;
      int x = a->size ? a->size : normal, y = b->size ? b->size : normal;
      return x == y ? !!a->size : x > y;
    }
  } else {
    __c_specific(smallest);
    __c_specific(width);
    __c_specific(height);
    __c_specific(size);
  }
  __c_specific(long_screen);
  __c_specific(round_screen);
  __c_specific(orientation);
  __c_specific(mode_type);
  __c_specific(night);
  if (r && a->density != b->density) {
    return __c_config_density(a->density, b->density, r->density);
  }
  __c_specific(touchscreen);
  __c_specific(keys_hidden);
  if (r && a->keys_hidden != b->keys_hidden && r->keys_hidden) {
    return a->keys_hidden == r->keys_hidden;
  }
  __c_specific(nav_hidden);
  __c_specific(keyboard);
  __c_specific(navigation);
  if (r) {
    return a->sdk > b->sdk;
  }
  __c_specific(sdk);
#undef __c_specific
  return 0;
}
#endif
