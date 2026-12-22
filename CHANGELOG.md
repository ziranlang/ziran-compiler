# Changelog

## [Unreleased]

- Read constants, module slots, captures and closure identity in place in native
  code instead of calling the runtime. Run short functions that only read
  storage without a frame, including through a guarded call by member name, and
  fall back to the ordinary call whenever a check fails.

- Call Lua functions directly with their arguments in registers. Only a callee
  that returns result packs or an argument list of unknown length builds a list.
  Lower `zxv_result_type` to the neutral RESULT_TYPE builtin.

- Link the Lua `debug` library into chunks that name it or can reach any
  global. It opens after `package`, whose tables its registry shares.

- Lower `zxv_handle_call` in C99 modules to the neutral HANDLE_CALL builtin
  and link `xpcall` from the Lua base library.

- Build Linux native applications from immutable module LLVM units with separate
  image bindings, full ThinLTO and managed workers. Reuse the project's
  `build/native` directory under a host lock and preserve final executables.

- Split large managed, typed and pure scalar native functions using an emitted
  LLVM size budget and at most 128 ZX operations per region. Keep invocation
  scratch, typed arguments, guest depth and polling semantics intact, with full
  optimization and ThinLTO. Use compact unsigned dispatch maps and counted
  copies for large call argument lists; preserve small inline copies and the
  portable image. Capture sizing output through the portable host provider.

- Link only the Lua base functions a chunk uses, plus what they call, and the string
  family only when the chunk names `string`. Read native `requires` from native.json.

- Write the distribution descriptor only for a real edition. Local builds read as
  edition "unknown" without it, which saves about 100 bytes per image.

- Build print-only programs' trees directly in core instead of parsing generated
  TypeScript, so no frontend depends on another for Hello World.

- Give a program's entry module its file stem as identity. A program that only prints
  literal text compiles to the same image in every source language.

- Demand console exports by member and emit already formatted literal stdout lines directly.

- Describe Android image features in the service header so portable app
  packaging selects the same 3D and scalar-data providers without emitting LLVM.

- Bind the JavaScript and TypeScript console global to the portable JavaScript
  adapter and preserve typed class names and prototype descriptors.

- Report native LLVM function and basic-block maxima by streaming each emitted
  unit, including module bodies outside the image binding unit.

- Lower `zxv_fiber_new`, `zxv_fiber_resume`, `zxv_fiber_yield`,
  `zxv_fiber_state` and `zxv_fiber_current` in C99 modules to the neutral
  fiber builtins.

- Add explicit per-module native LLVM emission with stable module/function
  symbols and a separate image binding unit. Preserve direct, scalar and typed
  lowering while unchanged module bodies survive image-index relocation.

- Type intrinsic form submission events with the portable successful-submission callback.

- Scope native service preludes to the executable entry unit so app service
  changes preserve immutable SDK and module objects.

- Respect the assigned build worker budget when compiling Android OpenSSL.

- Reserve C99 exports before lowering sibling modules. Initialize Lua table
  access before a TypeScript consumer reads properties during startup,
  regardless of which sibling the entry point imports first.

- Pass a string pool hint to the Lua module for ASCII field and global reads.
  Keep dynamic keys and non-ASCII strings on the general indexing path.

- Compare dynamic Lua operands directly when both values are numbers. Keep
  string ordering, nil equality, metamethods and errors in the Lua module.

- Read `UNIT_AT` directly from string storage in native code. Preserve index
  truncation, out-of-range NaN results, byte strings and type diagnostics.

- Emit ZX01 float comparisons for proven Lua numbers and use direct equality
  when either operand is a number or Boolean. Preserve Lua ordering errors and
  metamethods for other values.

- Bound long straight-line native initialization with fully optimized helpers,
  preserving ZX image identity and keeping loops inline. ARMv7 compile median
  for the mixed-data fixture falls from 5.78 s to 1.02 s; cover frame aliases
  and loop exclusion in the native emitter tests.

- Make the C value API language-neutral for strings: zxv_length lowers to
  LENGTH_OF, zxv_concat and every zx_join step to JOIN, zxv_char to
  UNIT_STRING and zxv_char_code to UNIT_AT. A C number passed to zx_join is a
  compile error; a non-string reaching a join, or the length of anything but a
  string, array or numeric view, is a runtime error instead of a JavaScript
  conversion. ziran_value.h adds static text and item helpers over the neutral
  operations (zxv_starts_with, zxv_ends_with, zxv_units_after, zxv_join_items,
  zxv_split, zxv_replace_all, zxv_replace_first, zxv_repeat); unused helpers
  add nothing to an image.

