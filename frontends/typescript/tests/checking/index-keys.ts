interface Dictionary {
  [key: string | symbol]: number;
  field: number;
}

interface Reduced {
  [key: string | "a"]: string;
}

type Finite = { [key in "left" | "right"]: number };
