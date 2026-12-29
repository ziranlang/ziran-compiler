class Different {
  protected constructor(x: string);
  public constructor(x: number);
  private constructor(x: string | number) {}
}
