let index: 0 | 1 = 0;
let item: 0 | 1 | 9;
[{ [(index = 1)]: item } = [9, index] as const] = [];
const wrong: 1 = item;
