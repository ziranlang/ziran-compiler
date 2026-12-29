declare const options: { count?: number; total?: number } | undefined;
const { count, total = count } = options ?? {};
const result: number | undefined = total;
const configure: (input: { files?: { json?: string[] } }) => void = ({
  files: { json = [] } = {}
}) => {
  const paths: string[] = json;
};

function inferred({ files: { json = [] } = {} } = {}) {
  return json;
}

function retry({ network: { retries = 3 } = {} } = {}) {
  return retries;
}

const attempts: number = retry({ network: { retries: 4 } });

function range({ low = 0, high = low }: { low?: number; high?: number } = {}) {
  return high;
}

function deferred({ low = 0, read = () => low } = {}) {
  return read();
}
