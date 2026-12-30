"""Random C programs that print what their macros expand to, for test_c_for_linux.py."""
import random
import re
import subprocess

HEAD = """#include <stdio.h>
#define TEXT_(...) #__VA_ARGS__
#define TEXT(...) TEXT_(__VA_ARGS__)
"""
# Where an empty argument leaves a blank differs in a few cases, so it is not printed.
MAIN = """static void show(const char *text) {
  for (; *text; text++) if (*text != ' ') putchar(*text);
  putchar('\\n');
}
int main(void) {
"""
WORDS = ["a", "b", "x1", "7", "0x1f", "inline", "int", '"q\\n"', "'c'", "+", "-", ".", "[2]", "(3)", "M9", "_"]


class RandomMacros:
    def __init__(self, seed):
        self.random = random.Random(seed)
        self.names = [f"M{k}" for k in range(self.random.randrange(3, 9))]
        self.lines = [self.definition(name) for name in self.names]

    def blank(self):
        return self.random.choice(["", " ", "", "  ", "/**/"])

    def pick(self, *choices):
        return self.random.choice(choices)

    def body(self, parameters, variadic):
        kind = self.random.randrange(20)
        blank = self.blank()
        if parameters and kind < 7:
            return self.pick(*parameters)
        if parameters and kind < 10:
            return f"#{blank}{self.pick(*parameters)}"
        if parameters and kind < 13:
            more = f" ## {self.pick(*parameters)}" if self.random.random() < 0.3 else ""
            return f"{self.pick(*parameters)}{blank}##{self.blank()}{self.pick(*parameters, 'b', '1', 'x')}{more}"
        if variadic and kind < 16:
            return self.pick("__VA_ARGS__", "#__VA_ARGS__", "(x, ##__VA_ARGS__)", "[__VA_ARGS__]")
        if kind < 18:
            name = f"M{self.random.randrange(8)}"
            return name + self.pick("", "", "()", "(1)", "(a,b)", f"({self.pick(*parameters, '1')})")
        return self.pick(*WORDS)

    def definition(self, name):
        plain = self.random.random() < 0.25
        parameters = [] if plain else ["p", "q", "inline"][:self.random.randrange(4)]
        variadic = not plain and self.random.random() < 0.35
        shown = "" if plain else f"({', '.join(parameters + ['...'] * variadic)})"
        body = " ".join(self.body(parameters, variadic) for _ in range(self.random.randrange(5)))
        return f"#define {name}{shown} {body}"

    def argument(self, depth):
        kind = self.random.randrange(8)
        if not kind:
            return ""
        if kind < 5 or not depth:
            text = self.pick("a", "b", "7", "x", "M9")
        elif kind < 7:
            text = self.use(depth - 1)
        else:
            text = f"{self.pick(*WORDS)} {self.pick(*WORDS)}"
        return self.blank() + text + self.blank()

    def use(self, depth=2):
        given = ",".join(self.argument(depth) for _ in range(self.random.randrange(1, 4)))
        call = f"{self.blank()}({given})" if self.random.random() < 0.85 else ""
        return self.pick(*self.names) + call + self.pick("", "(1)", "(a,b)", " x", ".y")

    def text(self):
        """The program, with only those uses that GCC accepts."""
        lines = HEAD.split("\n")[:-1] + self.lines + MAIN.split("\n")[:-1]
        uses = [f"show(TEXT({self.use()}));" for _ in range(14)]
        checked = subprocess.run(["cc", "-w", "-std=gnu11", "-fsyntax-only", "-fmax-errors=0", "-x", "c", "-"],
                                 input="\n".join([*lines, *uses, "}"]), text=True, capture_output=True)
        wrong = {int(line) - len(lines) for line in re.findall(r"<stdin>:(\d+):\d+: ", checked.stderr)}
        return "\n".join([*lines, *(use for k, use in enumerate(uses, 1) if k not in wrong), "return 0;", "}", ""])
