export {};
declare global {
  interface SymbolConstructor {
    readonly event: symbol;
    readonly other: symbol;
  }
}
const key: typeof Symbol.event = Symbol.event;
type Action = { [Symbol.event]: () => number };
const missing: Action = {};
declare const action: Action;
action[Symbol.other]();
const bad: Action = { [key]: () => "wrong" };
