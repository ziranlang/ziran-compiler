// TS2403
function different<T>() {
  var a: Partial<T>;
  var a: { readonly [P in keyof T]: T[P] };
}
