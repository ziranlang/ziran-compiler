namespace Custom {
  export class Result<T> extends Promise<T> {}
}

async function test(): Custom.Result<void> {}
