type Slots = [code: number, name: string, retry?: boolean];

declare function submit<T extends unknown[]>(id: string, ...values: T): T;

const record1 = submit<Slots>("id", 1, "a");
const record2 = submit<Slots>("id", 2, "b", false);
const entry: string = record2[1];
