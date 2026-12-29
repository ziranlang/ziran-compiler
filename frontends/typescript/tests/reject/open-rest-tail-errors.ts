declare const names: string[];

declare function append(...args: [...string[], number, boolean]): void;

append(...names, 2, 1);
append(...names, "extra", "bad", true);
append(...names, 2);

function lists<T extends string[]>(args: T, sink: (...args: T[]) => void) {
  sink(...args);
}
