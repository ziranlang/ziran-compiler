declare const names: string[];

declare function append(...args: [...string[], number, boolean]): void;

append(...names, "extra", 2, true);
append(...names, ...names, 2, true);
declare const complete: [...string[], number, boolean];
append(...complete);

function send<T extends unknown[]>(args: T, sink: (...args: T) => void) {
  sink(...args);
}

function sendTagged<T extends unknown[]>(
  args: T,
  sink: (tag: string, ...args: T) => void
) {
  sink("tag", ...args);
}