- Compile `LENGTH_OF` directly for strings and plain arrays in native code.
  Preserve logical lengths for sparse arrays and numeric views, and skip
  redundant numeric checks on the result.

- Trace pure C99 export construction only when its global slot is demanded,
  preserving effectful initializers and native/service callback roots. Find C
  declaration prefixes after the initializer guard instead of counting its
  instructions. Omit unobservable Lua bootstrap families for closed roots and
  retain math for dynamic environments and host hooks.

- Read native string and plain array lengths directly across a receiver
  copy. Use ZX01 operand roles to preserve live keys and keep branch targets
  and dynamic property reads intact.

- Compare short strings by code unit in native tagged equality. Reject
  unequal lengths immediately and retain bulk comparison for longer spans.

- Preserve explicit collection constructor types during inference, infer nested
  Map assignments from context and terminate control flow after never-returning
  calls. Check imported guards and callback captures with negative regressions.

- Lower `zxv_gc_collect`, `zxv_gc_count` and `zxv_gc_automatic` in C99
  modules to the neutral collector builtins.

- Lower `zxv_frame_at`, `zxv_function_info`, `zxv_function_lines`,
  `zxv_capture`, `zxv_set_capture`, `zxv_frame_local` and
  `zxv_set_frame_local` in C99 modules to the neutral reflection builtins.

- Preserve ordered concrete and generic overloads in public descriptors and
  saved-image imports. C99 `ZX_OVERLOAD` union declarations bind each signature
  independently; editor views retain the same order and ref nullability.

- Remove retired Lua table, pack, conversion and tail-request C99 intrinsics
  and declarations; compatibility modules implement them with neutral storage.

- Read string and plain array lengths directly in native code when the key
  is constant. Preserve live keys, branches and dynamic property access.

- Keep JSX tags and text outside the regex lexical goal during TypeScript
  lookahead, including nested ternaries, fragments and braced regex expressions.

- Preserve field annotations when a generic C99 record is reused in return and
  argument types or across exports, including nullable ref values.

- Preserve ECMAScript regex escapes during TypeScript expression lookahead and
  keep defaulted constructor parameter properties required on instances. Cover
  saved-image behavior and rejection of malformed escapes and invalid types.

- Lower mixed-language Lua table access through explicit module exports.
  Remove the retired runtime table tags and conversion helpers from the bridge.

- Package the existing Lua frontend and shared ZX01 encoder as an optional
  source-to-image service. Keep compilation isolated from the caller and
  resolve the same scoped source inventory for native, web and Android.

- Lower proven numeric Lua expressions and effect-free numeric-for arithmetic
  through the shared optimizer to ordinary ZX01 f64 operations. Preserve dynamic
  conversions and metamethod calls; keep mutable and captured locals unproven.

- Lower Lua sources through compiled ziran/lua functions and explicit environment
  cells. Mark varargs and function environments through the module and generate
  ordinary zero-capture initializers. Check self-contained images with Lua 5.1.

- Initialize C99 static literals and constant data before deferred expressions,
  evaluate deferred initializers in declaration order, and zero promoted values
  before either phase. Static value arrays retain bound callbacks when initialized
  from earlier statics; cover mixed records, runtime writes and saved/native images.

- Keep the ZX01 block-argument regression bounded to 392 bytes and 12 frame
  registers; report exact image size, frame size and 72 loop/branch results.
  The runtime reader reuses dead scratch slots after forwarding SSA values.

- Preserve unconstrained generic function signatures and required tuple
  positions in portable type descriptors and checked binary imports. C99
  declaration shapes use ZX_PARAMETER and ZX_TUPLE; generated bindings retain
  the same type relationships.

- Give portable C modules the neutral item and unit operations: zxv_append,
  zxv_splice, zxv_range, zxv_index, zxv_find, zxv_find_last and zxv_own_keys
  lower to builtins 232–237, and zxv_units_from and zxv_unit_data move 16-bit
  code units between strings and linear memory in one bulk operation.

