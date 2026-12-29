// TS2456
type Cycle = { [P in keyof Cycle]: Cycle[P] };
