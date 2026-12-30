-- Tables, metatables, coroutines, closures and errors.
local Stack = {}
Stack.__index = Stack
function Stack.new() return setmetatable({ size = 0 }, Stack) end
function Stack:push(value) self.size = self.size + 1; self[self.size] = value end
function Stack:pop() local value = self[self.size]; self[self.size] = nil; self.size = self.size - 1; return value end
local stack = Stack.new()
for i = 1, 3000 do stack:push({ i, tostring(i) }) end
local total, length = 0, 0
while stack.size > 0 do local item = stack:pop(); total = total + item[1]; length = length + #item[2] end
print(total, length)

local vector = setmetatable({}, { __call = function(_, x, y) return setmetatable({ x = x, y = y }, getmetatable(_)) end })
getmetatable(vector).__add = function(a, b) return vector(a.x + b.x, a.y + b.y) end
getmetatable(vector).__eq = function(a, b) return a.x == b.x and a.y == b.y end
getmetatable(vector).__lt = function(a, b) return a.x < b.x end
getmetatable(vector).__unm = function(a) return vector(-a.x, -a.y) end
getmetatable(vector).__concat = function(a, b) return "joined" end
local a, b = vector(1, 2), vector(3, 4)
print((a + b).x, a == vector(1, 2), a < b, b < a, (-a).y, a .. b, a ~= b)

local function squares(n) return coroutine.wrap(function() for i = 1, n do coroutine.yield(i * i, { i }) end end) end
local sum = 0
for value, box in squares(200) do sum = sum + value + box[1] end
print(sum)
print(pcall(function() return 1 + {} end))
print(pcall(function() local t; return t.x end))
print(select("#", pcall(error, { code = 1 })), select(2, pcall(error, "plain", 0)))
local function varied(...) local first, second = ...; return select("#", ...), first, second end
print(varied(), varied(1), varied(1, nil, 3))
print(7 / 2, -7 / 2, 7 % -3, -7 % 3, 7.5 % 2, 1 / 0, -1 / 0, 2 ^ 10, "10" + 5)
for i = 3, 1, -1 do io.write(i, " ") end
for i = 1.0, 2.0, 0.25 do io.write(i, " ") end
print()
goto done
print("never")
::done::
print(#"text", ("x"):rep(3), string.format("%5.2f|%d|%s", 3.14159, 42, "s"))
error("the end")
