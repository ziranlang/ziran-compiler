"""A named Lua local replaces a typed comparison before a branch."""
from pathlib import Path
import subprocess
import tempfile

SDK = Path(__file__).resolve().parents[3]
# The last local reuses a temporary from the parallel field assignment.
# Its string must survive the spill on both outgoing edges.
PROGRAM = '''
local function check(a, b, text)
  local flags = {}
  flags.left, flags.right = a == 1, b == 1
  local p, q, r, s, last = 1, 2, 3, 4, text
  if a == 1 then return flags.left, flags.right, last end
  return flags.right, flags.left, last
end
print(check(1, 0, "first"))
print(check(0, 1, "second"))
'''

with tempfile.TemporaryDirectory(prefix='named-spill-') as folder:
    source = Path(folder) / 'reuse.lua'
    image = source.with_suffix('.zx')
    source.write_text(PROGRAM)
    subprocess.run([SDK / 'build/ziran-compile', 'build', source,
                    '--target', 'zx', '-o', image], check=True)
    output = subprocess.check_output([SDK / 'build/ziran-run', image], text=True)
    assert output == 'true\tfalse\tfirst\ntrue\tfalse\tsecond\n', output
