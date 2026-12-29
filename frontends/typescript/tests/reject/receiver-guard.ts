// TS2322
class Base {
  isLeft(): this is Left {
    return this instanceof Left;
  }
  isRight(): this is Right {
    return this instanceof Right;
  }
}
class Left extends Base {
  left() {}
}
class Right extends Base {
  right() {}
}
const base: Base = new Left();
base.isLeft = base.isRight;
