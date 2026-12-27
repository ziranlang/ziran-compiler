#ifndef ZIRAN_PYTHON_METHOD_NAMES_H
#define ZIRAN_PYTHON_METHOD_NAMES_H

/* The methods of builtin types. The parser binds them when they are read as a value,
 * hasattr and getattr look them up. */
#define PY_LIST_METHODS                                                                \
  " append clear copy count extend index insert pop remove reverse sort "
#define PY_TUPLE_METHODS " count index "
#define PY_RANGE_METHODS " count index "
#define PY_DICT_METHODS                                                                \
  " __repr__ __ior__ __ror__ __or__ __eq__ __len__ __reversed__ __iter__ "             \
  "__contains__ __delitem__ __setitem__ __getitem__ clear copy pop get popitem "       \
  "fromkeys items keys setdefault update values "
#define PY_FROZENSET_METHODS                                                           \
  " copy difference intersection isdisjoint issubset issuperset symmetric_difference " \
  "union "
#define PY_SET_METHODS                                                                 \
  PY_FROZENSET_METHODS "add clear difference_update discard intersection_update pop "  \
                       "remove symmetric_difference_update update "
#define PY_FACTORY_METHODS " maketrans fromhex from_bytes "
#define PY_STR_METHODS                                                                 \
  " join splitlines encode islower isupper lower upper format "                        \
  "format_map maketrans " PY_SHARED_METHODS PY_UNICODE_METHODS
/* These need Unicode data for str. For bytes they are limited to ASCII. */
#define PY_ASCII_METHODS                                                               \
  "capitalize isalnum isalpha isascii isdigit isspace istitle swapcase title "         \
  "translate "
#define PY_UNICODE_METHODS                                                             \
  PY_ASCII_METHODS "casefold isdecimal isidentifier isnumeric isprintable "
/* The same for str and bytes. */
#define PY_SHARED_METHODS                                                              \
  "center count endswith expandtabs find index ljust lstrip partition removeprefix "   \
  "removesuffix replace rfind rindex rjust rpartition rsplit rstrip split startswith " \
  "strip zfill "
#define PY_BYTES_METHODS                                                               \
  " hex fromhex maketrans join splitlines decode islower isupper lower "               \
  "upper " PY_SHARED_METHODS PY_ASCII_METHODS
#define PY_MUTABLE_BYTES_METHODS " append clear copy extend insert pop remove reverse "
#define PY_BYTEARRAY_METHODS PY_BYTES_METHODS PY_MUTABLE_BYTES_METHODS
#define PY_INT_METHODS                                                                 \
  " as_integer_ratio bit_count bit_length conjugate from_bytes is_integer to_bytes "
#define PY_COMPLEX_METHODS " conjugate "
#define PY_FLOAT_METHODS " as_integer_ratio conjugate fromhex hex is_integer "
#define PY_MEMORYVIEW_METHODS " cast hex "

#endif
