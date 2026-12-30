# JVM lookup tables

Keep `src/compiler/shared/jvm/tables.bin` under the SDK root when distributing
native or portable compilers. Java and Kotlin link `jvm.c` independently of each other.
Stage `calendar.c` here for applications using calendar conversions.
The first lookup in a compilation opens the file. The source arena keeps its
strings valid until cleanup. A missing file, a different version or a failed
integrity check stops compilation.

From the SDK root, run `python3 -B src/compiler/shared/jvm/generate.py --check`
with the pinned Android 37.0 SDK and OpenJDK 21. Omit `--check` to regenerate
both the data and `version.h`. The coverage readers supply class inventories,
including inheritance and visibility. Rebuild both compilers when the digest
changes. Run `python3 -B src/compiler/tools/test_jvm_tables.py COMPILER.zx`
on Linux with `strace`, the native driver and the runner built.

The eight bytes `ZJVM0002` precede 64 lowercase hexadecimal SHA-256 digits.
The digest covers the rest of the file and must match the compiled pin.
A little-endian 32-bit count precedes that many little-endian 32-bit absolute
offsets in key order. Each constant record holds NUL-terminated ASCII fields for
`owner#field`, optional `@package`, declared type and escaped literal. A
lower bound on `owner#` also locates all fields for a static wildcard import.

Type keys begin with `!A` for Android platform types, `!B` for Android's
`java.*` profile and `!J` for the JDK. Their values are the binary name and
decimal modifiers. Enum keys begin with `!E` for Android or `!F` for the JDK.
Their comma-separated values preserve declaration order. None of these tags
can begin a Java identifier.

Callback contracts (`!C`) hold members, a type symbol and a class flag,
then a list of dependency names and a list of overloads. Each overload has
four fields for name, result, arity and parameter signature. An empty name
terminates each list. `!R` holds opaque reference types and `!M` holds enum
markers used in callback signatures.
