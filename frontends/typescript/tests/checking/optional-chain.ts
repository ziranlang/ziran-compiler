interface Player {
  play(): Player;
  stop(done: () => void): Player;
  length: number;
  tags?: string[];
}

export function replay(players: Map<string, Player>) {
  const player = players.get("a");
  player?.stop(() => player.play()).stop(() => player.play());
}

export function last(items?: string[]) {
  return items?.includes("a", items.length - 1) ? items?.[items.length - 1] : "";
}

export function tagged(player: Player | undefined) {
  return player?.tags?.map((tag) => tag.length + player.length);
}

export const FIRST = 0,
  NAME = "name";

export const labels: Record<0 | "name", string> = { [FIRST]: "a", [NAME]: "b" };
