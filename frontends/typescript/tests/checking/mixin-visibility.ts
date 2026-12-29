class First {
  constructor(...args: any[]) {}
  protected key = 1;
  protected static count = 1;
}
class Second {
  constructor(...args: any[]) {}
  protected key = 2;
  protected static count = 2;
}
class Open {
  constructor(...args: any[]) {}
  key = 3;
  static count = 3;
}

declare function combine<A, B>(a: A, b: B): A & B;

class Both extends combine(First, Second) {
  read(peer: Both) {
    return peer.key + Both.count;
  }
}
class Child extends Both {
  readChild(peer: Child) {
    return peer.key + Both.count;
  }
}
class Mixed extends combine(Open, First) {}

function publicAccess(x: Open & First, y: First & Open, z: Mixed) {
  return x.key + y.key + z.key + Mixed.count;
}

function writable(
  a: First & { readonly key: number },
  b: { readonly key: number } & First
) {
  a.key = 1;
  b.key = 2;
}
