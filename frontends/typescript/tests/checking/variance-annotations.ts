type Source<out T> = () => T;
type Sink<in T> = (input: T) => void;
type Both<in out T> = { value: T };
declare const text: Source<string>;
declare const logValue: Sink<unknown>;
const read: Source<unknown> = text;
const logString: Sink<string> = logValue;

interface Tree<out T> {
  child: Leaf<T> | null;
}

interface Leaf<T> extends Tree<T> {
  value: T;
}

const root: Tree<string> = { child: { value: "leaf", child: null } };
class Names {
  in = 0;
  out = 0;
}
type Identity<out> = out;
