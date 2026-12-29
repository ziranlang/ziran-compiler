declare function sequence<A extends unknown[]>(...args: A): A;

const values = sequence(3, "yes", true);
const text: string = values[0];
const flag: boolean = values[1];
values[3];
