import { print } from "ziran";

export function main() {
  const patterns = (
    value = [
      /\x41/,
      /[\x41-\x5a]/,
      /\u0041/u,
      /[\u0041-\u005a]/u,
      /\u{41}/u,
      /[\u{41}-\u{5a}]/u,
      /\cA\n\r\t\v\f\0/,
      /[\cA\n\r\t\v\f\b\0]/,
      /\^\$\\\.\*\+\?\(\)\[\]\{\}\|\//,
      /[\^\$\\\.\*\+\?\(\)\[\]\{\}\|\/\-]/,
      /\d\D\s\S\w\W\b\B/,
      /[\d\D\s\S\w\W]/,
      /(a)\1/,
      /\p{ASCII}\P{ASCII}/u,
      /[\p{ASCII}\P{ASCII}]/u
    ]
  ) => value;
  print(!/[^\x01-\x7f]/.test("ascii") && /^\$argon2id\$/.test("$argon2id$"));
  print(/\x41/.test("A"), /\u0041/u.test("A"), /\u{41}/u.test("A"));
  print(/[\cA]/.test("\x01"), /\$/.test("$"), /\\/.test("\\"));
  const match = (value = /[\x41\u0042\cC\$\\)]/) => value.test("A");
  const template = (value = `${/[\x41)]/.test("A")}`) => value;
  const divided = (value = 12 / 3 / 2) => value;
  print(match(), template(), divided(), patterns().length);
  const object = { return: 12, typeof: 6 };
  const propertyDivision = (value = object.return / object.typeof) => value;
  const nullable: number | undefined = 8;
  const assertionDivision = (value = nullable! / 2) => value;
  print(propertyDivision(), assertionDivision());
}
