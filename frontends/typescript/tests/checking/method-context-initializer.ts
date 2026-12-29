interface Receiver {
  count: number;
}

declare const context: ClassMethodDecoratorContext<
  Receiver,
  (this: Receiver) => number
>;
context.addInitializer(function () {
  this.count++;
});
const method: (this: Receiver) => number = context.access.get({ count: 1 });
