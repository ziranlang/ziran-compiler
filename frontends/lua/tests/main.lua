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
