export interface Point {
  x: number;
  y: number;
}

export type List<T> = { items: T[] };

export function sum(point: Point): number {
  return point.x + point.y;
}
