class WithKey {
  #key = 1;
  matches(value: object) {
    return #key in value;
  }
}
const wrap = async (f = (n: number) => n): Promise<number> => f(1);
