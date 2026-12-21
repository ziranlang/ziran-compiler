// TS2322
class Store {
  private cache = new Map<string, { count: number }>();
  save(): void {
    this.cache.set("id", { count: "wrong" });
  }
}
