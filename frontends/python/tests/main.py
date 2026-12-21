# Python frontend package fixture: classes, comprehensions, closures and formatting.
class Counter:
    def __init__(self, start):
        self.value = start

    def add(self, amount):
        self.value += amount
        return self


def scale(factor):
    def apply(value):
        return value * factor
    return apply


triple = scale(3)
squares = [n * n for n in range(6) if n % 2 == 0]
counts = {word: len(word) for word in ("ziran", "zx", "python")}
counter = Counter(4).add(5).add(triple(2))
print("python-frontend", counter.value, squares, sorted(counts.items()))
print(f"{counter.value}|{'-'.join(str(n) for n in squares)}|{sorted(counts, key=lambda word: counts[word])[-1]!r}")
