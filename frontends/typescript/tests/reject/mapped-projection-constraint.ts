type MapWith<T, U extends number> = { [P in keyof T]: U };
type Wrong = MapWith<string, boolean>;
