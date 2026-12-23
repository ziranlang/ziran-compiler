#ifndef ZIRAN_PYTHON_COLLECTION_OPS_H
#define ZIRAN_PYTHON_COLLECTION_OPS_H

#include "method_names.h"

/* Set operators. Undefined means that no set takes part. A set applies Python's key
 * rules in has, add and delete, so elements never move through a plain Set. */
static const char collection_op_source[] =
    "function $isKeyView(value) {\n"
    "  const name = value?.$type?.__name__;\n"
    "  return name === 'dict_keys' || name === 'dict_items';\n"
    "}\n"
    "function $commonItems(a, b) {\n"
    "  // Like CPython, take the elements of the smaller operand.\n"
    "  const swap = $len(b) > $len(a), large = $set(swap ? b : a);\n"
    "  return Array.from($iter(swap ? a : b)).filter((item) => large.has(item));\n"
    "}\n"
    "function $changeSet(op, target, other) {\n"
    "  if (op === '&') {\n"
    "    const items = $commonItems(target, other);\n"
    "    target.clear();\n"
    "    for (const item of items) target.add(item);\n"
    "    return target;\n"
    "  }\n"
    "  for (const item of Array.from($iter(other))) {\n"
    "    if (op === '|') target.add(item);\n"
    "    else if (!target.delete(item) && op === '^') target.add(item);\n"
    "  }\n"
    "  return target;\n"
    "}\n"
    "function $collectionOp(op, a, b, inplace) {\n"
    "  const name = op === '|' ? 'or__' : op === '&' ? 'and__' : op === '-' ? 'sub__' "
    ":\n"
    "    op === '^' ? 'xor__' : '';\n"
    "  if (name === '') return undefined;\n"
    "  const set = a instanceof Set, view = !set && $isKeyView(a);\n"
    "  const plain = a !== null && typeof a === 'object';\n"
    "  if (inplace && !set && plain) {\n"
    "    const method = a['__i' + name];\n"
    "    if (typeof method === 'function') return $callWith(method, a, [b]);\n"
    "  }\n"
    "  const object = b !== null && typeof b === 'object', other = object && "
    "$isKeyView(b);\n"
    "  if (!set && !view && (!plain || a.$type !== $frozenset)) {\n"
    "    // A view takes any iterable on its left, unless that knows the operator.\n"
    "    if (!other || (plain && typeof a['__' + name] === 'function')) return "
    "undefined;\n"
    "    return $changeSet(op, $set(a), b);\n"
    "  }\n"
    "  if (!other && !(b instanceof Set) && (!object || b.$type !== $frozenset)) {\n"
    "    if (object && typeof b['__r' + name] === 'function') return b['__r' + "
    "name](a);\n"
    "    if (!view) throw $unsupported(op + (inplace ? '=' : ''), a, b);\n"
    "    b = $set(b);\n"
    "  }\n"
    "  if (inplace && set && !other) return $changeSet(op, a, b);\n"
    "  const result = $changeSet(op, $set(a), b);\n"
    "  return set || view || other ? result : $frozenset(result);\n"
    "}\n";

/* The error of an operator that neither operand supports. */
static const char unsupported_source[] =
    "function $unsupported(op, a, b) {\n"
    "  const left = $typeName(a), right = $typeName(b);\n"
    "  if (op === '+' && (left === 'str' || left === 'list' || left === 'tuple'))\n"
    "    return $TypeError('can only concatenate ' + left + ' (not \"' + right + '\") "
    "to ' "
    "+ left);\n"
    "  if (op === '*' && (typeof a === 'string' || Array.isArray(a)))\n"
    "    return $TypeError(\"can't multiply sequence by non-int of type '\" + right + "
    "\"'\");\n"
    "  if (op === '*' && (typeof b === 'string' || Array.isArray(b)))\n"
    "    return $TypeError(\"can't multiply sequence by non-int of type '\" + left + "
    "\"'\");\n"
    "  return $TypeError('unsupported operand type(s) for ' + (op === '**' ? '** or "
    "pow()' : op) +\n"
    "    \": '\" + left + \"' and '\" + right + \"'\");\n"
    "}\n";

/* Methods of builtin sets and lists that take part in Python equality. */
static const char set_method_source[] =
    "function $setMethod(x, name, args) {\n"
    "  const one = name === 'add' || name === 'discard' || name === 'remove' ||\n"
    "    name === 'issubset' || name === 'issuperset' || name === 'isdisjoint' ||\n"
    "    name.startsWith('symmetric_difference');\n"
    "  if (args.length !== 1 && (one || (args.length && (name === 'pop' || name === "
    "'clear' ||\n"
    "      name === 'copy'))))\n"
    "    throw $TypeError('set.' + name + '() takes ' + (one ? 'exactly one argument' "
    ":\n"
    "      'no arguments') + ' (' + args.length + ' given)');\n"
    "  const value = args[0];\n"
    "  // A set can't be an element, but it finds the frozen set that equals it.\n"
    "  const found = () => x.delete(value instanceof Set ? $frozenset(value) : "
    "value);\n"
    "  if (name === 'add') x.add(value);\n"
    "  else if (name === 'discard') found();\n"
    "  else if (name === 'remove') {\n"
    "    if (!found()) throw $KeyError(value);\n"
    "  } else if (name === 'clear') x.clear();\n"
    "  else if (name === 'copy') return $set(x);\n"
    "  else if (name === 'pop') {\n"
    "    for (const item of x) {\n"
    "      x.delete(item);\n"
    "      return item;\n"
    "    }\n"
    "    throw $KeyError('pop from an empty set');\n"
    "  } else if (name === 'issubset') {\n"
    "    const other = value instanceof Set ? value : $set(value);\n"
    "    return x.size <= other.size && Array.from(x).every((item) => "
    "other.has(item));\n"
    "  } else if (name === 'issuperset')\n"
    "    return Array.from($iter(value)).every((item) => x.has(item));\n"
    "  else if (name === 'isdisjoint')\n"
    "    return Array.from($iter(value)).every((item) => !x.has(item));\n"
    "  else {\n"
    "    const inplace = name === 'update' || name.endsWith('_update');\n"
    "    const op = name.startsWith('inter') ? '&' : name.startsWith('diff') ? '-' :\n"
    "      name.startsWith('sym') ? '^' : '|';\n"
    "    const result = inplace ? x : $set(x);\n"
    "    for (const other of args) $changeSet(op, result, other instanceof Set ? other "
    ":\n"
    "      $set(other));\n"
    "    return inplace ? null : result;\n"
    "  }\n"
    "  return null;\n"
    "}\n";

