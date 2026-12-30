# Java frontend source package

The Java host parser builds independently into `libziran-java.a` and exports:

```c
extern const Language java_language; /* core/language.h */
```

Use this compiler checkout and its pinned SDK dependencies, with Git, Python
3.12+, Make, a GNU11 C compiler, `ar` and `nm` available:

```sh
make -C frontends/java SDK=/absolute/path/to/ziran JOBS=1
make -C frontends/java check SDK=/absolute/path/to/ziran JOBS=1
python3 frontends/java/package.py --sdk /absolute/path/to/ziran --jobs 1 --committed
```

The compiler pins this package as a submodule. Its shared AST, arena, lexer and
expression-parser interfaces come from the same selected compiler sources.
There is no stable binary ABI for `Frontend`, `Source` or `Node`: build the
archive against the headers used by its consumer. `frontend.mk` records actual
header dependencies and rebuilds when those headers change. The independent
builder verifies the public export, records imports and source/header hashes,
and checks that editing a shared header invalidates the archive.

The root standalone compiler links this archive and excludes `java/parser.c`
from its direct compilation inputs. The production source manifest retains
that unit for existing SDK and Windows source builds. SDK consumers can include
`frontend.mk`, remove `src/compiler/frontends/java/parser.c` from their direct
compiler units, and link `$(JAVA_FRONTEND_ARCHIVE)` after their compiler objects.
Use the consumer's shared headers and compiler flags. Link `shared/jvm/jvm.c` and stage
`frontends/java/numeric.c` and `shared/jvm/calendar.c`. Calendar conversions also need the SDK's
`modules/time/gregorian.h` at its standard path.

`numeric.c` is compiled into application images for Java float rounding,
NaN/saturating casts and low-word integer multiplication. `calendar.c` provides
Gregorian month lengths and conversions between dates and epoch days. Both
sources are excluded from the host parser archive. Android metadata and SDK tooling remain in this source
package; packaging does not remove their dependencies or claim complete Java
coverage or language-neutral execution.

`check` builds the actual archive-linked standalone compiler, headless saved-image
consumer and independent specification validator. The Java fixture checks class
calls, float rounding, saturating casts with one evaluation, NaN conversion,
integer multiplication and lexical `Math` shadowing against JDK21. It validates
and executes the saved image, checking the emitted numeric body names. Existing
TypeScript, Lua compiler bridge, Object and Math checks also run. Results and
final artifacts are recorded in the compiler's root `build/`.

To check the actual SDK command driver separately:

```sh
python3 frontends/java/tests/check.py --sdk /absolute/path/to/ziran \
  --validator /absolute/path/to/compiler/build/zx01-check
```

Archive-only outputs and SDK-driver receipts live in `frontends/java/build/`.
Temporary source and object staging lives outside source and is removed after
use. `--committed` selects this repository's HEAD and its committed SDK lock;
normal builds select working compiler sources. No dependency is fetched and no
remote or repository is created.
