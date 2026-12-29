type Action =
  { kind: "a"; payload: { x: number } } | { kind: "b"; payload: { y: string } };

function action({ kind, payload }: Action) {
  switch (kind) {
    case "a":
      return payload.x;
    case "b":
      return payload.y;
  }
}

type Args = ["a", number] | ["b", string];
const receive: (...args: Args) => void = (kind, data) => {
  if (kind === "a") {
    data.toFixed();
  } else {
    data.toUpperCase();
  }
};
