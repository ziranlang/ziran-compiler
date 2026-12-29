interface Receiver {
  count: number;
}

declare const context: ClassMethodDecoratorContext<
  Receiver,
  (this: Receiver) => number
>;
context.addInitializer(function () {
  this.missing;
});
const text: string = context.access.get({ count: 1 });
