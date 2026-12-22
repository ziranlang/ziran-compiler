# Changelog

## [Unreleased]

- JSX components in apps that import `AppRegistry` keep their own hooks and see their real parent context.
- C modules can name public types `Namespace.Member` or `default` and declare Promise results.
- A sound, image or font that a `*.d.ts` file declares as a number is imported as a number, as in React Native.
- TypeScript narrows inside optional calls and matches computed constant keys to properties.
- Python and Java programs can open a window with `zx_view`, as C programs do.
- `return`, `break` and `continue` work inside `finally` in TypeScript and Java too.
- Native apps are smaller: large functions compile in far fewer pieces.
- Editor previews of Lua programs no longer reuse the page engine of another program.
- Python `map`, `zip`, `enumerate`, `pow` and `round` follow CPython for every argument.
- Python `math.log` takes a base, and `math` reports domain and range errors.
- Python folds simple numeric and string calls and links direct C callbacks without unused helpers.
- Run Lua programs from any project without naming `ziran/host`.
- Hello World compiles to the same 172-byte image in every source language.
- C views build elements, signals and bindings directly with `zx_element`, `zx_signal` and `zx_binding`, like JSX.
- C re-exports link only the members a program reads.
- C string literals passed as values no longer copy their bytes into memory at startup.
- Images carry only the Lua, JavaScript and console functions a program uses.
- Direct Lua calls, constant reads and short functions run faster in native code.
- Small captured Lua functions, their loops and string calls run without a frame.
- Linked packages supply Android services through relative and symlinked links.
- A package checkout finds the packages its dependencies import.
- Lua gains `debug`, `xpcall`, `package` and fiber support through its module.
- String and array lengths, comparisons and type checks compile to direct native reads.
- Linux app builds reuse unchanged modules and spread work across build workers.
- Large functions are split before native compilation, which shortens ARMv7 builds.
- C modules get neutral string, item, fiber, collector and reflection operations.
- Joining a non-string in a C module is an error instead of a JavaScript conversion.
- Overloads, generics, tuples, Promise results and optional parameters survive in images.
- TypeScript infers nested Map types and stops control flow after never-returning calls.
- TypeScript accepts several different writes to one element of an untyped value.
- Regular expressions and JSX text parse correctly in nested expressions.
- C99 static data initializes in declaration order before deferred expressions.
- C programs carry only the formatting code, static data and console writers they use.
- The C99, Java, Lua, Python and TypeScript frontends build as separate packages.
- Identical resources in an image are stored once.
- Cache cleanup no longer blocks running builds.
