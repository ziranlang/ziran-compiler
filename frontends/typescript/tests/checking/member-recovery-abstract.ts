const nameKey = "example";
abstract class Example {
  abstract get [nameKey](): number;
  abstract set [nameKey](value);
}
