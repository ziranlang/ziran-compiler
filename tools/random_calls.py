"""Random C functions with every kind of parameter and result, for test_foreign_objects.py.

One file has the functions and the other calls them. Each function notes all parts of its
parameters, and main all parts of the result, so that a line of the output names the
function that got something else than it was given.
"""

import random

INTEGERS = {"_Bool": 1, "signed char": 7, "unsigned char": 8, "short": 15, "unsigned short": 16, "int": 31,
            "unsigned": 32, "long": 63, "unsigned long": 64}
SCALARS = [*INTEGERS, "int", "long", "float", "float", "double", "double"]
# What `...` leaves as it is.
PROMOTED = ["int", "unsigned", "long", "unsigned long", "double", "double"]


class RandomCalls:
    def __init__(self, seed, functions=80, structs=24):
        self.random = random.Random(seed)
        self.structs = [self.struct() for _ in range(structs)]
        self.head = """#include <stdarg.h>
#include <stdio.h>
#define NOTE(x) (total = (total ^ (unsigned long)(long)((x) * 4)) * 0x100000001b3ul + (total >> 29))
extern unsigned long total;
""" + "".join(f"struct s{k} {{ {' '.join(f'{kind} {name}{size};' for kind, name, size in fields)} }};\n"
              for k, fields in enumerate(self.structs))
        made = [self.function(number) for number in range(functions)]
        self.head += "".join(head + ";\n" for head, _, _ in made)
        self.callee = self.head + "unsigned long total;\n" + "".join(f"{head} {{\n{body}}}\n" for head, body, _ in made)
        self.caller = self.head + "int main(void) {\n" + "".join(call for _, _, call in made) + "  return 0;\n}\n"

    def struct(self):
        """Its fields. Most are small enough for registers."""
        fields = []
        few = self.random.choice([1, 1, 2, 2, 2, 3, 4, 6])
        kinds = self.random.choice([SCALARS, SCALARS, ["float"], ["double"], ["float", "int"], ["double", "long"]])
        for k in range(few):
            size = self.random.choice(["", "", "", "", "[2]", "[3]"])
            fields.append((self.random.choice(kinds), f"m{k}", size))
        return fields

    def type(self, scalars=SCALARS):
        if self.random.randrange(3) == 0:
            return f"struct s{self.random.randrange(len(self.structs))}"
        return self.random.choice(scalars)

    def parts(self, kind, name):
        """The scalars in a value and their types."""
        if not kind.startswith("struct"):
            return [(kind, name)]
        return [(field, f"{name}.{member}{place}") for field, member, size in self.structs[int(kind[8:])]
                for place in ([f"[{i}]" for i in range(int(size[1]))] if size else [""])]

    def number(self, kind):
        if kind not in INTEGERS:
            return f"{self.random.randrange(-4000, 4000) / 4}{'f' if kind == 'float' else ''}"
        bits = INTEGERS[kind]
        value = self.random.choice([0, 1, 5, 2 ** bits - 1, self.random.getrandbits(bits)])
        if not kind.startswith("unsigned") and kind != "_Bool" and self.random.randrange(2):
            value = -value
        return f"({kind}){value}{'ul' if bits == 64 else 'l'}"

    def constant(self, kind):
        values = ", ".join(self.number(part) for part, _ in self.parts(kind, "x"))
        return f"({kind}){{{values}}}" if kind.startswith("struct") else values

    def function(self, number):
        count = self.random.choice([1, 2, 3, 5, 8, 10, 12, 14])
        # Some have mostly numbers of one class, so that its registers run out.
        scalars = self.random.choice([SCALARS, SCALARS, ["long", "int", "long", "double"],
                                      ["double", "float", "double", "int"]])
        kinds = [self.type(scalars) for _ in range(count)]
        result = self.random.choice(["void", self.type(), self.type()])
        named = count
        if self.random.randrange(4) == 0:
            named = self.random.randrange(1, count + 1)
            kinds[named:] = [self.type(PROMOTED) for _ in kinds[named:]]
        is_open = named < count
        parameters = ", ".join(f"{kind} p{k}" for k, kind in enumerate(kinds[:named])) + (", ..." if is_open else "")
        body = f"  total = {number};\n"
        if is_open:
            body += f"  va_list list;\n  va_start(list, p{named - 1});\n"
        # In another order than they come, but `...` has only one.
        order = list(range(named))
        self.random.shuffle(order)
        for k in order:
            body += "".join(f"  NOTE({part});\n" for _, part in self.parts(kinds[k], f"p{k}"))
        for k in range(named, count):
            body += f"  {kinds[k]} p{k} = va_arg(list, {kinds[k]});\n"
            body += "".join(f"  NOTE({part});\n" for _, part in self.parts(kinds[k], f"p{k}"))
        if is_open:
            body += "  va_end(list);\n"
        call = f"f{number}({', '.join(self.constant(kind) for kind in kinds)});\n"
        if result != "void":
            body += f"  {result} r;\n"
            for k, (kind, part) in enumerate(self.parts(result, "r")):
                body += f"  {part} = ({kind})(long)(total >> {k});\n" if kind in INTEGERS else \
                    f"  {part} = (int)(total >> {k} & 4095) / ({kind})4;\n"
            body += "  return r;\n"
            call = f"{result} r = {call}" + "".join(f"    NOTE({part});\n" for _, part in self.parts(result, "r"))
        through = self.random.randrange(4) == 0
        if through:
            call = call.replace(f"f{number}(", "through(", 1)
            pointer = f"{result} (*volatile through)({parameters}) = f{number};\n    "
        call = f"  {{\n    {pointer if through else ''}{call}    printf(\"f{number} %lx\\n\", total);\n  }}\n"
        return f"{result} f{number}({parameters})", body, call
