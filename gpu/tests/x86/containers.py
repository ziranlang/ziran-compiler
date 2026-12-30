"""Containers, classes, generators and exceptions."""


class Account:
    total = 0

    def __init__(self, name, balance=0):
        self.name = name
        self.balance = balance
        Account.total += 1

    def deposit(self, amount):
        if amount <= 0:
            raise ValueError(f"bad amount {amount}")
        self.balance += amount
        return self

    def __eq__(self, other):
        return self.balance == other.balance

    def __lt__(self, other):
        return self.balance < other.balance

    def __repr__(self):
        return f"{self.name}:{self.balance}"


class Savings(Account):
    def __init__(self, name, balance, rate):
        super().__init__(name, balance)
        self.rate = rate

    def deposit(self, amount):
        return super().deposit(amount * (1 + self.rate))


accounts = [Account("a", 5), Savings("b", 10, 0.5), Account("c", 1)]
for step in range(300):
    for account in accounts:
        account.deposit(step % 7 + 1)
print(sorted(accounts), Account.total, accounts[0] == accounts[2])


def primes():
    found = []
    number = 2
    while True:
        if all(number % other for other in found):
            found.append(number)
            yield number
        number += 1


series = primes()
print([next(series) for _ in range(40)])
words = {}
for index in range(4000):
    words.setdefault("w" + str(index % 97), []).append((index, str(index)))
print(len(words), sum(len(text) for pairs in words.values() for _, text in pairs))
print(2 ** 100, -7 // 2, -7 % 3, 7.5 // 2, 1 < 2 < 3, 3 in [1, 2, 3], "a" * 3, [1, 2] + [3], not [])


def recurse(depth):
    try:
        return recurse(depth - 1) if depth else 1 // depth
    finally:
        words["last"] = depth


for call in (lambda: recurse(20), lambda: accounts[0].deposit(-1), lambda: [][1], lambda: {}["k"], lambda: "a" + 1,
             lambda: None.x):
    try:
        call()
    except Exception as error:
        print(type(error).__name__, error)
print(words["last"])
values = [1, 2, 3, 4]
values[1:3] = [9]
first, *rest = values
print(first, rest, values[::-1], {n: n * n for n in range(4)}, {3, 1, 2} & {1, 2})
raise RuntimeError("the end")
