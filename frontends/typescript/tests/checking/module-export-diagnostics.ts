export interface Reader {
  count: number;
}

export interface Reader {
  label: string;
}

export default function read(x: Reader) {
  return x.count;
}
