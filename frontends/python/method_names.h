#ifndef ZIRAN_PYTHON_METHOD_NAMES_H
#define ZIRAN_PYTHON_METHOD_NAMES_H

/* The methods of builtin types. The parser binds them when they are read as a value,
 * hasattr and getattr look them up. */
#define PY_LIST_METHODS                                                                \
  " append clear copy count extend index insert pop remove reverse sort "
#define PY_TUPLE_METHODS " count index "
#define PY_DICT_METHODS                                                                \
  " __repr__ __ior__ __ror__ __or__ __eq__ __len__ __reversed__ __iter__ "             \
  "__contains__ __delitem__ __setitem__ __getitem__ clear copy pop get popitem "       \
  "fromkeys items keys setdefault update values "
#define PY_SET_METHODS                                                                 \
  " add clear copy difference difference_update discard intersection "                 \
  "intersection_update isdisjoint issubset issuperset pop remove "                     \
  "symmetric_difference symmetric_difference_update union update "
#define PY_STR_METHODS                                                                 \
  " join splitlines encode endswith find islower isupper lower replace split "         \
  "startswith strip upper "
#define PY_BYTES_METHODS " hex join splitlines decode "
#define PY_BYTEARRAY_METHODS " hex decode "
#define PY_MEMORYVIEW_METHODS " hex "

#endif
