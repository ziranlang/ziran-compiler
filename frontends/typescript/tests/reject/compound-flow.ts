let power: number;
power **= 2;
power **= power ** 3;
power += power = 4;
power *= 2;

declare const dynamic: any;
let count: number = 1;
count += dynamic;
count += null;
count += undefined;

let narrowed: string | number = 1;
narrowed += dynamic;
narrowed += "tail";
const text: string = narrowed;
