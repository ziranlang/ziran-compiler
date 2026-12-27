import { print } from "ziran";

class Access {
  constructor(
    readonly duration = 600000,
    readonly attemptWindow = 60000
  ) {}
  remaining(): number {
    return this.duration - this.attemptWindow;
  }
}
class Defaults {
  constructor(
    public count = 3,
    private label = "ok",
    protected enabled = true
  ) {}
  text(): string {
    return this.label;
  }
  active(): boolean {
    return this.enabled;
  }
}
class Annotated {
  constructor(readonly count: number = 4) {}
}
class Dependent {
  constructor(
    public first = 2,
    readonly second = first + 1
  ) {}
}
class Generic<T> {
  constructor(
    readonly value: T,
    readonly copy = value
  ) {}
}
class Derived extends Defaults {
  value(): number {
    return this.enabled ? this.count : 0;
  }
}

class Folder {
  path: string;
  constructor(parent: Folder | null) {
    const nested = () => {
      return;
    };
    if (nested() !== undefined) throw new Error("nested return");
    if (parent === null) {
      this.path = "root";
      return;
    }
    this.path = parent.path + "/child";
  }
}

export function main() {
  print(new Folder(new Folder(null)).path);
  const access = new Access();
  const explicit = new Access(undefined, 10);
  const defaults = new Defaults();
  const derived = new Derived();
  const annotated: number = new Annotated(undefined).count;
  defaults.count = 4;
  const dependent: number = new Dependent().second;
  const copied: number = new Generic(5).copy;
  print(
    access.remaining(),
    explicit.remaining(),
    defaults.count + 1,
    defaults.text(),
    defaults.active(),
    derived.value(),
    annotated
  );
  print(dependent, copied);
}