static const char sequence_index_source[] =
    "function $sequenceIndex(x, value, start = 0, stop = x.length) {\n"
    "  const size = x.length;\n"
    "  let first = Number($asIndex(start)), last = Number($asIndex(stop));\n"
    "  if (first < 0) first = Math.max(0, first + size);\n"
    "  if (last < 0) last += size;\n"
    "  for (let i = first; i < last && i < x.length; i++)\n"
    "    if (x[i] === value || $compare('==', x[i], value)) return i;\n"
    "  return -1;\n"
    "}\n";

/* A class has a name. A function has none, or it is marked. */
static const char is_class_source[] =
    "const $isClass = (x) => typeof x === 'function' && !x.$pythonFunction &&\n"
    "  !x.$function && typeof x.__name__ === 'string';\n";

/* Missing attributes. Records and functions of packages may leave out optional fields,
 * so reading one of theirs still gives undefined. */
static const char no_attribute_source[] =
    "function $noAttribute(x, name) {\n"
    "  const own = $isClass(x) ? \"type "
    "object '\" + "
    "x.__name__ + \"'\" :\n"
    "    x != null && typeof x === 'object' && typeof x.__name__ === 'string' &&\n"
    "      (!x.$type || x.$type === $weak($moduleType)) ?\n"
    "      \"module '\" + x.__name__ + \"'\" : \"'\" + $typeName(x) + \"' "
    "object\";\n"
    "  return $errors.types.AttributeError(own + \" has no attribute '\" + name + "
    "\"'\");\n"
    "}\n";

static const char missing_attribute_source[] =
    "function $missingAttribute(x, name) {\n"
    "  const special = $when('special', $specialAttribute)?.(x, name) ?? "
    "$when('metaclass', $metaMember)?.(x, name);\n"
    "  if (special !== undefined) return special;\n"
    "  if (x != null && (typeof x !== 'function' || x.$instance) && typeof "
    "x.__getattr__ === 'function') return x.__getattr__(name);\n"
    "  if (x != null && (typeof x === 'function' ? !x.$pythonFunction && "
    "!x.$function && !x.__name__ && x !== $weak($len) && x !== $weak($print) :\n"
    "      typeof x === 'object' && !x.$type && !$builtinKind(x) &&\n"
    "        typeof x.__name__ !== 'string')) return undefined;\n"
    "  throw $noAttribute(x, name);\n"
    "}\n";

static const char missing_method_source[] =
    "function $missingMethod(x, name) {\n"
    "  const method = x == null ? undefined : $missingAttribute(x, name);\n"
    "  if (method === undefined) throw $noAttribute(x, name);\n"
    "  return method;\n"
    "}\n";

static const char builtin_kind_source[] =
    "function $builtinKind(x) {\n"
    "  if (x?.$type) return x.$buffer ? (x.$view ? 'memoryview' : 'bytearray') :\n"
    "    $isFloat(x) ? 'float' : undefined;\n"
    "  if (Array.isArray(x)) return x.$tuple ? 'tuple' : 'list';\n"
    "  if (x instanceof Map) return 'dict';\n"
    "  if (x instanceof Set) return 'set';\n"
    "  if (x instanceof Uint8Array) return 'bytes';\n"
    "  if (typeof x === 'string') return 'str';\n"
    "  if (typeof x === 'boolean') return 'int';\n"
    "  return $numericValue(x) ? ($isFloat(x) ? 'float' : 'int') : undefined;\n"
    "}\n";

static const char builtin_method_source[] =
    "function $builtinMethod(x, name) {\n"
    "  const kind = $builtinKind(x);\n"
    "  return kind !== undefined && ({\n"
    "    list: '" PY_LIST_METHODS "',\n"
    "    tuple: '" PY_TUPLE_METHODS "',\n"
    "    dict: '" PY_DICT_METHODS "',\n"
    "    set: '" PY_SET_METHODS "',\n"
    "    str: '" PY_STR_METHODS "',\n"
    "    bytes: '" PY_BYTES_METHODS "',\n"
    "    bytearray: '" PY_BYTEARRAY_METHODS "',\n"
    "    memoryview: '" PY_MEMORYVIEW_METHODS "',\n"
    "    int: '" PY_INT_METHODS "',\n"
    "    float: '" PY_FLOAT_METHODS "'\n"
    "  })[kind].includes(' ' + name + ' ') ? kind : undefined;\n"
    "}\n";

#endif
