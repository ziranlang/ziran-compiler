type WrongInput<in T> = { value: T };
type WrongOutput<out T> = { accept: (input: T) => void };
type BadAlias<out T> = T[];
type WrongFunction<out T> = (value: T) => void;

interface Channel<in T> {}

interface Channel<out T> {}

declare let strings: Channel<string>;
declare let values: Channel<unknown>;
strings = values;
values = strings;
type Cycle<out T> = { consume: Sink<Cycle<T[]>> };
type Sink<T> = (value: T) => void;
