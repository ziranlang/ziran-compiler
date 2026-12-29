// TS2322
function retry({ network: { retries = 3 } = {} } = {}) {
  return retries;
}

retry({ network: { retries: "wrong" } });
