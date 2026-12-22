declare const loose: any;
declare const holder: { on: any };

/* Whatever is done with an untyped value gives an untyped value. */
export async function untyped(): Promise<number> {
  const called = holder.on("a", () => false);
  called.remove();
  const made = new holder.on("a");
  made.first.second();
  holder.on.member.call();
  holder.on["key"].call();
  holder.on[0].call();
  const awaited = await holder.on("a");
  awaited.done();
  const [first, second = loose] = holder.on("a");
  first.call(second.name);
  const { part, ...others } = holder.on("a");
  part.call(others.name);
  const list = [...holder.on("a")];
  list[0].call();
  const copy = { ...holder.on("a") };
  copy.call();
  const more = { own: 1, ...loose };
  more.call(more.own);
  const maybe = loose?.member?.(1);
  maybe.call();
  const deep = loose.member?.inner;
  deep.call();
  for (const item of loose) {
    item.call();
  }
  const text: string = loose.name;
  return text.length + loose.count;
}
