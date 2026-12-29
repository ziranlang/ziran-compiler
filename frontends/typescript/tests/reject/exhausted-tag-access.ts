function visit(node: { tag: "a" } | { tag: "b" }) {
  switch (node.tag) {
    case "a":
    case "b":
      return;
    default:
      node!.tag;
      node.tag;
  }
}
