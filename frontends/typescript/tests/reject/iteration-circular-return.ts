class RecursiveIterator {
  next() {
    return current;
  }
  [Symbol.iterator]() {
    return this;
  }
}
for (var current of new RecursiveIterator()) {
}
