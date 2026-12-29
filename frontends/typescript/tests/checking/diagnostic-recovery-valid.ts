export const value = 1;
export type Scalar = number;

async function walk(items: number[]): Promise<void> {
  for await (const item of items) {
    item.toFixed();
  }
}
