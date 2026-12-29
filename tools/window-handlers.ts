import { print } from "ziran";

const seen: string[] = [];

function bind() {
  const window = "local";
  onclick = (event: Event) => seen.push(window + event.type);
}

bind();
window.dispatchEvent(new Event("click"));
print(window.onclick === globalThis.onclick, seen.join());
{
  const onclick = 42;
  print(onclick, typeof window.onclick);
}
globalThis.onclick = null;
window.dispatchEvent(new Event("click"));
print(onclick === null, seen.length);
