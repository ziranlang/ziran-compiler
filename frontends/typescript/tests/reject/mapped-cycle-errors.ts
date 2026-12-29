type Self<T> = { [K in keyof T]: Self<T> };
type Infinite = Self<[boolean]>;
type DefinedKeys<T> = { [K in keyof T]: undefined extends T[K] ? never : K }[keyof T];
type Projected<T> = { [P in DefinedKeys<T>]: T[P] };

interface Ring {
  child: Projected<Ring>;
}
