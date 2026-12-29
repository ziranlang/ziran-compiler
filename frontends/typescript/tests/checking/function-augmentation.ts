export {};
declare global {
  interface Function {
    timestamp(): string;
  }
}
Function.prototype.timestamp = function () {
  return "now";
};
class Clock {}
const current: string = Clock.timestamp();
