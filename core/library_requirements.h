#ifndef ZIRAN_LIBRARY_REQUIREMENTS_H
#define ZIRAN_LIBRARY_REQUIREMENTS_H

/* Indexed before resolution, including while binding a cycle. Zero means
 * absent. Object, proxy and method requests accumulate masks of parts.
 * Discovery resolves requests in dependency order into LibraryRequest edges. */
enum LibraryRequirement {
  LIBRARY_JSON,
  LIBRARY_OBJECT,
  LIBRARY_CONSOLE,
  LIBRARY_MATH,
  LIBRARY_REFLECT,
  LIBRARY_PROXY,
  LIBRARY_PROMISE,
  LIBRARY_PRIMITIVE,
  LIBRARY_FUNCTION,
  LIBRARY_ARRAY_ASYNC,
  LIBRARY_DISPOSABLE,
  LIBRARY_ASYNC_DISPOSABLE,
  LIBRARY_ITERATOR,
  LIBRARY_COLLECTIONS,
  LIBRARY_ARGUMENTS,
  LIBRARY_TABLES,
  LIBRARY_METHODS,
  LIBRARY_TEMPORAL,
  LIBRARY_INTL,
  LIBRARY_CLONE,
  LIBRARY_ENCODING,
  LIBRARY_PREDICATES,
  LIBRARY_ESCAPE,
  LIBRARY_LOCALE,
  LIBRARY_REGEXP,
  LIBRARY_DATE,
  LIBRARY_DATE_LOCALE,
  LIBRARY_COUNT
};

/* Part of LIBRARY_FUNCTION: a function is called with a receiver of its own. */
enum { FUNCTION_RECEIVER = 2 };

#endif
