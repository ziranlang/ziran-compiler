const key = "run";
class BaseExample {
  [key]() {}
}
class OverrideExample extends BaseExample {
  override [key]() {}
}