- Inline byte-string representation checks in native code. Read the heap
  marker only for strings and preserve aliased arguments and live builtins.

- Remove runtime Lua loader/reloader dependencies and core provider exceptions.
  Keep Lua operation constants and source lowering in the frontend; compatibility
  functions compile into each image without built-in runner support.

- Build the C99, Lua, Python and TypeScript frontends as independent source
  packages like Java. Each archive is rebuilt against the consumer's headers,
  exports exactly its declared entry points and may depend only on the
  frontend packages it names. Check C99, Python, TypeScript and JavaScript
  fixtures against `cc`, CPython, Lua 5.1 and recorded output.

- Compare tagged values directly in native code for adjacent two-argument
  `SAME_VALUE` calls. Keep the runtime content comparison for distinct string
  buffers and preserve live builtin values and alternate control-flow entries.

- Read a value's type tag directly in native code when one register copy
  prepares the argument. Preserve live copies and calls with alternate entry
  points.

- Preserve Promise result types through inferred and declared exports,
  portable descriptors, binary imports and TypeScript/Python bindings.
  Keep unknown results checked rather than importing them as dynamic values.

- Lower Lua `not` and short-circuit branches with Boolean negation after
  testing dynamic operands through the Lua module. Skip redundant tests
  when every possible result is already Boolean.

- Emit C callback helpers and private function wrappers only when referenced.
  Check both branches of constant integer conditions and retain entry labels.
  Select a smaller formatter when all reachable `printf` calls allow it.

- Split automatic cache maintenance into resumable scans. Let readers run
  during enumeration and recheck each deletion under an exclusive lease.

- Reuse signed value tags in native integer conversions and skip temporary
  builtin loads when every path through a short branch discards them.
  Keep loads when either branch reads the value or a loop obscures its use.

- Emit length-prefixed ZX01 functions through the shared encoder.
  Inspect logical operands and exact instruction spans. Elide unused entry
  values in functions that never read undefined.

- Bypass empty forward jumps and redundant consecutive scope exits when
  their ZX01 block arguments pass through unchanged. Preserve typed inputs,
  loop backedges and visible writes without allocating shared registers.

- Pin the JavaScript Math adapter, shared numeric arity and illustrated
  ZX01 specification in the standalone compiler build.

- Share up to eight repeated numeric constants per function across reachable
  blocks. Keep exact scalar types and bits in the existing ZX01 encoding.

- Use the runtime’s shared numeric input counts for call checks and
  inferred signatures instead of separate Math selector ranges.

- Align the standalone compiler with SDK `1fce76fc`, including base-4 and
  base-32 integer parsing and checked ZX01 optional parameter masks.

- Preserve optional parameter bits through ZX01 export and re-export. Report
  optional indices above 31 while allowing wider signatures with valid masks.

- Share identical ZX01 resource payloads across MIME types while preserving
  each resource record and its original data.

- Select fiber and context sources through SDK mounts for Lua builds. Keep
  runtime sources out of the provider’s compiler dependency list.

- Resolve transitive bare pins against clean linked checkouts at the exact
  commit and recheck those pins before building.

- Preserve typed Object static methods through constructor and method aliases.

- Package the Java frontend as an independently built parser archive against the
  consuming compiler headers; link it in standalone builds and verify saved Java
  images against JDK21 while retaining guest numeric sources and SDK tools.

- Pin the runtime and standalone wire checker that agree on the retired
  Object builtin slots in both ZX01 revisions.

- Link Object methods through ziran/javascript/object and preserve live
  property reads in JS and TS. Add non-constructible bound C callbacks.
- Link ECMAScript Math through its explicit compatibility module, preserving
  typed calls, shadowing and shared identities across package and cyclic imports.
  Retain script execution dependencies and descriptors when packaging websites.
- Pin the published JavaScript adapter and matching runtime/specification pair.
  Consume the specification's flat headers and require every compiler header.
  Exercise the Math adapter and its type boundary in standalone saved-image checks.

- Organize compiler stages into core, frontends, semantics, codegen, driver and
  tools; share one ordered source manifest and own the cache-retention helper.
- Separate allocation from diagnostics without changing their implementation.

- Extract compiler history from the SDK's `src/compiler` subtree, with a pinned
  SDK dependency and independent headless build and saved-image verification.
