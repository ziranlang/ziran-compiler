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
