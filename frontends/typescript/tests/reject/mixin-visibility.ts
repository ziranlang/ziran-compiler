class Hidden<T> {
  private key = 1;
  visible = 2;
}
class Other {
  private key = 1;
}
class Open {
  key = 1;
}

function conflict(x: Hidden<string> & Other, y: Open & Hidden<number>) {
  x.key;
  x.visible;
  y.key;
}

function shared(x: Hidden<string> & Hidden<number>) {
  x.key;
  x.visible;
}

class Left {
  constructor(...args: any[]) {}
  private id = 0;
}
class Right {
  constructor(...args: any[]) {}
  id = 0;
}

declare function combine<A, B>(a: A, b: B): A & B;

class Impossible extends combine(Right, Left) {}
