// TS2322
interface Factory {
  new (n: number): { id: number };
  new (s: string): { id: string };
}

declare const value: InstanceType<Factory>;
const id: number = value.id;
