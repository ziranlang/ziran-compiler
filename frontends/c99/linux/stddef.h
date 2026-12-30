/* The C library asks for single types with __need_NAME. */
#if !defined(__need_size_t) && !defined(__need_ptrdiff_t) &&                           \
    !defined(__need_wchar_t) && !defined(__need_NULL) && !defined(__need_wint_t) &&    \
    !defined(__need___va_list)
#define __need_all
#endif

#if (defined(__need_all) || defined(__need_size_t)) && !defined(__ziran_size_t)
#define __ziran_size_t
typedef __SIZE_TYPE__ size_t;
#endif

#if (defined(__need_all) || defined(__need_ptrdiff_t)) && !defined(__ziran_ptrdiff_t)
#define __ziran_ptrdiff_t
typedef __PTRDIFF_TYPE__ ptrdiff_t;
#endif

#if (defined(__need_all) || defined(__need_wchar_t)) && !defined(__ziran_wchar_t)
#define __ziran_wchar_t
typedef __WCHAR_TYPE__ wchar_t;
#endif

#if defined(__need_wint_t) && !defined(__ziran_wint_t)
#define __ziran_wint_t
typedef __WINT_TYPE__ wint_t;
#endif

#if defined(__need_all) || defined(__need_NULL)
#undef NULL
#define NULL ((void *)0)
#endif

#if defined(__need_all) && !defined(__ziran_max_align_t)
#define __ziran_max_align_t
#define offsetof(type, member) __builtin_offsetof(type, member)

typedef struct {
  long long __max_align_ll __attribute__((aligned(8)));
  long double __max_align_ld __attribute__((aligned(16)));
} max_align_t;
#endif

#undef __need_all
#undef __need_size_t
#undef __need_ptrdiff_t
#undef __need_wchar_t
#undef __need_wint_t
#undef __need_NULL
