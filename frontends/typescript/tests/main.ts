// TypeScript frontend package fixture: generics, classes, unions and narrowing.
import { print } from "ziran";

interface Shape {
  kind: "square" | "rectangle";
  width: number;
  height?: number;
}

class Stack<T> {
  private items: T[] = [];
  push(item: T): this {
    this.items.push(item);
    return this;
  }
  get size(): number {
    return this.items.length;
  }
}

function area(shape: Shape): number {
  switch (shape.kind) {
    case "square":
      return shape.width * shape.width;
    case "rectangle":
      return shape.width * (shape.height ?? 1);
  }
}

export function main() {
  const shapes: Shape[] = [
    { kind: "square", width: 3 },
    { kind: "rectangle", width: 4, height: 5 }
  ];
  const stack = new Stack<number>().push(1).push(2);
  const total = shapes.map(area).reduce((sum, value) => sum + value, 0);
  print(
    "typescript-frontend",
    total,
    stack.size,
    `${shapes[1].kind}:${area(shapes[1])}`
  );
}
