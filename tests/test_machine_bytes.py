#!/usr/bin/env python3
"""Exercise x86 byte memory operands with a separately compiled C99 caller."""

import argparse
from pathlib import Path
import re
import subprocess
import tempfile

FUNCTIONS = """
typedef unsigned char Byte;
typedef signed char Signed;
int less(const Byte *a, const Byte *b) { return *a < *b; }
int greater(const Signed *a, const Signed *b) { return *a > *b; }
int observed(const Byte *a, const volatile Byte *b) { return *a == *b; }
int mixed(const Signed *a, const Byte *b) { return *a == *b; }
int reused(const Byte *a, const Byte *b) {
  int x = *a, y = *b;
  return (x != y) + y;
}
int masked(const Byte *p, unsigned mask) { return (mask & *p) != 0; }
int high(const Signed *p, unsigned mask) { return (mask & *p) != 0; }
int branch(const Byte *a, const Byte *b, long i, volatile int *count) {
  if (a[i] == b[2*i + 1]) (*count)++;
  return *count;
}
"""

CALLER = """
int main(void) {
  Byte a[2], b[4];
  for (int i = 0; i < 256; i++) {
    for (int j = 0; j < 256; j++) {
      a[1] = i;
      b[3] = j;
      Signed x = i, y = j;
      unsigned mask = 0x80000000u | j;
      int n = 5;
      if (observed(a+1, b+3) != (i == j)) return 8;
      if (less(a+1, b+3) != (i < j)) return 1;
      if (greater(&x, &y) != (x > y)) return 2;
      if (mixed(&x, b+3) != (x == j)) return 3;
      if (reused(a+1, b+3) != ((i != j) + j)) return 4;
      if (masked(a+1, mask) != ((i & j) != 0)) return 5;
      if (high(&x, mask) != ((x & mask) != 0)) return 6;
      if (branch(a, b, 1, &n) != 5 + (i == j)) return 7;
    }
  }
  return 0;
}
"""


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--compiler", required=True, type=Path)
    compiler = parser.parse_args().compiler.resolve()
    with tempfile.TemporaryDirectory(prefix="machine-bytes-") as folder:
        root = Path(folder)
        (root / "bytes.c").write_text(FUNCTIONS)
        declarations = re.sub(r"\{[^}]*\}", ";", FUNCTIONS)
        (root / "main.c").write_text(declarations + CALLER)
        subprocess.run([compiler, "cc", "-O2", "-c", "bytes.c", "-o", "bytes.o"], cwd=root, check=True)
        subprocess.run(["cc", "-std=c99", "main.c", "bytes.o", "-o", "check"], cwd=root, check=True)
        subprocess.run([root / "check"], check=True)
        for name in ("less", "greater", "branch", "masked", "observed", "mixed", "reused", "high"):
            op = "test" if name in ("masked", "high") else "cmp"
            code = subprocess.check_output(["objdump", "-Mintel", "-d", "--disassemble=" + name, "bytes.o"],
                                           cwd=root, text=True)
            folded = re.search(rf"\b{op}\s+.*BYTE PTR \[", code)
            if bool(folded) != (name in ("less", "greater", "branch", "masked")):
                raise AssertionError(code)
    print("PASS byte comparisons and masks for all 65536 byte pairs")


if __name__ == "__main__":
    main()
