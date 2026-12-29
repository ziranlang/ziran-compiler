let key: 0 | 1 = 1;
const [{ [key]: result } = [9, (key = 0)] as const] = [];
const onlyNine: 9 = result;
