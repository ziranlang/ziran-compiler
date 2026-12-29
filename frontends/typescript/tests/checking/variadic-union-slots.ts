type Frame<T extends unknown[]> = [string, ...T, number];
type Packet = Frame<[boolean] | [string, string]>;
const short: Packet = ["id", true, 1];
const long: Packet = ["id", "a", "b", 1];
declare const impossible: Frame<never>;
const empty: never = impossible;
type Joined<T extends unknown[], U extends unknown[]> = [...T, ...U];
const both: Joined<[] | [boolean], [number] | [string]> = [true, 1];
