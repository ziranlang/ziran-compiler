// TS7022
function read({ settings: { low = 0, high = low + 1 } = {} } = {}) {
  return high;
}
