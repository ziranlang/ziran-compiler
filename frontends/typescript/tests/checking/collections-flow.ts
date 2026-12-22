import { fail } from "./fail";

interface Cache {
  id: string;
  count: number;
}

class Tokenizer {
  private vocabulary = new Map<string, number>();
  private caches = new Map<string, Cache>();
  rank(word: string): number {
    const rank = this.vocabulary.get(word);
    if (rank !== undefined && rank < 10) {
      return rank;
    }
    return this.vocabulary.get(word) ?? 42;
  }
  save(cache: Cache): void {
    this.caches.set(cache.id, cache);
  }
}

function object(value: unknown): value is Record<string, unknown> {
  return !!value && typeof value === "object" && !Array.isArray(value);
}

export function verify(value: Cache | null, input: unknown): number {
  if (!value) {
    fail("missing");
  }
  const read = (): number => value.count;
  if (object(input) && typeof input.count === "number") {
    return input.count;
  }
  return read();
}

export function nested(id: string): void {
  const groups = new Map<string, Map<string, Cache>>();
  let group = groups.get(id);
  if (!group) {
    group = new Map();
    groups.set(id, group);
  }
  group.set(id, { id, count: 1 });
  for (const entries of groups.values()) {
    entries.forEach((cache) => {
      const count: number = cache.count;
    });
  }
  const tokenizer = new Tokenizer();
  tokenizer.save({ id, count: tokenizer.rank(id) });
}

/* An earlier write does not limit what an untyped element accepts. */
export function rewrite(value: any): void {
  value[0] = "first";
  value[0] = "second";
}
