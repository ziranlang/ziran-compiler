function changed(value: string | number) {
  const text = typeof value === "string";
  value = 0;
  if (text) {
    const s: string = value;
  }
}

try {
} catch (error) {
  const isText = typeof error === "string";
  error = 42;
  if (isText) {
    error.toUpperCase();
  }
}
