import type * as shapes from "./type-namespace-shapes";
import * as real from "./type-namespace-shapes";

const point: shapes.Point = { x: 1, y: 2 };

function pick<T>(list: shapes.List<T>): T {
  return list.items[0];
}

export const total: number = real.sum(point) + pick<number>({ items: [3] });
