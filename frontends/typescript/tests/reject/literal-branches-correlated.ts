let entry = [{ key: 1, size: 1 }, { key: "text" }, {}][0];
entry = { key: "text", size: 1 };
entry = { key: 1 };

declare function collect<T>(...items: T[]): T;

declare const fixed: { key: 1 };
collect({ key: 2 }, fixed);
collect(fixed, { key: 2 });
declare const pair: { key: 1; size: 2 };
collect({ key: 2 }, pair);
collect(pair, { key: 2 });
