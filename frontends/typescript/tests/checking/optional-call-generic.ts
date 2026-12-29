declare const transform: (<T>(x: T) => T) | undefined;
const result: number | undefined = transform?.<number>(1);
