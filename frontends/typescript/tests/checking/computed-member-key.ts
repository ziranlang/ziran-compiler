export {};
declare global {
  interface SymbolConstructor {
    readonly event: symbol;
  }
}
const key: typeof Symbol.event = Symbol.event;
class Handler {
  [key]() {
    return 1;
  }
}
type Action = { [Symbol.event]: () => number };
const handler: Action = new Handler();
const literal: Action = { [key]: () => 2 };
const n: number = handler[key]() + new Handler()[Symbol.event]();

function task() {}

task["count"] = 2;
const count: number = task.count;
const callback = function () {};
callback["label"] = "ok";
const label: string = callback["label"];
type Callable<T> = T extends globalThis.Function ? true : false;
const callable: Callable<typeof task> = true;
