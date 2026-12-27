local function sum(acc)
    for i = 2, 77, 3 do acc = acc + (i * 5 + 3) % 7 end
    return acc
end
local expected = 0
for j = 0, 25 do
    local term = ((2 + 3 * j) * 5 + 3) % 7
    expected = expected + term
end
assert(sum(0) == expected)
assert(sum(.5) == expected + .5)
local calls = 0
local value = setmetatable({}, {__add = function(self, n)
    calls = calls + 1
    return self
end})
assert(sum(value) == value and calls == 26)
print('periodic sums passed')
