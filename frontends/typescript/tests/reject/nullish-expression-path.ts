declare function read(): { item?: string };

const record = read();
record.item.length;
read().item.length;
"foo".match(/(?<bar>foo)/)!.groups.foo;
