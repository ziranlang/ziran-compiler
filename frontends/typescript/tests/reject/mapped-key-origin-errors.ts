type Renamed<K extends string> = { [P in K as `get${P}`]: P };

function read<K extends string>(obj: Renamed<K>, key: `get${K}`) {
  const original: K = obj[key];
}

type Upper<K extends string> = { [P in K as Uppercase<P>]: { value: P } };

function upper<K extends string>(obj: Upper<K>, key: Uppercase<K>) {
  const original: { value: K } = obj[key];
}

function invalid<K extends string>(obj: Renamed<K>, key: string) {
  return obj[key];
}

type SameName<K extends string> = { [P in K as P]: P };

function unchanged<K extends string>(obj: SameName<K>, key: K) {
  const same: K = obj[key];
}
