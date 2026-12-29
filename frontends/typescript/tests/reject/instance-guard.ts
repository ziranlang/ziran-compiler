interface Entry<T> {
  value: T;
}

declare const EntryCtor: { new <T>(): Entry<T> };

function update(item: Entry<number> | string) {
  if (item instanceof EntryCtor) {
    item.value = "invalid";
    item.missing;
  }
}

declare const Factory: {
  new (key: string): { common: string; open(): void };
  new (key: number): { common: string; close(): void };
};

function useFactory(item: any) {
  if (item instanceof Factory) {
    item.common;
    if (item.open) {
      item.open();
    }
  }
}

function impossible(value: { global: string }) {
  if (value instanceof RegExp) {
    value.global;
  }
}

declare const Brand: {
  prototype: { id: number };
  new (): { id: number };
  [Symbol.hasInstance](value: unknown): value is { title: string };
};

function readBrand(value: any) {
  if (value instanceof Brand) {
    value.id;
  }
}
