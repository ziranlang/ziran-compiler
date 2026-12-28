/* The members of Python's typing module, one by one, so that a program links only those
 * it names. */
{"$typingMarker", "function $typingMarker(name) {\n"
                  "  const token = { __name__: name, __qualname__: name, __module__: "
                  "'typing', $typing: name, __repr__: () => 'typing.' + name };\n"
                  "  token.__eq__ = (other) => other?.$typing === name && "
                  "other.__args__ === undefined;\n"
                  "  return token;\n"
                  "}\n"},
    {"$typingLabel",
     "function $typingLabel(type) {\n"
     "  return type === $pythonType(null) ? 'NoneType' : $typeLabel(type);\n"
     "}\n"},
    {"$typingItems",
     "// A text stands for a type that is defined later.\n"
     "function $typingItems(index) {\n"
     "  return (index?.$tuple ? Array.from(index) : [index]).map((t) =>\n"
     "    t === null ? $pythonType(null) : typeof t === 'string' ? "
     "$typing_ForwardRef(t) : t);\n"
     "}\n"},
    {"$typingCallable",
     "// A type of typing that can be called, as in Counter[str]('abc').\n"
     "function $typingCallable(type, make) {\n"
     "  const callable = (...args) => make(...args);\n"
     "  for (const key of Object.keys(type))\n"
     "    Object.defineProperty(callable, key, { value: type[key], writable: true, "
     "configurable: true, enumerable: true });\n"
     "  callable.$instance = callable.$valued = true;\n"
     "  return callable;\n"
     "}\n"},
    {"$typingAlias",
     "function $typingAlias(form, origin, args) {\n"
     "  const name = form.$typing;\n"
     "  const value = { $typing: name, __origin__: origin, __args__: $tuple(args), "
     "__module__: 'typing', __name__: name };\n"
     "  value.__repr__ = () => 'typing.' + name + '[' + (args.length ? "
     "args.map($typingLabel).join(', ') : '()') + ']';\n"
     "  value.__eq__ = (other) => other?.$typing === name && $compare('==', "
     "value.__args__, other.__args__);\n"
     "  return $specialize(form.$make === undefined ? value : $typingCallable(value, "
     "form.$make), args, (items) => form.__getitem__($tuple(items)));\n"
     "}\n"},
    {"$typingGeneric",
     "function $typingGeneric(name, origin, size, defaults = []) {\n"
     "  let form = $typingMarker(name);\n"
     "  if (origin)\n"
     "    form = $typingCallable(form, form.$make = (...values) => {\n"
     "      if (origin.$abcCheck === undefined && !['Counter', 'Deque', 'DefaultDict', "
     "'OrderedDict', 'ChainMap'].includes(name))\n"
     "        throw $TypeError('Type ' + name + ' cannot be instantiated; use ' + "
     "origin.__name__ + '() instead');\n"
     "      return origin(...values);\n"
     "    });\n"
     "  if (origin) form.__origin__ = origin;\n"
     "  form.__getitem__ = (index) => {\n"
     "    const args = $typingItems(index);\n"
     "    const minimum = size - defaults.length;\n"
     "    if (args.length >= minimum && args.length < size)\n"
     "      args.push(...defaults.slice(args.length - minimum));\n"
     "    if (size && args.length !== size) {\n"
     "      if (!origin && !defaults.length) throw $TypeError('typing.' + name + ' "
     "accepts only single type.');\n"
     "      const expected = defaults.length ? 'at least ' + minimum : size;\n"
     "      throw $TypeError('Too ' + (args.length > size ? 'many' : 'few') + ' "
     "arguments for typing.' +\n"
     "        name + '; actual ' + args.length + ', expected ' + expected);\n"
     "    }\n"
     "    return $typingAlias(form, origin || form, args);\n"
     "  };\n"
     "  return form;\n"
     "}\n"},
    {"$typing_ForwardRef",
     "function $typing_ForwardRef(...args) {\n"
     "  const [name, , isClass] = $bind(args, ['arg', 'is_argument', 'is_class'], 0, "
     "2, [undefined, true, false], false, false);\n"
     "  if (typeof name !== 'string') throw $TypeError('Forward reference must be a "
     "string -- got ' + $repr(name));\n"
     "  return {\n"
     "    $type: $typing_ForwardRef, $typing: 'ForwardRef', __forward_arg__: name, "
     "__forward_is_class__: isClass, __forward_evaluated__: false,\n"
     "    __repr__: () => 'ForwardRef(' + $repr(name) + ')',\n"
     "    __eq__: (other) => other?.__forward_arg__ === name\n"
     "  };\n"
     "}\n"
     "$typing_ForwardRef.__name__ = 'ForwardRef';\n"
     "$typing_ForwardRef.__module__ = 'typing';\n"},
    {"$typing_Any", "const $typing_Any = $typingMarker('Any');\n"},
    {"$typing_Never", "const $typing_Never = $typingMarker('Never');\n"},
    {"$typing_NoReturn", "const $typing_NoReturn = $typingMarker('NoReturn');\n"},
    {"$typing_Self", "const $typing_Self = $typingMarker('Self');\n"},
    {"$typing_LiteralString",
     "const $typing_LiteralString = $typingMarker('LiteralString');\n"},
    {"$typing_TypeAlias", "const $typing_TypeAlias = $typingMarker('TypeAlias');\n"},
    {"$typing_ClassVar",
     "const $typing_ClassVar = $typingGeneric('ClassVar', null, 1);\n"},
    {"$typing_Final", "const $typing_Final = $typingGeneric('Final', null, 1);\n"},
    {"$typing_Required",
     "const $typing_Required = $typingGeneric('Required', null, 1);\n"},
    {"$typing_NotRequired",
     "const $typing_NotRequired = $typingGeneric('NotRequired', null, 1);\n"},
    {"$typing_ReadOnly",
     "const $typing_ReadOnly = $typingGeneric('ReadOnly', null, 1);\n"},
    {"$typing_TypeGuard",
     "const $typing_TypeGuard = $typingGeneric('TypeGuard', null, 1);\n"},
    {"$typing_TypeIs", "const $typing_TypeIs = $typingGeneric('TypeIs', null, 1);\n"},
    {"$typing_Unpack", "const $typing_Unpack = $typingGeneric('Unpack', null, 1);\n"},
    {"$typing_Pattern",
     "const $typing_Pattern = $typingGeneric('Pattern', null, 1);\n"},
    {"$typing_Match", "const $typing_Match = $typingGeneric('Match', null, 1);\n"},
    {"$typing_Concatenate",
     "const $typing_Concatenate = $typingGeneric('Concatenate', null, 0);\n"},
    {"$typing_List", "const $typing_List = $typingGeneric('List', $list, 1);\n"},
    {"$typing_Dict", "const $typing_Dict = $typingGeneric('Dict', $dict, 2);\n"},
    {"$typing_Tuple", "const $typing_Tuple = $typingGeneric('Tuple', $tuple, 0);\n"},
    {"$typing_Set", "const $typing_Set = $typingGeneric('Set', $set, 1);\n"},
    {"$typing_FrozenSet",
     "const $typing_FrozenSet = $typingGeneric('FrozenSet', $frozenset, 1);\n"},
    {"$typing_Type", "const $typing_Type = $typingGeneric('Type', $pythonType, 1);\n"},
    {"$typing_Counter",
     "const $typing_Counter = $typingGeneric('Counter', $collections_Counter, 1);\n"},
    {"$typing_Deque",
     "const $typing_Deque = $typingGeneric('Deque', $collections_deque, 1);\n"},
    {"$typing_DefaultDict", "const $typing_DefaultDict = $typingGeneric('DefaultDict', "
                            "$collections_defaultdict, 2);\n"},
    {"$typing_OrderedDict", "const $typing_OrderedDict = $typingGeneric('OrderedDict', "
                            "$collections_OrderedDict, 2);\n"},
    {"$typing_ChainMap", "const $typing_ChainMap = $typingGeneric('ChainMap', "
                         "$collections_ChainMap, 2);\n"},
    {"$typing_Awaitable", "const $typing_Awaitable = $typingGeneric('Awaitable', "
                          "$lib__collections_abc.Awaitable, 1);\n"},
    {"$typing_Coroutine", "const $typing_Coroutine = $typingGeneric('Coroutine', "
                          "$lib__collections_abc.Coroutine, 3);\n"},
    {"$typing_AsyncIterable",
     "const $typing_AsyncIterable = $typingGeneric('AsyncIterable', "
     "$lib__collections_abc.AsyncIterable, 1);\n"},
    {"$typing_AsyncIterator",
     "const $typing_AsyncIterator = $typingGeneric('AsyncIterator', "
     "$lib__collections_abc.AsyncIterator, 1);\n"},
    {"$typing_Iterable", "const $typing_Iterable = $typingGeneric('Iterable', "
                         "$lib__collections_abc.Iterable, 1);\n"},
    {"$typing_Iterator", "const $typing_Iterator = $typingGeneric('Iterator', "
                         "$lib__collections_abc.Iterator, 1);\n"},
    {"$typing_Reversible", "const $typing_Reversible = $typingGeneric('Reversible', "
                           "$lib__collections_abc.Reversible, 1);\n"},
    {"$typing_Container", "const $typing_Container = $typingGeneric('Container', "
                          "$lib__collections_abc.Container, 1);\n"},
    {"$typing_Collection", "const $typing_Collection = $typingGeneric('Collection', "
                           "$lib__collections_abc.Collection, 1);\n"},
    {"$typing_AbstractSet", "const $typing_AbstractSet = $typingGeneric('AbstractSet', "
                            "$lib__collections_abc.Set, 1);\n"},
    {"$typing_MutableSet", "const $typing_MutableSet = $typingGeneric('MutableSet', "
                           "$lib__collections_abc.MutableSet, 1);\n"},
    {"$typing_Mapping", "const $typing_Mapping = $typingGeneric('Mapping', "
                        "$lib__collections_abc.Mapping, 2);\n"},
    {"$typing_MutableMapping",
     "const $typing_MutableMapping = $typingGeneric('MutableMapping', "
     "$lib__collections_abc.MutableMapping, 2);\n"},
    {"$typing_Sequence", "const $typing_Sequence = $typingGeneric('Sequence', "
                         "$lib__collections_abc.Sequence, 1);\n"},
    {"$typing_MutableSequence",
     "const $typing_MutableSequence = $typingGeneric('MutableSequence', "
     "$lib__collections_abc.MutableSequence, 1);\n"},
    {"$typing_ByteString", "const $typing_ByteString = $typingGeneric('ByteString', "
                           "$lib__collections_abc.ByteString, 0);\n"
                           "$typing_ByteString.$instanceCheck = (v) => {\n"
                           "  $lib__warnings.$deprecated(\"'typing.ByteString' is "
                           "deprecated and slated for removal in Python 3.14\");\n"
                           "  return $issubclass($pythonType(v), $typing_ByteString);\n"
                           "};\n"},
    {"$typing_MappingView", "const $typing_MappingView = $typingGeneric('MappingView', "
                            "$lib__collections_abc.MappingView, 1);\n"},
    {"$typing_KeysView", "const $typing_KeysView = $typingGeneric('KeysView', "
                         "$lib__collections_abc.KeysView, 1);\n"},
    {"$typing_ItemsView", "const $typing_ItemsView = $typingGeneric('ItemsView', "
                          "$lib__collections_abc.ItemsView, 2);\n"},
    {"$typing_ValuesView", "const $typing_ValuesView = $typingGeneric('ValuesView', "
                           "$lib__collections_abc.ValuesView, 1);\n"},
    {"$typing_Generator",
     "const $typing_Generator = $typingGeneric('Generator', "
     "$lib__collections_abc.Generator, 3, [$pythonType(null), $pythonType(null)]);\n"},
    {"$typing_AsyncGenerator",
     "const $typing_AsyncGenerator = $typingGeneric('AsyncGenerator', "
     "$lib__collections_abc.AsyncGenerator, 2, [$pythonType(null)]);\n"},
    {"$typing_Hashable", "const $typing_Hashable = $typingGeneric('Hashable', "
                         "$lib__collections_abc.Hashable, 0);\n"},
    {"$typing_Sized", "const $typing_Sized = $typingGeneric('Sized', "
                      "$lib__collections_abc.Sized, 0);\n"},
    {"$typing_TypeVar", "const $typing_TypeVar = $lib__typing.TypeVar;\n"},
    {"$typing_NoDefault", "const $typing_NoDefault = $lib__typing.NoDefault;\n"},
    {"$typing_ParamSpec", "const $typing_ParamSpec = $lib__typing.ParamSpec;\n"},
    {"$typing_TypeVarTuple",
     "const $typing_TypeVarTuple = $lib__typing.TypeVarTuple;\n"},
    {"$typing_ParamSpecArgs",
     "const $typing_ParamSpecArgs = $lib__typing.ParamSpecArgs;\n"},
    {"$typing_ParamSpecKwargs",
     "const $typing_ParamSpecKwargs = $lib__typing.ParamSpecKwargs;\n"},
    {"$typing_TypeAliasType",
     "const $typing_TypeAliasType = $lib__typing.TypeAliasType;\n"},
    {"$typing_Generic", "const $typing_Generic = $lib__typing.Generic;\n"},
    {"$typedEqual",
     "function $typedEqual(x, y) {\n"
     "  return $pythonType(x) === $pythonType(y) && $compare('==', x, y);\n"
     "}\n"},
    {"$typing_Union",
     "const $typing_Union = $typingMarker('Union');\n"
     "$typing_Union.__getitem__ = (index) => {\n"
     "  const args = [];\n"
     "  for (const t of $typingItems(index)) {\n"
     "    for (const item of t?.$union ? t.__args__ : [t === null ? $pythonType(null) "
     ": t]) {\n"
     "      if (!args.some((x) => $compare('==', x, item))) args.push(item);\n"
     "    }\n"
     "  }\n"
     "  if (!args.length) throw $TypeError('Cannot take a Union of no types.');\n"
     "  if (args.length === 1) return args[0];\n"
     "  const value = $typingAlias($typing_Union, $typing_Union, args);\n"
     "  value.$union = true;\n"
     "  value.__eq__ = (other) =>\n"
     "    !!other?.$union &&\n"
     "    args.length === other.__args__.length &&\n"
     "    args.every((t) => other.__args__.some((v) => $compare('==', v, t)));\n"
     "  if (args.length === 2 && args.includes($pythonType(null))) {\n"
     "    value.__repr__ = () =>\n"
     "      'typing.Optional[' + $typingLabel(args[0] === $pythonType(null) ? args[1] "
     ": args[0]) + ']';\n"
     "  }\n"
     "  return value;\n"
     "};\n"},
    {"$typing_Optional",
     "const $typing_Optional = $typingMarker('Optional');\n"
     "$typing_Optional.__getitem__ = (t) => {\n"
     "  if (t?.$tuple) throw $TypeError('typing.Optional requires a single type.');\n"
     "  return $typing_Union.__getitem__($tuple([t, $pythonType(null)]));\n"
     "};\n"},
    {"$typing_Literal",
     "const $typing_Literal = $typingMarker('Literal');\n"
     "$typing_Literal.__getitem__ = (index) => {\n"
     "  const args = [];\n"
     "  for (const t of (index?.$tuple ? index : [index])) {\n"
     "    for (const item of t?.__origin__ === $typing_Literal ? t.__args__ : [t]) {\n"
     "      if (!args.some((x) => $typedEqual(x, item))) args.push(item);\n"
     "    }\n"
     "  }\n"
     "  const value = $typingAlias($typing_Literal, $typing_Literal, args);\n"
     "  value.__eq__ = (other) =>\n"
     "    other?.__origin__ === $typing_Literal &&\n"
     "    other.__args__.length === args.length &&\n"
     "    args.every((t) => other.__args__.some((v) => $typedEqual(v, t)));\n"
     "  return value;\n"
     "};\n"},
    {"$typing_Annotated",
     "const $typing_Annotated = $typingMarker('Annotated');\n"
     "$typing_Annotated.__getitem__ = (index) => {\n"
     "  const args = index?.$tuple ? Array.from(index) : [index];\n"
     "  if (typeof args[0] === 'string') args[0] = $typing_ForwardRef(args[0]);\n"
     "  if (args.length < 2)\n"
     "    throw $TypeError(\n"
     "      'Annotated[...] should be used with at least two arguments (a type and an "
     "annotation).'\n"
     "    );\n"
     "  const inner = args[0];\n"
     "  const type = inner?.__metadata__ ? inner.__origin__ : inner;\n"
     "  const extra = (inner?.__metadata__ || []).concat(args.slice(1));\n"
     "  const value = $typingAlias($typing_Annotated, type, [type]);\n"
     "  $specialize(value, [type], (items) =>\n"
     "    $typing_Annotated.__getitem__($tuple([...items, ...extra]))\n"
     "  );\n"
     "  value.__metadata__ = $tuple(extra);\n"
     "  value.__repr__ = () =>\n"
     "    'typing.Annotated[' +\n"
     "    $typingLabel(type) +\n"
     "    ', ' +\n"
     "    extra.map((v) => $repr(v)).join(', ') +\n"
     "    ']';\n"
     "  value.__eq__ = (other) =>\n"
     "    other?.__metadata__ != null &&\n"
     "    $compare('==', type, other.__origin__) &&\n"
     "    $compare('==', value.__metadata__, other.__metadata__);\n"
     "  return value;\n"
     "};\n"},
    {"$typing_get_origin", "function $typing_get_origin(t) {\n"
                           "  if (t?.__metadata__) return $weak($typing_Annotated);\n"
                           "  if (t?.$type === $unionType) return $unionType;\n"
                           "  return t?.__origin__ ?? null;\n"
                           "}\n"},
    {"$typing_get_args",
     "function $typing_get_args(t) {\n"
     "  if (t?.__metadata__) return $tuple([t.__origin__, ...t.__metadata__]);\n"
     "  const args = t?.__args__;\n"
     "  if (args === undefined) return $tuple([]);\n"
     "  return t.$typing !== 'Callable' || t.$open ? args : $tuple([args.slice(0, -1), "
     "args[args.length - 1]]);\n"
     "}\n"},
    {"$typingRebuild",
     "// The same type with other arguments.\n"
     "function $typingRebuild(t, args) {\n"
     "  if (args.every((x, i) => x === t.__args__[i])) return t;\n"
     "  if (t.$type === $genericAlias) return $genericAlias(t.__origin__, "
     "$tuple(args));\n"
     "  if (t.$type === $unionType) return args.reduce($typeOr);\n"
     "  if (t.$union) return $typing_Union.__getitem__($tuple(args));\n"
     "  if (t.$typing === 'Callable') return "
     "$weak($typing_Callable).__getitem__($tuple([t.$open ? args[0] : args.slice(0, "
     "-1), args[args.length - 1]]));\n"
     "  if (t.$genericBase) return t.__origin__.__class_getitem__($tuple(args));\n"
     "  const value = $typingAlias(t, t.__origin__, args);\n"
     "  if (t.__metadata__) value.__metadata__ = t.__metadata__;\n"
     "  return value;\n"
     "}\n"},
    {"$typingStrip", "function $typingStrip(t) {\n"
                     "  if (\n"
                     "    t?.__metadata__ ||\n"
                     "    (['Required', 'NotRequired', "
                     "'ReadOnly'].includes(t?.$typing) && t.__args__)\n"
                     "  )\n"
                     "    return $typingStrip(t.__args__[0]);\n"
                     "  if (!t?.__args__ || t.$typing === 'Literal') return t;\n"
                     "  return $typingRebuild(t, t.__args__.map($typingStrip));\n"
                     "}\n"},
    {"$typing_get_type_hints",
     "function $typing_get_type_hints(...args) {\n"
     "  const [obj, globals, locals, extras] = $bind(\n"
     "    args,\n"
     "    ['obj', 'globalns', 'localns', 'include_extras'],\n"
     "    0,\n"
     "    4,\n"
     "    [undefined, null, null, false],\n"
     "    false,\n"
     "    false\n"
     "  );\n"
     "  const hints = new Map();\n"
     "  const builtin = {\n"
     "    int: $int, str: $str, bool: $bool, bytes: $bytes, float: $float, list: "
     "$list, dict: $dict, set: $set, tuple: $tuple,\n"
     "    object: $baseObject, None: $pythonType(null)\n"
     "  };\n"
     "  // A written string may also be a small expression: Name, Name[...] as "
     "CPython\n"
     "  // evaluates it against the module globals. eval itself is not linked, so the\n"
     "  // common annotation shapes are read here.\n"
     "  // Without explicit globals, the annotations resolve against the program's "
     "own.\n"
     "  const scope = globals ?? (typeof $module0 === \"object\" ? "
     "$globalsOf($module0) : null);\n"
     "  function lookup(name, base) {\n"
     "    const param = base.__type_params__?.find((x) => x.__name__ === name);\n"
     "    if (locals?.has(name)) return locals.get(name);\n"
     "    if (param) return param;\n"
     "    if (scope?.has(name)) return scope.get(name);\n"
     "    if (name === base.__name__) return base;\n"
     "    if (Object.hasOwn(builtin, name)) return builtin[name];\n"
     "    throw $errors.types.NameError('name ' + $repr(name) + ' is not defined');\n"
     "  }\n"
     "  function resolve(t, base) {\n"
     "    const raw = typeof t === 'string' ? t : t?.__forward_arg__;\n"
     "    if (raw === undefined) return t?.__args__ && t.$typing !== 'Literal' ? "
     "$typingRebuild(t, t.__args__.map((x) => resolve(x, base))) : t;\n"
     "    const text = raw.trim();\n"
     "    const call = text.match(/^([A-Za-z_][A-Za-z0-9_.]*)\\s*\\((.*)\\)$/);\n"
     "    const item = text.match(/^([A-Za-z_][A-Za-z0-9_.]*)\\s*\\[(.*)\\]$/);\n"
     "    if (call || item) {\n"
     "      const head = resolve(call ? call[1] : item[1], base);\n"
     "      const inner = call ? call[2] : item[2], parts = [];\n"
     "      let depth = 0, at = 0;\n"
     "      for (let i = 0; i <= inner.length; i++) {\n"
     "        const c = inner[i];\n"
     "        if (c === '(' || c === '[') depth++;\n"
     "        else if (c === ')' || c === ']') depth--;\n"
     "        if ((c === ',' && depth === 0) || i === inner.length) {\n"
     "          const part = inner.slice(at, i).trim();\n"
     "          if (part) parts.push(resolve(part, base));\n"
     "          at = i + 1;\n"
     "        }\n"
     "      }\n"
     "      if (call) return head(...parts);\n"
     "      return head.__getitem__(parts.length === 1 ? parts[0] : $tuple(parts));\n"
     "    }\n"
     "    const names = text.split('.');\n"
     "    let value = lookup(names[0], base);\n"
     "    for (let i = 1; i < names.length; i++) value = $py_getattr(value, "
     "names[i]);\n"
     "    return value;\n"
     "  }\n"
     "  if (obj.__no_type_check__) return hints;\n"
     "  const bases = [];\n"
     "  if (obj.$members) bases.push(...$mroOf(obj).filter((base) => "
     "Object.hasOwn(base.$members, '__annotations__')));\n"
     "  else bases.push(obj);\n"
     "  for (const base of bases.reverse()) {\n"
     "    if (!base.__annotations__) continue;\n"
     "    for (const entry of base.__annotations__.entries()) {\n"
     "      const t = resolve(entry[1], base);\n"
     "      hints.set(entry[0], t === null ? $pythonType(null) : extras ? t : "
     "$typingStrip(t));\n"
     "    }\n"
     "  }\n"
     "  return hints;\n"
     "}\n"},
    {"$typing_NewType", "function $typing_NewType(name, tp) {\n"
                        "  function identify(x) {\n"
                        "    return x;\n"
                        "  }\n"
                        "  identify.__supertype__ = tp;\n"
                        "  identify.__name__ = name.split('.').pop();\n"
                        "  identify.__qualname__ = name;\n"
                        "  identify.__module__ = $moduleName;\n"
                        "  return identify;\n"
                        "}\n"},
    {"$typing_Callable",
     "const $typing_Callable = $typingMarker('Callable');\n"
     "$typing_Callable.__origin__ = $lib__collections_abc.Callable;\n"
     "$typing_Callable.__getitem__ = (index) => {\n"
     "  if (!index?.$tuple || index.length !== 2) throw $TypeError('Callable must be "
     "used as Callable[[arg, ...], result].');\n"
     "  const given = index[0], open = !Array.isArray(given);\n"
     "  const made = (items) => {\n"
     "    const value = $typingAlias($typing_Callable, $typing_Callable.__origin__, "
     "items), count = items.length - 1;\n"
     "    const labels = items.map($typingLabel);\n"
     "    value.$open = open;\n"
     "    value.__repr__ = () => 'typing.Callable[' + (open ? labels[0] : '[' + "
     "labels.slice(0, count).join(', ') + ']') + ', ' + labels[count] + ']';\n"
     "    return $specialize(value, items, made);\n"
     "  };\n"
     "  return made([...$typingItems(open ? given : $tuple(given)), "
     "...$typingItems(index[1])]);\n"
     "};\n"},
    {"$typing_AnyStr",
     "const $typing_AnyStr = $lib__typing.TypeVar('AnyStr', $bytes, $str);\n"
     "$typing_AnyStr.__module__ = 'typing';\n"},
    {"$typingStream",
     "// CPython's typing streams use Generic, not ABCMeta. Their abstract\n"
     "// methods bind arguments and return None. Concrete subclasses override them.\n"
     "function $typingStream(name, base, properties, methods) {\n"
     "  const members = { __slots__: $tuple([]) };\n"
     "  function method(key, result, parameters = []) {\n"
     "    const names = ['self', ...parameters.map((p) => p[0])];\n"
     "    const defaults = [undefined, ...parameters.map((p) => p[2])];\n"
     "    const fn = (...args) => {\n"
     "      $bind(args, names, 0, names.length, defaults, false, false);\n"
     "      return null;\n"
     "    };\n"
     "    fn.__module__ = 'typing';\n"
     "    fn.__name__ = key;\n"
     "    fn.__qualname__ = name + '.' + key;\n"
     "    fn.__isabstractmethod__ = true;\n"
     "    fn.__annotations__ = new Map();\n"
     "    for (const [param, hint] of parameters)\n"
     "      if (hint !== undefined) fn.__annotations__.set(param, hint);\n"
     "    fn.__annotations__.set('return', result);\n"
     "    const optional = defaults.filter((v) => v !== undefined);\n"
     "    fn.__defaults__ = optional.length ? $tuple(optional) : null;\n"
     "    return fn;\n"
     "  }\n"
     "  for (const key of Object.keys(properties))\n"
     "    members[key] = $property(method(key, properties[key]));\n"
     "  for (const key of Object.keys(methods))\n"
     "    members[key] = method(key, ...methods[key]);\n"
     "  const cls = $libraryClass(name, 'typing', [base], members);\n"
     "  return $lib__typing.$generic(cls, [base], $tuple([]));\n"
     "}\n"},
    {"$typing_IO",
     "const $typing_IO = $typingStream('IO', "
     "$typing_Generic.__class_getitem__($typing_AnyStr),\n"
     "  { mode: $str, name: $str, closed: $bool }, {\n"
     "    close: [null], fileno: [$int], flush: [null], isatty: [$bool],\n"
     "    read: [$typing_AnyStr, [['n', $int, -1]]], readable: [$bool],\n"
     "    readline: [$typing_AnyStr, [['limit', $int, -1]]],\n"
     "    readlines: [$typing_List.__getitem__($typing_AnyStr), [['hint', $int, "
     "-1]]],\n"
     "    seek: [$int, [['offset', $int], ['whence', $int, 0]]],\n"
     "    seekable: [$bool], tell: [$int], truncate: [$int, [['size', $int, null]]],\n"
     "    writable: [$bool], write: [$int, [['s', $typing_AnyStr]]],\n"
     "    writelines: [null, [['lines', $typing_List.__getitem__($typing_AnyStr)]]],\n"
     "    __enter__: ['IO[AnyStr]'], __exit__: [null, [['type'], ['value'], "
     "['traceback']]]\n"
     "  });\n"},
    {"$typing_BinaryIO", "const $typing_BinaryIO = $typingStream('BinaryIO', "
                         "$typing_IO.__class_getitem__($bytes), {}, {\n"
                         "  write: [$int, [['s', "
                         "$typing_Union.__getitem__($tuple([$bytes, $bytearray]))]]],\n"
                         "  __enter__: ['BinaryIO']\n"
                         "});\n"},
    {"$typing_TextIO", "const $typing_TextIO = $typingStream('TextIO', "
                       "$typing_IO.__class_getitem__($str), {\n"
                       "  buffer: $typing_BinaryIO, encoding: $str, errors: "
                       "$typing_Optional.__getitem__($str),\n"
                       "  line_buffering: $bool, newlines: $typing_Any\n"
                       "}, { __enter__: ['TextIO'] });\n"},
    {"$typing_Text", "const $typing_Text = $str;\n"},
    {"$typing_ContextManager",
     "const $typing_ContextManager = $typingGeneric('ContextManager', null, 2, "
     "[$typeOr($bool, null)]);\n"},
    {"$typing_AsyncContextManager",
     "const $typing_AsyncContextManager = $typingGeneric('AsyncContextManager', null, "
     "2, [$typeOr($bool, null)]);\n"},
    {"$typing_Protocol",
     "// Classes that a value fits by its members. A class with Protocol among its own "
     "bases\n"
     "// is such a class; one that only extends it is an ordinary class.\n"
     "const $typing_Protocol = (() => {\n"
     "  const special = ' __abstractmethods__ __annotations__ __dict__ __doc__ "
     "__init__ __module__ __new__ __slots__ __subclasshook__ ' +\n"
     "    '__weakref__ __class_getitem__ __match_args__ __orig_bases__ __parameters__ "
     "__type_params__ __qualname__ __hash__ ' +\n"
     "    '_is_protocol _is_runtime_protocol __protocol_attrs__ __init_subclass__ ';\n"
     "  const members = (cls) => {\n"
     "    const names = [];\n"
     "    for (const base of $mroOf(cls))\n"
     "      if (Object.hasOwn(base, '_is_protocol') && base._is_protocol && base !== "
     "Protocol)\n"
     "        for (const key of [...Object.keys(base.$members), "
     "...(base.$members.__annotations__?.keys() ?? [])])\n"
     "          if (!special.includes(' ' + key + ' ') && !names.includes(key)) "
     "names.push(key);\n"
     "    return names;\n"
     "  };\n"
     "  const runtime = (cls) => {\n"
     "    if (!Object.hasOwn(cls, '_is_runtime_protocol') || "
     "!cls._is_runtime_protocol)\n"
     "      throw $TypeError('Instance and class checks can only be used with "
     "@runtime_checkable protocols');\n"
     "  };\n"
     "  // The methods of numbers and bytes aren't members that a program can read.\n"
     "  const known = (cls, type) => cls.$types?.some((own) => $issubclass(type, own)) "
     "=== true;\n"
     "  const method = (cls, key) => $mroOf(cls).some((base) => typeof "
     "base.$members?.[key] === 'function' || base.$members?.[key]?.$descriptor);\n"
     "  function kind(name, bases, space) {\n"
     "    return $lib_abc.ABCMeta(name, bases, space);\n"
     "  }\n"
     "  kind.__name__ = '_ProtocolMeta';\n"
     "  kind.__module__ = 'typing';\n"
     "  kind.__base__ = $lib_abc.ABCMeta;\n"
     "  kind.$initialize = (cls) => {\n"
     "    $lib_abc.ABCMeta.$initialize(cls);\n"
     "    const own = Protocol === undefined || cls.__bases__.includes(Protocol);\n"
     "    cls._is_protocol = own;\n"
     "    cls.$instanceCheck = undefined;\n"
     "    if (!own || Protocol === undefined) return cls;\n"
     "    const extended = cls.$abcCheck;\n"
     "    cls.$protocolMembers = () => members(cls);\n"
     "    cls.$construct = () => { throw $TypeError('Protocols cannot be "
     "instantiated'); };\n"
     "    cls.$abcCheck = cls.__subclasscheck__ = (candidate) => {\n"
     "      runtime(cls);\n"
     "      const names = members(cls), values = names.filter((key) => !method(cls, "
     "key));\n"
     "      if (values.length)\n"
     "        throw $TypeError(\"Protocols with non-method members don't support "
     "issubclass(). Non-method members: \" +\n"
     "          $sorted(values).map((key) => $repr(key)).join(', ') + '.');\n"
     "      return known(cls, candidate) || extended(candidate) || names.every((key) "
     "=> $py_hasattr(candidate, key) && candidate[key] !== null);\n"
     "    };\n"
     "    cls.$instanceCheck = (value) => {\n"
     "      runtime(cls);\n"
     "      return known(cls, $pythonType(value)) || extended($pythonType(value)) || "
     "members(cls).every((key) => $py_hasattr(value, key) &&\n"
     "        (!method(cls, key) || value === null || value[key] !== null));\n"
     "    };\n"
     "    return cls;\n"
     "  };\n"
     "  let Protocol;\n"
     "  const made = $libraryClass('Protocol', 'typing', [$typing_Generic], {}, { "
     "metaclass: kind });\n"
     "  Protocol = made;\n"
     "  Protocol.$construct = () => { throw $TypeError('Type Protocol cannot be "
     "instantiated; it can be used only as a base class'); };\n"
     "  Protocol.__class_getitem__ = (index) => {\n"
     "    const value = $typing_Generic.__class_getitem__(index), params = "
     "value.__args__;\n"
     "    value.$genericBase = value.__origin__ = Protocol;\n"
     "    value.$protocol = true;\n"
     "    value.__repr__ = () => 'typing.Protocol[' + params.map($typingLabel).join(', "
     "') + ']';\n"
     "    return value;\n"
     "  };\n"
     "  return Protocol;\n"
     "})();\n"},
    {"$typing_runtime_checkable",
     "function $typing_runtime_checkable(cls) {\n"
     "  if (!cls?._is_protocol) throw $TypeError('@runtime_checkable can be only "
     "applied to protocol classes, got ' + $repr(cls));\n"
     "  cls._is_runtime_protocol = true;\n"
     "  return cls;\n"
     "}\n"},
    {"$typing_is_protocol", "function $typing_is_protocol(cls) {\n"
                            "  return typeof cls === 'function' && cls._is_protocol "
                            "=== true && cls !== $typing_Protocol;\n"
                            "}\n"},
    {"$typing_get_protocol_members", "function $typing_get_protocol_members(cls) {\n"
                                     "  if (!$typing_is_protocol(cls)) throw "
                                     "$TypeError($repr(cls) + ' is not a Protocol');\n"
                                     "  return $frozenset(cls.$protocolMembers());\n"
                                     "}\n"},
    {"$typingSupports",
     "function $typingSupports(name, method, ...types) {\n"
     "  const members = { [method]: $lib_abc.abstractmethod((self) => null) };\n"
     "  const cls = $typing_runtime_checkable($libraryClass(name, 'typing', "
     "[$typing_Protocol], members));\n"
     "  cls.$types = types;\n"
     "  return cls;\n"
     "}\n"},
    {"$typing_SupportsInt",
     "const $typing_SupportsInt = $typingSupports('SupportsInt', '__int__', $int, "
     "$float);\n"},
    {"$typing_SupportsFloat",
     "const $typing_SupportsFloat = $typingSupports('SupportsFloat', '__float__', "
     "$int, $float);\n"},
    {"$typing_SupportsComplex",
     "const $typing_SupportsComplex = "
     "$typingSupports('SupportsComplex', '__complex__', $complex);\n"},
    {"$typing_SupportsBytes",
     "const $typing_SupportsBytes = $typingSupports('SupportsBytes', '__bytes__', "
     "$bytes);\n"},
    {"$typing_SupportsIndex", "const $typing_SupportsIndex = "
                              "$typingSupports('SupportsIndex', '__index__', $int);\n"},
    {"$typing_SupportsAbs",
     "const $typing_SupportsAbs = $typingSupports('SupportsAbs', '__abs__', $int, "
     "$float);\n"},
    {"$typing_SupportsRound",
     "const $typing_SupportsRound = $typingSupports('SupportsRound', '__round__', "
     "$int, $float);\n"},
    {"$typing_NamedTuple",
     "// class P(NamedTuple) and NamedTuple('P', [('x', int)]) both make a named "
     "tuple.\n"
     "function $typing_NamedTuple(...args) {\n"
     "  const [name, given] = $bind(args, ['typename', 'fields'], 1, 2, [undefined, "
     "$tuple([])], false, false);\n"
     "  const hints = new Map(Array.from($iter(given)).map((pair) => $list(pair)));\n"
     "  const cls = $namedTuple(name, Array.from(hints.keys()), new Map(), "
     "$moduleName);\n"
     "  cls.$members.__annotations__ = cls.__annotations__ = hints;\n"
     "  return cls;\n"
     "}\n"
     "$typing_NamedTuple.__name__ = $typing_NamedTuple.__qualname__ = 'NamedTuple';\n"
     "$typing_NamedTuple.__module__ = 'typing';\n"
     "$typing_NamedTuple.$makes = (name, bases, members) => {\n"
     "  for (const base of bases)\n"
     "    if (base !== $typing_NamedTuple && base?.$genericBase === undefined && "
     "base?.__name__ !== 'Generic')\n"
     "      throw $TypeError('can only inherit from a NamedTuple type and Generic');\n"
     "  const hints = members.__annotations__ ?? new Map(), fields = "
     "Array.from(hints.keys()), defaults = new Map();\n"
     "  for (const field of fields) {\n"
     "    if (field.startsWith('_')) throw $ValueError('Field names cannot start with "
     "an underscore: ' + $repr(field));\n"
     "    if (Object.hasOwn(members, field)) defaults.set(field, members[field]);\n"
     "    else if (defaults.size)\n"
     "      throw $TypeError('Non-default namedtuple field ' + field + ' cannot follow "
     "default field' + (defaults.size > 1 ? 's' : '') + ' ' +\n"
     "        Array.from(defaults.keys()).join(', '));\n"
     "  }\n"
     "  const cls = $namedTuple(name, fields, defaults, members.__module__ ?? "
     "$moduleName);\n"
     "  cls.$members.__annotations__ = cls.__annotations__ = hints;\n"
     "  cls.__qualname__ = members.__qualname__ ?? name;\n"
     "  cls.__orig_bases__ = $tuple(bases);\n"
     "  for (const key of Object.keys(members)) {\n"
     "    if (' __new__ __init__ __slots__ __getnewargs__ _fields _field_defaults "
     "_field_types _make _replace _asdict _source '.includes(' ' + key + ' '))\n"
     "      throw $errors.types.AttributeError('Cannot overwrite NamedTuple attribute "
     "' + key);\n"
     "    if (defaults.has(key) || key === '__annotations__' || key === '__qualname__' "
     "|| key === '__module__') continue;\n"
     "    if (key === '__doc__' && members[key] === null) continue;\n"
     "    $setMember(cls, key, members[key]);\n"
     "  }\n"
     "  return cls;\n"
     "};\n"},
    {"$typing_TypedDict",
     "// The class of a dictionary with known keys. Calling it makes an ordinary "
     "dictionary.\n"
     "function $typing_TypedDict(...args) {\n"
     "  const [name, given, total] = $bind(args, ['typename', 'fields', 'total'], 1, "
     "2, [undefined, new Map(), true], false, false);\n"
     "  return $typing_TypedDict.$makes(name, [$typing_TypedDict], { __annotations__: "
     "new Map(given.entries()) }, { total });\n"
     "}\n"
     "$typing_TypedDict.__name__ = $typing_TypedDict.__qualname__ = 'TypedDict';\n"
     "$typing_TypedDict.__module__ = 'typing';\n"
     "$typing_TypedDict.$makes = (name, bases, members, keywords) => {\n"
     "  const total = keywords?.total ?? true, hints = new Map(), required = new "
     "Set(), optional = new Set(), fixed = new Set();\n"
     "  for (const base of bases) {\n"
     "    if (base === $typing_TypedDict || base?.__name__ === 'Generic') continue;\n"
     "    if (!(base.$genericBase ?? base).$typedDict)\n"
     "      throw $TypeError('cannot inherit from both a TypedDict type and a "
     "non-TypedDict base class');\n"
     "    for (const pair of base.__annotations__.entries()) hints.set(pair[0], "
     "pair[1]);\n"
     "    for (const key of base.$keys[0]) required.add(key);\n"
     "    for (const key of base.$keys[1]) optional.add(key);\n"
     "    for (const key of base.$keys[2]) fixed.add(key);\n"
     "  }\n"
     "  for (const pair of (members.__annotations__ ?? new Map()).entries()) {\n"
     "    const key = pair[0];\n"
     "    let needed = total;\n"
     "    hints.set(key, typeof pair[1] === 'string' ? $typing_ForwardRef(pair[1]) : "
     "pair[1]);\n"
     "    for (let type = pair[1]; type?.__args__; type = type.__args__[0]) {\n"
     "      if (type.$typing === 'Required') needed = true;\n"
     "      else if (type.$typing === 'NotRequired') needed = false;\n"
     "      else if (type.$typing === 'ReadOnly') fixed.add(key);\n"
     "      else if (type.$typing !== 'Annotated') break;\n"
     "    }\n"
     "    (needed ? required : optional).add(key);\n"
     "    (needed ? optional : required).delete(key);\n"
     "  }\n"
     "  const cls = $libraryClass(name, members.__module__ ?? $moduleName, "
     "[$dictClass], {\n"
     "    __annotations__: hints, __doc__: members.__doc__ ?? null, __total__: total, "
     "__required_keys__: $frozenset(required), __optional_keys__: "
     "$frozenset(optional),\n"
     "    __readonly_keys__: $frozenset(fixed), __mutable_keys__: "
     "$frozenset(Array.from(hints.keys()).filter((key) => !fixed.has(key)))\n"
     "  });\n"
     "  cls.__annotations__ = hints;\n"
     "  cls.__orig_bases__ = $tuple(bases);\n"
     "  cls.$typedDict = true;\n"
     "  cls.$keys = [required, optional, fixed];\n"
     "  cls.$makes = $typing_TypedDict.$makes;\n"
     "  cls.$construct = (...values) => $dict(...values);\n"
     "  cls.$abcCheck = () => { throw $TypeError('TypedDict does not support instance "
     "and class checks'); };\n"
     "  return cls;\n"
     "};\n"},
    {"$typing_is_typeddict", "function $typing_is_typeddict(cls) {\n"
                             "  return cls?.$typedDict === true;\n"
                             "}\n"},
    {"$typingOverloads", "const $typingOverloads = new Map();\n"},
    {"$typing_overload", "function $typing_overload(fn) {\n"
                         "  const known = $weak($typingOverloads);\n"
                         "  if (known !== undefined) {\n"
                         "    const key = fn.__module__ + '.' + fn.__qualname__;\n"
                         "    if (!known.has(key)) known.set(key, []);\n"
                         "    known.get(key).push(fn);\n"
                         "  }\n"
                         "  return $typingOverloaded;\n"
                         "}\n"},
    {"$typingOverloaded",
     "function $typingOverloaded() {\n"
     "  throw $errors.types.NotImplementedError('You should not call an overloaded "
     "function. A series of @overload-decorated functions ' +\n"
     "    'outside a stub module should always be followed by an implementation that "
     "is not @overload-ed.');\n"
     "}\n"},
    {"$typing_get_overloads", "function $typing_get_overloads(fn) {\n"
                              "  return Array.from($typingOverloads.get(fn.__module__ "
                              "+ '.' + fn.__qualname__) ?? []);\n"
                              "}\n"},
    {"$typing_clear_overloads", "function $typing_clear_overloads() {\n"
                                "  $typingOverloads.clear();\n"
                                "  return null;\n"
                                "}\n"},
    {"$typing_assert_never", "function $typing_assert_never(value) {\n"
                             "  throw $errors.types.AssertionError('Expected code to "
                             "be unreachable, but got: ' + $repr(value));\n"
                             "}\n"},
    {"$typing_reveal_type", "function $typing_reveal_type(value) {\n"
                            "  $sys_stderr().write('Runtime type is ' + "
                            "$repr($pythonType(value).__name__) + '\\n');\n"
                            "  return value;\n"
                            "}\n"},
    {"$typing_dataclass_transform",
     "function $typing_dataclass_transform(...args) {\n"
     "  const given = $bind(args, ['eq_default', 'order_default', 'kw_only_default', "
     "'frozen_default', 'field_specifiers'], 0, 0,\n"
     "    [true, false, false, false, $tuple([])], false, $keywordMap);\n"
     "  return (cls) => {\n"
     "    cls.__dataclass_transform__ = new Map([['eq_default', given[0]], "
     "['order_default', given[1]], ['kw_only_default', given[2]],\n"
     "      ['frozen_default', given[3]], ['field_specifiers', given[4]], ['kwargs', "
     "given.kw]]);\n"
     "    return cls;\n"
     "  };\n"
     "}\n"},
    {"$typing_TYPE_CHECKING", "const $typing_TYPE_CHECKING = false;\n"},
    {"$typing_cast", "function $typing_cast(typ, val) {\n"
                     "  return val;\n"
                     "}\n"},
    {"$typing_assert_type", "function $typing_assert_type(val, typ) {\n"
                            "  return val;\n"
                            "}\n"},
    {"$typing_final", "function $typing_final(value) {\n"
                      "  value.__final__ = true;\n"
                      "  return value;\n"
                      "}\n"},
    {"$typing_override", "function $typing_override(value) {\n"
                         "  value.__override__ = true;\n"
                         "  return value;\n"
                         "}\n"},
    {"$typing_no_type_check", "function $typing_no_type_check(value) {\n"
                              "  value.__no_type_check__ = true;\n"
                              "  return value;\n"
                              "}\n"},
    {"$typing_no_type_check_decorator",
     "function $typing_no_type_check_decorator(decorator) {\n"
     "  $lib__warnings.$deprecated(\"'typing.no_type_check_decorator' is deprecated "
     "and slated for removal in Python 3.15\");\n"
     "  return (...args) => $typing_no_type_check(decorator(...args));\n"
     "}\n"},
