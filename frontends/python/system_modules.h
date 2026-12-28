/* The members of Python's operator and sys modules, one by one, so a program links
 * only those it names. A sys member is a function that gives the value. */
{"$operator_abs", "function $operator_abs(...x) {\n"
                  "  return $abs($bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
                  "}\n"},
    {"$operator_add", "function $operator_add(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $opAdd(a, b);\n"
                      "}\n"},
    {"$operator_and_",
     "function $operator_and_(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $opAnd(a, b);\n"
     "}\n"},
    {"$operator_attrgetter",
     "function $operator_attrgetter(...names) {\n"
     "  if (!names.length) throw $TypeError('attrgetter expected 1 argument, got 0');\n"
     "  for (const name of names)\n"
     "    if (typeof name !== 'string') throw $TypeError('attribute name must be a "
     "string');\n"
     "  return x => {\n"
     "    const all = names.map(name =>\n"
     "      name.split('.').reduce((value, part) => $py_getattr(value, part), x));\n"
     "    return all.length === 1 ? all[0] : $tuple(all);\n"
     "  };\n"
     "}\n"},
    {"$operator_call", "function $operator_call(f, ...x) {\n"
                       "  return f(...x);\n"
                       "}\n"},
    {"$operator_concat",
     "function $operator_concat(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  if ($numericValue(a) || a === null)\n"
     "    throw $TypeError(\"'\" + $typeName(a) + \"' object can't be "
     "concatenated\");\n"
     "  return $opAdd(a, b);\n"
     "}\n"},
    {"$operator_contains",
     "function $operator_contains(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $compare('in', b, a);\n"
     "}\n"},
    {"$operator_countOf",
     "function $operator_countOf(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  let count = 0;\n"
     "  for (const item of $iter(a)) if (item === b || $compare('==', item, b)) "
     "count++;\n"
     "  return count;\n"
     "}\n"},
    {"$operator_delitem",
     "function $operator_delitem(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  $remove(a, b);\n"
     "  return null;\n"
     "}\n"},
    {"$operator_eq", "function $operator_eq(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('==', a, b);\n"
                     "}\n"},
    {"$operator_floordiv",
     "function $operator_floordiv(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $opFloor(a, b);\n"
     "}\n"},
    {"$operator_ge", "function $operator_ge(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('>=', a, b);\n"
                     "}\n"},
    {"$operator_getitem",
     "function $operator_getitem(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $get(a, b);\n"
     "}\n"},
    {"$operator_gt", "function $operator_gt(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('>', a, b);\n"
                     "}\n"},
    {"$operator_iadd",
     "function $operator_iadd(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('+', a, b);\n"
     "}\n"},
    {"$operator_iand",
     "function $operator_iand(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('&', a, b);\n"
     "}\n"},
    {"$operator_iconcat",
     "function $operator_iconcat(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  if ($numericValue(a) || a === null)\n"
     "    throw $TypeError(\"'\" + $typeName(a) + \"' object can't be "
     "concatenated\");\n"
     "  return $inplace('+', a, b);\n"
     "}\n"},
    {"$operator_ifloordiv",
     "function $operator_ifloordiv(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('//', a, b);\n"
     "}\n"},
    {"$operator_ilshift",
     "function $operator_ilshift(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('<<', a, b);\n"
     "}\n"},
    {"$operator_imatmul",
     "function $operator_imatmul(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('@', a, b);\n"
     "}\n"},
    {"$operator_imod",
     "function $operator_imod(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('%', a, b);\n"
     "}\n"},
    {"$operator_imul",
     "function $operator_imul(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('*', a, b);\n"
     "}\n"},
    {"$operator_index",
     "function $operator_index(...x) {\n"
     "  return $asIndex($bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
     "}\n"},
    {"$operator_indexOf",
     "function $operator_indexOf(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  let at = 0;\n"
     "  for (const item of $iter(a)) {\n"
     "    if (item === b || $compare('==', item, b)) return at;\n"
     "    at++;\n"
     "  }\n"
     "  throw $ValueError('sequence.index(x): x not in sequence');\n"
     "}\n"},
    {"$operator_inv",
     "function $operator_inv(...x) {\n"
     "  return $numberUnary('~', $bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
     "}\n"},
    {"$operator_invert",
     "function $operator_invert(...x) {\n"
     "  return $numberUnary('~', $bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
     "}\n"},
    {"$operator_ior", "function $operator_ior(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $inplace('|', a, b);\n"
                      "}\n"},
    {"$operator_ipow",
     "function $operator_ipow(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('**', a, b);\n"
     "}\n"},
    {"$operator_irshift",
     "function $operator_irshift(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('>>', a, b);\n"
     "}\n"},
    {"$operator_is_", "function $operator_is_(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return a === b;\n"
                      "}\n"},
    {"$operator_is_not",
     "function $operator_is_not(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return a !== b;\n"
     "}\n"},
    {"$operator_isub",
     "function $operator_isub(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('-', a, b);\n"
     "}\n"},
    {"$operator_itemgetter",
     "function $operator_itemgetter(...items) {\n"
     "  if (!items.length) throw $TypeError('itemgetter expected 1 argument, got 0');\n"
     "  return x => {\n"
     "    const all = items.map(item => $get(x, item));\n"
     "    return all.length === 1 ? all[0] : $tuple(all);\n"
     "  };\n"
     "}\n"},
    {"$operator_itruediv",
     "function $operator_itruediv(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('/', a, b);\n"
     "}\n"},
    {"$operator_ixor",
     "function $operator_ixor(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $inplace('^', a, b);\n"
     "}\n"},
    {"$operator_le", "function $operator_le(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('<=', a, b);\n"
                     "}\n"},
    {"$operator_length_hint",
     "function $operator_length_hint(...x) {\n"
     "  const [a, b] = $bind(x, ['obj', 'default'], 2, 2, [undefined, 0], false, "
     "false);\n"
     "  if (a != null && a.__length_hint__) return a.__length_hint__();\n"
     "  return a != null && typeof a === 'object' && typeof a.next === 'function' ? b "
     ":\n"
     "    $len(a);\n"
     "}\n"},
    {"$operator_lshift",
     "function $operator_lshift(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $binary('<<', a, b);\n"
     "}\n"},
    {"$operator_lt", "function $operator_lt(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('<', a, b);\n"
                     "}\n"},
    {"$operator_matmul",
     "function $operator_matmul(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $binary('@', a, b);\n"
     "}\n"},
    {"$operator_methodcaller", "function $operator_methodcaller(name, ...args) {\n"
                               "  return x => $py_getattr(x, name)(...args);\n"
                               "}\n"},
    {"$operator_mod", "function $operator_mod(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return typeof a === 'string' || a instanceof Uint8Array ? "
                      "$percentFormat(a, b) :\n"
                      "    $opMod(a, b);\n"
                      "}\n"},
    {"$operator_mul", "function $operator_mul(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $opMul(a, b);\n"
                      "}\n"},
    {"$operator_ne", "function $operator_ne(...x) {\n"
                     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                     "  return $rich('!=', a, b);\n"
                     "}\n"},
    {"$operator_neg",
     "function $operator_neg(...x) {\n"
     "  return $numberUnary('-', $bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
     "}\n"},
    {"$operator_not_", "function $operator_not_(...x) {\n"
                       "  return !$bool($bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
                       "}\n"},
    {"$operator_or_", "function $operator_or_(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $binary('|', a, b);\n"
                      "}\n"},
    {"$operator_pos",
     "function $operator_pos(...x) {\n"
     "  return $numberUnary('+', $bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
     "}\n"},
    {"$operator_pow", "function $operator_pow(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $binary('**', a, b);\n"
                      "}\n"},
    {"$operator_rshift",
     "function $operator_rshift(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $opShr(a, b);\n"
     "}\n"},
    {"$operator_setitem",
     "function $operator_setitem(...x) {\n"
     "  const [a, b, c] = $bind(x, ['a', 'b', 'c'], 3, 3, [], false, false);\n"
     "  $put(a, b, c);\n"
     "  return null;\n"
     "}\n"},
    {"$operator_sub", "function $operator_sub(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $opSub(a, b);\n"
                      "}\n"},
    {"$operator_truediv",
     "function $operator_truediv(...x) {\n"
     "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
     "  return $binary('/', a, b);\n"
     "}\n"},
    {"$operator_truth", "function $operator_truth(...x) {\n"
                        "  return $bool($bind(x, ['a'], 1, 1, [], false, false)[0]);\n"
                        "}\n"},
    {"$operator_xor", "function $operator_xor(...x) {\n"
                      "  const [a, b] = $bind(x, ['a', 'b'], 2, 2, [], false, false);\n"
                      "  return $opXor(a, b);\n"
                      "}\n"},
    {"$sys___stderr__", "function $sys___stderr__() {\n"
                        "  $sys_stderr(); return $sys_stderr.$stream;\n"
                        "}\n"},
    {"$sys___stdout__", "function $sys___stdout__() {\n"
                        "  $sys_stdout();\n"
                        "  return $sys_stdout.$stream ?? $standardStream('<stdout>', "
                        "text => $system.write_output(text));\n"
                        "}\n"},
    {"$sys_displayhook",
     "function $sys_displayhook() {\n"
     "  if (!$sys_displayhook.$hook) {\n"
     "    $sys_displayhook.$hook = (...args) => {\n"
     "      const [value] = $bind(args, ['object'], 1, 1, [], false, false);\n"
     "      if (value === null) return null;\n"
     "      const builtins = $sys_displayhook.$builtins;\n"
     "      if (builtins) builtins._ = null;\n"
     "      const stdout = $sys_stdout();\n"
     "      if (stdout === null) throw $errors.types.RuntimeError('lost sys.stdout');\n"
     "      stdout.write($repr(value));\n"
     "      stdout.write('\\n');\n"
     "      if (builtins) builtins._ = value;\n"
     "      return null;\n"
     "    };\n"
     "  }\n"
     "  return $sys_displayhook.$hook;\n"
     "}\n"},
    {"$sys_executable", "function $sys_executable() {\n"
                        "  return '';\n"
                        "}\n"},
    {"$sys_float_repr_style", "function $sys_float_repr_style() {\n"
                              "  return 'short';\n"
                              "}\n"},
    {"$sysLimitGet",
     "function $sysLimitGet(name, args) {\n"
     "  if (args.length && args[args.length - 1]?.$keywords)\n"
     "    throw $TypeError('sys.' + name + '() takes no keyword arguments');\n"
     "  if (args.length) throw $TypeError('sys.' + name + '() takes no arguments (' + "
     "args.length + ' given)');\n"
     "}\n"},
    {"$sysLimitArg",
     "function $sysLimitArg(name, parameter, args) {\n"
     "  const kw = args[args.length - 1]?.$keywords;\n"
     "  if (kw) args.pop();\n"
     "  const count = args.length + (kw ? Object.keys(kw).length : 0);\n"
     "  if (count > 1) throw $TypeError(name + '() takes at most 1 ' +\n"
     "    (args.length ? '' : 'keyword ') + 'argument (' + count + ' given)');\n"
     "  if (!args.length && (!kw || kw[parameter] === undefined))\n"
     "    throw $TypeError(name + \"() missing required argument '\" + parameter + \"' "
     "(pos 1)\");\n"
     "  const value = Number($asIndex(args.length ? args[0] : kw[parameter]));\n"
     "  if (value < -2147483648 || value > 2147483647)\n"
     "    throw $errors.types.OverflowError('Python int too large to convert to C "
     "int');\n"
     "  return value;\n"
     "}\n"},
    {"$originDepth", "const $originDepth = {value: 0};\n"},
    {"$sys_get_coroutine_origin_tracking_depth",
     "function $sys_get_coroutine_origin_tracking_depth() {\n"
     "  return (...args) => {\n"
     "    $sysLimitGet('get_coroutine_origin_tracking_depth', args);\n"
     "    return $originDepth.value;\n"
     "  };\n"
     "}\n"},
    {"$sys_set_coroutine_origin_tracking_depth",
     "function $sys_set_coroutine_origin_tracking_depth() {\n"
     "  return (...args) => {\n"
     "    const depth = $sysLimitArg('set_coroutine_origin_tracking_depth', 'depth', "
     "args);\n"
     "    if (depth < 0) throw $ValueError('depth must be >= 0');\n"
     "    $originDepth.value = depth;\n"
     "    return null;\n"
     "  };\n"
     "}\n"},
    {"$sys_get_int_max_str_digits",
     "function $sys_get_int_max_str_digits() {\n"
     "  return (...args) => {\n"
     "    $sysLimitGet('get_int_max_str_digits', args);\n"
     "    return $intDigits.limit;\n"
     "  };\n"
     "}\n"},
    {"$sys_set_int_max_str_digits",
     "function $sys_set_int_max_str_digits() {\n"
     "  return (...args) => {\n"
     "    const value = $sysLimitArg('set_int_max_str_digits', 'maxdigits', args);\n"
     "    if (value !== 0 && value < 640) throw $ValueError('maxdigits must be 0 or "
     "larger than 640');\n"
     "    $intDigits.limit = value;\n"
     "    return null;\n"
     "  };\n"
     "}\n"},
    {"$sys_getdefaultencoding", "function $sys_getdefaultencoding() {\n"
                                "  return () => 'utf-8';\n"
                                "}\n"},
    /* os_encoding.h preserves undecodable filename bytes as low surrogates. */
    {"$sys_getfilesystemencodeerrors",
     "function $sys_getfilesystemencodeerrors() {\n"
     "  return (...args) => {\n"
     "    if (args.length && args[args.length - 1]?.$keywords)\n"
     "      throw $TypeError('sys.getfilesystemencodeerrors() takes no keyword "
     "arguments');\n"
     "    if (args.length)\n"
     "      throw $TypeError('sys.getfilesystemencodeerrors() takes no arguments (' + "
     "args.length + ' given)');\n"
     "    return 'surrogateescape';\n"
     "  };\n"
     "}\n"},
    {"$sys_getfilesystemencoding", "function $sys_getfilesystemencoding() {\n"
                                   "  return () => 'utf-8';\n"
                                   "}\n"},
    {"$sys_hash_info", "function $sys_hash_info() {\n"
                       "  return $sysFields('sys.hash_info', { width: 64, modulus: "
                       "2305843009213693951n, inf: 314159, nan: 0,\n"
                       "    imag: 1000003, algorithm: 'siphash13', hash_bits: 64, "
                       "seed_bits: 128, cutoff: 0 });\n"
                       "}\n"},
    {"$sys_hexversion", "function $sys_hexversion() {\n"
                        "  return 0x030d05f0;\n"
                        "}\n"},
    {"$sys_int_info", "function $sys_int_info() {\n"
                      "  return $sysFields('sys.int_info', { bits_per_digit: 30, "
                      "sizeof_digit: 4, default_max_str_digits: 4300,\n"
                      "    str_digits_check_threshold: 640 });\n"
                      "}\n"},
    {"$sys_is_finalizing", "function $sys_is_finalizing() {\n"
                           "  return () => false;\n"
                           "}\n"},
    {"$sys_path", "function $sys_path() {\n"
                  "  return [''];\n"
                  "}\n"},
    /* CPython 3.13.5 Py_GetCopyright(), also used by site.setcopyright. */
    {"$sys_copyright",
     "function $sys_copyright() {\n"
     "  return '"
     "Copyright (c) 2001-2024 Python Software Foundation.\\n"
     "All Rights Reserved.\\n"
     "\\n"
     "Copyright (c) 2000 BeOpen.com.\\n"
     "All Rights Reserved.\\n"
     "\\n"
     "Copyright (c) 1995-2001 Corporation for National Research Initiatives.\\n"
     "All Rights Reserved.\\n"
     "\\n"
     "Copyright (c) 1991-1995 Stichting Mathematisch Centrum, Amsterdam.\\n"
     "All Rights Reserved."
     "';\n}\n"},
    {"$sys_version", "function $sys_version() {\n"
                     "  return '3.13.5 (Ziran)';\n"
                     "}\n"},
    {"$sys_warnoptions", "function $sys_warnoptions() {\n"
                         "  if (!$sys_warnoptions.$list) $sys_warnoptions.$list = [];\n"
                         "  return $sys_warnoptions.$list;\n"
                         "}\n"},
    {"$sys_byteorder", "function $sys_byteorder() {\n"
                       "  return 'little';\n"
                       "}\n"},
    {"$sys_exc_info",
     "function $sys_exc_info() {\n"
     "  return () => {\n"
     "    const error = $errors.handled ?? null;\n"
     "    return $tuple(error === null ? [null, null, null] :\n"
     "      [$pythonType(error), error, error.__traceback__ ?? null]);\n"
     "  };\n"
     "}\n"},
    {"$sys_exception",
     "function $sys_exception() {\n"
     "  return (...args) => {\n"
     "    if (args.length) throw $TypeError('sys.exception() takes no arguments');\n"
     "    return $errors.handled ?? null;\n"
     "  };\n"
     "}\n"},
    {"$sys_exit",
     "function $sys_exit() {\n"
     "  return (...args) => {\n"
     "    if (args.length > 1 || args[0]?.$keywords)\n"
     "      throw $TypeError('sys.exit() takes at most one positional argument');\n"
     "    const code = args[0];\n"
     "    throw $chain(code == null ? $errors.types.SystemExit() :\n"
     "      code.$tuple ? $errors.types.SystemExit(...code) : "
     "$errors.types.SystemExit(code),\n"
     "      true);\n"
     "  };\n"
     "}\n"},
    {"$sys_flags",
     "function $sys_flags(fields, gil) {\n"
     "  const row = $sysFields('sys.flags', fields);\n"
     "  function flags() { throw $TypeError(\"cannot create 'sys.flags' instances\"); "
     "}\n"
     "  flags.__name__ = 'flags';\n"
     "  flags.__module__ = 'sys';\n"
     "  flags.__base__ = $tuple;\n"
     "  row.$type = flags;\n"
     "  row.__str__ = row.__repr__;\n"
     "  if (gil !== undefined) row.gil = gil;\n"
     "  flags.n_sequence_fields = row.n_sequence_fields = row.length;\n"
     "  flags.n_fields = row.n_fields = row.length + Number(gil !== undefined);\n"
     "  flags.n_unnamed_fields = row.n_unnamed_fields = 0;\n"
     "  row.__setattr__ = row.__delattr__ = key => {\n"
     "    if (Object.hasOwn(fields, key) || (key === 'gil' && gil !== undefined))\n"
     "      throw $errors.types.AttributeError('readonly attribute');\n"
     "    if (Object.hasOwn(flags, key))\n"
     "      throw $errors.types.AttributeError(\"'sys.flags' object attribute '\" + "
     "key + \"' is read-only\");\n"
     "    throw $errors.types.AttributeError(\"'sys.flags' object has no attribute '\" "
     "+ key +\n"
     "      \"' and no __dict__ for setting new attributes\");\n"
     "  };\n"
     "  return row;\n"
     "}\n"},
    {"$sys_float_info",
     "function $sys_float_info() {\n"
     "  return $sysFields('sys.float_info', {\n"
     "    max: 1.7976931348623157e308, max_exp: 1024, max_10_exp: 308,\n"
     "    min: 2.2250738585072014e-308, min_exp: -1021, min_10_exp: -307, dig: 15,\n"
     "    mant_dig: 53, epsilon: 2.220446049250313e-16, radix: 2, rounds: 1});\n"
     "}\n"},
    {"$recursion",
     "// The entry module starts at depth one. A rejected call never enters its\n"
     "// body, so only successful entries need to unwind the depth counter.\n"
     "const $recursion = {\n"
     "  limit: 1000, depth: 1,\n"
     "  enter() {\n"
     "    if (this.depth >= this.limit)\n"
     "      throw $errors.types.RecursionError('maximum recursion depth exceeded');\n"
     "    this.depth++;\n"
     "  }\n"
     "};\n"},
    {"$audit",
     "const $audit = (() => {\n"
     "  const hooks = [];\n"
     "  function emit(event, args) {\n"
     "    if (!hooks.length) return null;\n"
     "    const name = $when('extended', $plain)?.(event) ?? event;\n"
     "    if (typeof name !== 'string')\n"
     "      throw $TypeError(\"expected str for argument 'event', not \" + "
     "$typeName(event));\n"
     "    const label = name.split('\\x00')[0];\n"
     "    const values = $tuple(args);\n"
     "    // Include hooks registered by another hook during dispatch.\n"
     "    for (let i = 0; i < hooks.length; i++) {\n"
     "      const hook = hooks[i];\n"
     "      if (typeof hook !== 'function')\n"
     "        throw $TypeError(\"'\" + $typeName(hook) + \"' object is not "
     "callable\");\n"
     "      hook(label, values);\n"
     "    }\n"
     "    return null;\n"
     "  }\n"
     "  function add(hook) {\n"
     "    try {\n"
     "      emit('sys.addaudithook', []);\n"
     "    } catch (error) {\n"
     "      if (!$errors.matches(error, $errors.types.Exception)) throw error;\n"
     "      return null;\n"
     "    }\n"
     "    hooks.push(hook);\n"
     "    return null;\n"
     "  }\n"
     "  return { emit, add };\n"
     "})();\n"},
    {"$sys_addaudithook",
     "function $sys_addaudithook() {\n"
     "  return (...args) => {\n"
     "    const kw = args[args.length - 1]?.$keywords ? args.pop().$keywords : {};\n"
     "    const count = args.length + Object.keys(kw).length;\n"
     "    if (count > 1)\n"
     "      throw $TypeError('addaudithook() takes at most 1 argument (' + count + ' "
     "given)');\n"
     "    if (!args.length && !Object.hasOwn(kw, 'hook'))\n"
     "      throw $TypeError(\"addaudithook() missing required argument 'hook' (pos "
     "1)\");\n"
     "    return $audit.add(args.length ? args[0] : kw.hook);\n"
     "  };\n"
     "}\n"},
    {"$sys_audit", "function $sys_audit() {\n"
                   "  return (...args) => {\n"
                   "    if (args[args.length - 1]?.$keywords && "
                   "Object.keys(args.pop().$keywords).length)\n"
                   "      throw $TypeError('sys.audit() takes no keyword arguments');\n"
                   "    if (!args.length)\n"
                   "      throw $TypeError(\"audit() missing 1 required positional "
                   "argument: 'event'\");\n"
                   "    return $audit.emit(args[0], args.slice(1));\n"
                   "  };\n"
                   "}\n"},
    {"$sys_getrecursionlimit", "function $sys_getrecursionlimit() {\n"
                               "  return (...args) => {\n"
                               "    $sysLimitGet('getrecursionlimit', args);\n"
                               "    return $recursion.limit;\n"
                               "  };\n"
                               "}\n"},
    {"$sys_intern", "function $sys_intern() {\n"
                    "  return text => text;\n"
                    "}\n"},
    {"$sys_maxsize", "function $sys_maxsize() {\n"
                     "  return 9223372036854775807n;\n"
                     "}\n"},
    {"$sys_maxunicode", "function $sys_maxunicode() {\n"
                        "  return 1114111;\n"
                        "}\n"},
    {"$sys_setrecursionlimit",
     "function $sys_setrecursionlimit() {\n"
     "  return (...args) => {\n"
     "    if (args[args.length - 1]?.$keywords)\n"
     "      throw $TypeError('sys.setrecursionlimit() takes no keyword arguments');\n"
     "    if (args.length !== 1)\n"
     "      throw $TypeError('sys.setrecursionlimit() takes exactly one argument (' + "
     "args.length + ' given)');\n"
     "    const limit = $sysLimitArg('setrecursionlimit', 'limit', args);\n"
     "    if (limit < 1) throw $ValueError('recursion limit must be greater or equal "
     "than 1');\n"
     "    if (limit <= $recursion.depth)\n"
     "      throw $errors.types.RecursionError('cannot set the recursion limit to ' + "
     "limit +\n"
     "        ' at the recursion depth ' + $recursion.depth + ': the limit is too "
     "low');\n"
     "    $recursion.limit = limit;\n"
     "    return null;\n"
     "  };\n"
     "}\n"},
    {"$sys___stdin__",
     "function $sys___stdin__() {\n"
     "  if ($sys___stdin__.$stream === undefined) {\n"
     "    const stream = $builtin_io.open(0, 'r', -1, null, null, null, false);\n"
     "    stream.name = '<stdin>';\n"
     "    stream.encoding = 'utf-8';\n"
     "    $sys___stdin__.$stream = stream;\n"
     "  }\n"
     "  return $sys___stdin__.$stream;\n"
     "}\n"},
    {"$sys_stdin", "function $sys_stdin() {\n"
                   "  return $sys_stdin.$redirect === undefined ? $sys___stdin__() : "
                   "$sys_stdin.$redirect;\n"
                   "}\n"},
    {"$sys_stderr", "function $sys_stderr() {\n"
                    "  if ($sys_stderr.$stream === undefined)\n"
                    "    $sys_stderr.$stream = $standardStream('<stderr>', text => "
                    "$system.write_error(text));\n"
                    "  return $sys_stderr.$redirect === undefined ? "
                    "$sys_stderr.$stream : $sys_stderr.$redirect;\n"
                    "}\n"},
    {"$sys_stdout",
     "function $sys_stdout() {\n"
     "  if ($sys_stdout.$stream === undefined)\n"
     "    $sys_stdout.$stream = $standardStream('<stdout>', text => "
     "$system.write_output(text));\n"
     "  return $print.$redirect ?? $sys_stdout.$stream;\n"
     "}\n"
     "$sys_stdout.set = stream => {\n"
     "  $print.$redirect = stream === $sys_stdout.$stream ? undefined : stream;\n"
     "};\n"},
    {"$sys_version_info",
     "function $sys_version_info() {\n"
     "  return $sysFields('sys.version_info',\n"
     "    {major: 3, minor: 13, micro: 5, releaselevel: 'final', serial: 0});\n"
     "}\n"},
    {"$sysFields",
     "function $sysFields(name, fields) {\n"
     "  const values = $tuple(Object.values(fields));\n"
     "  for (const key of Object.keys(fields)) values[key] = fields[key];\n"
     "  values.__repr__ = () => name + '(' +\n"
     "    Object.keys(fields).map(key => key + '=' + $repr(fields[key])).join(', ') + "
     "')';\n"
     "  return values;\n"
     "}\n"},
    {"$standardStream",
     "function $standardStream(name, write) {\n"
     "  const put = text => {\n"
     "    if (typeof text !== 'string')\n"
     "      throw $TypeError('write() argument must be str, not ' + $typeName(text));\n"
     "    write(text);\n"
     "    return $stringAPI.scalarLength(text);\n"
     "  };\n"
     "  return {\n"
     "    $type: $textStream, name, encoding: 'utf-8', errors: 'strict', closed: "
     "false,\n"
     "    fileno: (...args) => {\n"
     "      if (args[args.length - 1]?.$keywords) {\n"
     "        const keys = args.pop().$keywords;\n"
     "        if (Object.keys(keys).length) throw $TypeError('TextIOWrapper.fileno() "
     "takes no keyword arguments');\n"
     "      }\n"
     "      if (args.length) throw $TypeError('TextIOWrapper.fileno() takes no "
     "arguments (' + args.length + ' given)');\n"
     "      return name === '<stdout>' ? 1 : 2;\n"
     "    },\n"
     "    write: put,\n"
     "    writelines: lines => {\n"
     "      for (const line of $iter(lines)) put(line);\n"
     "      return null;\n"
     "    },\n"
     "    flush: () => null,\n"
     "    isatty: () => false,\n"
     "    writable: () => true,\n"
     "    readable: () => false\n"
     "  };\n"
     "}\n"
     "function $textStream() { throw $TypeError('cannot create a standard stream'); }\n"
     "$textStream.__name__ = 'TextIOWrapper';\n"
     "$textStream.__module__ = '_io';\n"},
