type Paths<T> = unknown extends T
  ? never
  : T extends readonly any[]
    ? Keys<T, Extract<keyof T, `${number}`>>
    : T extends object
      ? Keys<T, Extract<keyof T, string>>
      : never;
type Keys<T, K extends string> = K extends keyof T ? K | `${K}.${Paths<T[K]>}` : never;
const data = { rows: [{ label: "a" }, { label: "b" }] } as const;
const nested: Paths<typeof data> = "rows.1.label";

function action<T extends "save" | "load">(key: `on${Capitalize<T>}`) {
  const event: "onSave" | "onLoad" = key;
}

declare function lookup<T, A extends keyof T & string, B extends keyof T[A] & string>(
  obj: T,
  key: `${A}.${B}`
): T[A][B];

declare function lookup<T, A extends keyof T & string>(obj: T, key: A): T[A];

const model = { user: { name: "Ada" } } as const;
const nameValue: "Ada" = lookup(model, "user.name");
const userValue: typeof model.user = lookup(model, "user");
