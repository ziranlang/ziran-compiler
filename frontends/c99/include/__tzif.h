#ifndef ZIRAN_C99_TZIF_H
#define ZIRAN_C99_TZIF_H
/* Keep the time module's private functions and ZX shorthand local to this adapter. */
#ifndef ZIRAN_ZX_APP_H
zx_value __zxv_box(int tag, ...);
zx_value __zxv_props(const char *key, ...);
zx_value __zxv_protect_call(zx_value function, ...);
#define Value zx_value
#define zx(x) __zxv_box(0, (x))
#define zx_props __zxv_props
#define zx_get(o, k) zxv_get((o), zx(k))
#define zx_set(o, k, v) zxv_set((o), zx(k), zx(v))
#define zx_number(x) zxv_as_number(zx(x))
#define zx_length zxv_length
#define zx_array zxv_array
#endif
#define invalid_zone __c_tz_invalid_zone
#define tz_missing __c_tz_tz_missing
#define octet __c_tz_octet
#define signed_field __c_tz_signed_field
#define zone_text __c_tz_zone_text
#define field __c_tz_field
#define zone_type __c_tz_zone_type
#define digits __c_tz_digits
#define hms __c_tz_hms
#define abbreviation __c_tz_abbreviation
#define rule __c_tz_rule
#define footer __c_tz_footer
#define boundary __c_tz_boundary
#define recurring __c_tz_recurring
#define load_tzif __c_tz_load_tzif
#define type_at __c_tz_type_at
#define zone_offset __c_tz_zone_offset
#define tz_transition __c_tz_tz_transition
#include "../../../../../modules/time/tzif.h"
#undef invalid_zone
#undef tz_missing
#undef octet
#undef signed_field
#undef zone_text
#undef field
#undef zone_type
#undef digits
#undef hms
#undef abbreviation
#undef rule
#undef footer
#undef boundary
#undef recurring
#undef load_tzif
#undef type_at
#undef zone_offset
#undef tz_transition
#ifndef ZIRAN_ZX_APP_H
#undef Value
#undef zx
#undef zx_props
#undef zx_get
#undef zx_set
#undef zx_number
#undef zx_length
#undef zx_array
#endif

static void __c_tz_invalid_zone(void) {
  zxv_throw(zxv_number(ENOENT));
}

/* Bionic limits the component fields before combining them into seconds.
 * The TZif parser also accepts offsets in transition rules outside one day. */
static inline void __c_tz_validate_offset(const char **s) {
  if (**s == '+' || **s == '-') {
    (*s)++;
  }
  if (__c_tz_digits(s) > 167) {
    __c_tz_invalid_zone();
  }
  if (**s == ':') {
    (*s)++;
    if (__c_tz_digits(s) > 59) {
      __c_tz_invalid_zone();
    }
    if (**s == ':') {
      (*s)++;
      if (__c_tz_digits(s) > 60) {
        __c_tz_invalid_zone();
      }
    }
  }
}

static zx_value __c_tz_parse(zx_value input, zx_value file) {
  zx_value z = zxv_object();
  if (zxv_truth(file)) {
    __c_tz_load_tzif(z, input);
  } else {
    int n = (int)zxv_length(input);
    if (n >= 256) {
      __c_tz_invalid_zone();
    }
    char buf[256];
    for (int i = 0; i < n; i++) {
      buf[i] = (char)zxv_char_code(input, i);
    }
    buf[n] = 0;
    const char *p = buf;
    __c_tz_abbreviation(&p);
    __c_tz_validate_offset(&p);
    if (*p) {
      __c_tz_abbreviation(&p);
      if (*p != ',') {
        __c_tz_validate_offset(&p);
      }
    }
    zxv_set(z, zxv_string("at"), zxv_array());
    __c_tz_footer(z, input);
  }
  return z;
}
#endif
