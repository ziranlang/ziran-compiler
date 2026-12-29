// TS2851
declare const plain: Iterator<string>;

async function resources() {
  await using item = plain;
}
