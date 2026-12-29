function stable(value: string | number | boolean) {
  const text = typeof value === "string";
  const numeric = typeof value === "number";
  const either = text || numeric;
  if (either) {
    const x: string | number = value;
  } else {
    const x: boolean = value;
  }
}

try {
} catch (error) {
  const isText = typeof error === "string";
  if (isText) {
    error.toUpperCase();
  }
}
