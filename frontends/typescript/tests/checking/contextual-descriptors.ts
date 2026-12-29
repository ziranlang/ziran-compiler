type Descriptor<T> = { get?(): T; set?(value: T): void };
type Computed<T> = { [K in keyof T]: (() => T[K]) | Descriptor<T[K]> };

declare function computed<D, T>(data: D, members: Computed<T> & ThisType<D>): T;

const result = computed(
  { count: 2 },
  {
    double(): number {
      return this.count * 2;
    },
    label: {
      get() {
        return "ready";
      },
      set(value: string) {
        this.count = value.length;
      }
    }
  }
);
const doubleValue: number = result.double;
const labelValue: string = result.label;

declare function propertyOf<T, V>(
  source: T,
  descriptor: Descriptor<V> & ThisType<T>
): V;

const size = propertyOf(
  { width: 2 },
  {
    get() {
      return this.width;
    },
    set(value: number) {
      this.width = value;
    }
  }
);
const larger: number = size + 1;

interface Action<T> {
  kind: "action";
  (value: T, update: (next: T) => void): void;
}

declare function action<T>(): Action<T>;

type State = { active: boolean };
const setup: { start?: Action<State> } = { start: action() };
