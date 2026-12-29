class Container {
  static readonly outside = "field";
  static nested = class Inner {
    static [this.inside] = 1;
    [this.outside] = 2;
    [this.missing] = 3;
    static readonly inside = "inner";
  };
}
