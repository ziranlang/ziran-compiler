declare function keep<const T>(arg: T): T;

const item = keep({ nested: { kind: "label" }, count: 3 });
item.count = 3;
item.nested.kind = "label";
const wrong: 4 = item.count;
