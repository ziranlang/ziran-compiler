function keys<T extends string[]>(a: keyof [number, ...T], b: keyof (readonly [...T])) {
  a = "1";
  b = "push";
}

type Missing = [boolean][1];
