const point = { x: 1 };
const offset = {
  ...point,
  next() {
    const text: string = this.x;
    return text;
  }
};
