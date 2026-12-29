type Rename<T> = { [P in keyof T & string as `get${Capitalize<P>}`]: T[P] };
const renamed: Rename<{ name: string }> = { getName: "value" };
type Tree<T> = { [P in keyof T]: Tree<T[P]> };

function accept<T>(x: Partial<T>, y: Readonly<T>) {
  const a: {} = x;
  const b: { [s: string]: any } = y;
}
