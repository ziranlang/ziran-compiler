document.onclick = (event) => event.preventDefault();
document.onclick = (event) => {
  const pointer: number = event.pointerId;
  return pointer;
};
document.onclick = null;
document.onauxclick = (event) => event.button === 1;
document.onauxclick = null;
document.onkeydown = (event) => event.key;
document.onvisibilitychange = function (event) {
  return this.hidden && event.cancelable;
};
document.ontouchstart = undefined;
document.onerror = (event, source) => typeof event === "string" && source;
