declare function tuple<T extends unknown[]>(items: [...T]): T;

const values = tuple([42, "name"]);
values[0].toUpperCase();
values[1].toFixed();
