class Container {
  #item = 1;
  check(value: unknown) {
    return #item in (value as unknown);
  }
}
