-- Lua frontend package fixture: tables, closures, varargs and string methods.
local function counter(start)
  local value = start
  return function(step)
    value = value + (step or 1)
    return value
  end
end

local function sum(...)
  local total = 0
  for _, n in ipairs({...}) do
    total = total + n
  end
  return total
end

local next_value = counter(10)
next_value()
local words = {"ziran", "zx", "lua"}
table.sort(words)
print("lua-frontend", next_value(5), sum(1, 2, 3, 4), table.concat(words, ","), ("zx"):upper())

-- Test both result values and the inverted branches in short-circuit chains.
local function compare(x)
  local zero = x == 0
  assert(type(zero) == "boolean" and (zero or x ~= 0))
  assert((0 ~= x) == (not zero))
  return zero, x < 1, 1 <= x, x > -1, -1 >= x
end
local zero, lt, le, gt, ge = compare(-0.0)
assert(zero and lt and not le and gt and not ge)
zero, lt, le, gt, ge = compare(0/0)
assert(not (zero or lt or le or gt or ge))
assert(0/0 ~= 0/0 and not (0/0 <= 1) and 2 + 2 == 4)
local function same(x)
  return x == 1, true == x, x ~= false
end
local one, yes, nonfalse = same("1")
assert(not one and not yes and nonfalse)
one, yes, nonfalse = same(true)
assert(not one and yes and nonfalse)
assert(not pcall(compare, "1"))
local calls = 0
local mt = {__eq = function() calls = calls + 1 return true end}
local a, b = setmetatable({}, mt), setmetatable({}, mt)
assert(a ~= 1 and false ~= b and calls == 0)
assert(a == b and calls == 1)
local function value() calls = calls + 1 return 2 end
assert(value() > 1 and 3 >= value() and calls == 3)

-- The same comparison site must handle new operand types on every call.
local function pair(x, y)
  local eq = x == y
  if x ~= y or x < y then assert(not eq) end
  return eq, x ~= y, x < y, x <= y, x > y, x >= y
end
local eq, ne
eq, ne, lt, le, gt, ge = pair(-0.0, 0)
assert(eq and not ne and not lt and le and not gt and ge)
eq, ne, lt, le, gt, ge = pair(1, 0/0)
assert(ne and not (eq or lt or le or gt or ge))
eq, ne, lt, le, gt, ge = pair("10", "2")
assert(not eq and ne and lt and le and not gt and not ge)
assert(not pcall(pair, 1, "2") and not pcall(pair, "1", 2))

local order = ""
local function operand(label, x)
  order = order .. label
  return x
end
local function before(x, y)
  return operand("L", x) < operand("R", y)
end
assert(before(169, 172) and order == "LR")
mt.__lt = function(x, y)
  assert(rawequal(x, a) and rawequal(y, b))
  order = order .. "M"
  return true
end
assert(before(a, b) and order == "LRLRM")

-- A literal can select the same hint across tables and after a resize.
-- Deleted entries still take the metatable path, including on repeated reads.
local function field(t) return t.target end
local first = {target = 1}
local second = {other = 2, target = false}
for i = 1, 80 do
  first["key" .. i] = i
  assert(field(first) == i and field(second) == false)
  first.target = i + 1
end
local misses = 0
setmetatable(first, {__index = function(t, k)
  assert(t == first and k == "target")
  misses = misses + 1
  return misses
end})
first.target = nil
assert(field(first) == 1 and field(first) == 2)
rawset(first, "target", 42)
assert(field(first) == 42 and misses == 2)
local names = {["a\0b"] = 1, ["\195\169"] = 2, ["\233"] = 3, [""] = 4}
assert(names["a\0b"] == 1 and names["\195\169"] == 2)
assert(names["\233"] == 3 and names[""] == 4)
