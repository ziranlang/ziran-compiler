type FilterKeys<T extends string> = {
  [K in T as K extends `_${string}` ? K : never]: K;
};

function filterKeys<T extends string>(obj: FilterKeys<T>, key: keyof FilterKeys<T>) {
  const s: `_${string}` = obj[key];
  const original: T = obj[key];
}

type Numeric<T> = {
  [K in keyof T as T[K] extends number ? K : never]: { min: number };
};

function validateEntries<T extends object>(obj: T, bounds: Numeric<T>) {
  for (const [key, value] of Object.entries(obj)) {
    const bound = bounds[key as keyof Numeric<T>];
    if (bound.min > value) {
      return false;
    }
  }
  return true;
}

type Renamed<K extends string> = { [P in K as `get${P}`]: P };
const known: Renamed<"Id"> = { getId: "Id" };
const id: "Id" = known.getId;

function indexed<T extends Record<string, number>>(obj: T) {
  for (const value of Object.values(obj)) {
    value.toFixed();
  }
}

type NumericValues<T> = T[keyof Numeric<T>];
