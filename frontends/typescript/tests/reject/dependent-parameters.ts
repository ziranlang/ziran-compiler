type Args = ["a", number] | ["b", string];
const receive: (...args: Args) => void = (kind, data) => {
  if (kind === "a") {
    const wrong: string = data;
  }
};
