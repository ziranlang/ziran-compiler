// TS2416
class Invalid extends Iterator<string> {
  next() {
    return { done: true, value: undefined };
  }
}
