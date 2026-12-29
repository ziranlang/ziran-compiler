import { print } from "ziran";

const doc: Document = new Document();
const impl: DOMImplementation = doc.implementation;
const xml = impl.createDocument(null, "root");
const data: CDATASection = xml.createCDATASection("raw");
const node: Node = data;
print(Object.getPrototypeOf(doc) === Document.prototype);
print(
  impl instanceof DOMImplementation,
  Object.getPrototypeOf(impl) === DOMImplementation.prototype
);
print(
  node instanceof CDATASection,
  Object.getPrototypeOf(data) === CDATASection.prototype
);
const startStart: 0 = Range.START_TO_START;
const startEnd: 1 = Range.START_TO_END;
const endEnd: 2 = Range.END_TO_END;
const endStart: 3 = Range.END_TO_START;
print(startStart, startEnd, endEnd, endStart);
