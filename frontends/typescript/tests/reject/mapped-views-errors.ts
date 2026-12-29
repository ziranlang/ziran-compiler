type Clean<T> = { [K in keyof T]-?: NonNullable<T[K]> };

function update<T>(
  clean: Clean<T>,
  required: Required<T>,
  view: Readonly<T>,
  key: keyof T
) {
  clean = required;
  view[key] = required[key];
  var repeated: { [K in keyof T]: T[K] };
  var repeated: { readonly [K in keyof T]: T[K] };
}

type OpenMap<T> = { [K in keyof T]: string };
declare const openMap: OpenMap<any>;
const labels: string[] = openMap;
type Invalid = Record<Date, number>;
