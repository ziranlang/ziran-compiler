import { print } from "ziran";

const entry: PerformanceNavigationTiming =
  window.performance.getEntriesByType("navigation")[0];
print(
  entry instanceof PerformanceNavigationTiming,
  entry instanceof PerformanceResourceTiming
);
print(
  globalThis.frameElement === window.frameElement,
  globalThis.length === window.length
);
const message: MessageEvent = new MessageEvent("message", { data: "received" });
const closeEvent: CloseEvent = new CloseEvent("close", { code: 1000 });
print(message.data, closeEvent.code);
