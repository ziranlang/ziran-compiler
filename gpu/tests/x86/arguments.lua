-- Alternate present and absent values so a missing argument cannot reuse a slot.
local function third(a, b, c) return c end
local function pack(a, b, c, ...) return a, b, c, select("#", ...) end
local function capture(a, b)
  return function(x, y) return b, y end
end
local value = {}
for i = 1, 100 do
  assert(third(nil, nil, value, 42) == value)
  assert(third() == nil and third(1) == nil and third(1, 2) == nil)
  assert(third(1, 2, false) == false and third(1, 2, nil) == nil)
  local a, b, c, n = pack(i, nil, 3, false, nil)
  assert(a == i and b == nil and c == 3 and n == 2)
  a, b, c, n = pack()
  assert(a == nil and b == nil and c == nil and n == 0)
  a, b = capture(1, value)()
  assert(a == value and b == nil)
  a, b = capture()(1, value)
  assert(a == nil and b == value)
end
print("arguments ok")
