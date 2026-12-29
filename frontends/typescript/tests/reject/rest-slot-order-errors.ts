type Slots = [code: number, name: string, retry?: boolean];

declare function submit<T extends unknown[]>(id: string, ...values: T): T;

submit<Slots>("id", 1, false);
submit<Slots>("id", 2, "b", "wrong");
