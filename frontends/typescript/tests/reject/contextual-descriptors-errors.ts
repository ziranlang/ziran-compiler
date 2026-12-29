type Descriptor<T> = { get?(): T; set?(value: T): void };
type Computed<T> = { [K in keyof T]: (() => T[K]) | Descriptor<T[K]> };

declare function computed<D, T>(data: D, members: Computed<T> & ThisType<D>): T;

const result = computed(
  { count: 2 },
  {
    double(): number {
      return this.absent;
    },
    label: {
      get() {
        return "ready";
      },
      set(value: string) {
        this.missing = value;
      }
    }
  }
);
const wrongNumber: string = result.double;
const wrongLabel: number = result.label;
