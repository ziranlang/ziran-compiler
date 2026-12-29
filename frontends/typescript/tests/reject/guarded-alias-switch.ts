// TS2366
function choose(x: 1 | 2 | undefined): number {
  switch (x ?? 1) {
    case 1:
      return 1;
  }
}
