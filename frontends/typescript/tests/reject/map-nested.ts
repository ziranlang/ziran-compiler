// TS2345
const groups = new Map<string, Map<string, number>>();
let group = groups.get("id");
if (!group) {
  group = new Map();
  groups.set("id", group);
}
group.set("id", "wrong");
