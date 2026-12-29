enum Direction {
  Up,
  Down
}
const up = Direction.Up as const;
const down = Direction["Down"] as const;
const label = `direction-${up}` as const;
const negative = -1n as const;
const positive = +1 as const;
const fields = {
  get value() {
    return 1;
  }
} as const;
