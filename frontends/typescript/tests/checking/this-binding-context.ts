class Entry {
  item: { value: number };
  detail?: { name: string };
  constructor(flag: boolean) {
    let value: typeof this.item.value = 1;
    if (flag) {
      this.item = { value };
    } else {
      this.item = { value: 2 };
    }
    this.item.value;
  }
  read(this: Entry) {
    var instance = this;
    var instance!: Entry;
    if (this.detail) {
      const name: typeof this.detail.name = this.detail.name;
      return name;
    }
    return "";
  }
  inspect() {
    if (this instanceof SpecialEntry) {
      const narrowed: typeof this = this;
      narrowed.extra();
    }
  }
}
class SpecialEntry extends Entry {
  extra() {}
}
Entry.prototype.inspect ??= function () {
  this.item.value;
};
