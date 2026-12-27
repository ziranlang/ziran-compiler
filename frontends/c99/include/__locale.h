#ifndef ZIRAN_LOCALE_TYPES_H
#define ZIRAN_LOCALE_TYPES_H

/* All supported handles use the portable C locale. Keep them distinct so
 * callers can select, duplicate, restore and release them independently. */
typedef struct __c_locale {
  int categories;
} *locale_t;
#endif
