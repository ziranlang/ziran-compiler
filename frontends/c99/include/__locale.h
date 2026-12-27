#ifndef ZIRAN_LOCALE_TYPES_H
#define ZIRAN_LOCALE_TYPES_H

/* Bionic selects a single encoding for all categories. A locale handle is
 * a snapshot. The global selection is shared by all units in this image. */
typedef struct __c_locale {
  int ascii;
} *locale_t;
struct __c_locale __c_global_locale;
locale_t __c_selected_locale;
#define LC_GLOBAL_LOCALE (&__c_global_locale)

static inline int __c_ascii_locale(void) {
  return __c_selected_locale ? __c_selected_locale->ascii : __c_global_locale.ascii;
}
#endif
