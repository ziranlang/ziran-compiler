"""An import can use either representation, including both in one image."""
from pathlib import Path
import subprocess
import tempfile

sdk = Path(__file__).resolve().parents[3]
with tempfile.TemporaryDirectory(prefix='zx-text-resource-') as folder:
    root = Path(folder)
    text = 'Café 日本語 🌱'
    (root / 'words.txt').write_text(text, encoding='utf-8')
    source = root / 'import.ts'
    image = root / 'import.zx'
    for ordinary in ('', 'import text from "./words.txt";'):
        source.write_text('import {print} from "ziran";\n' + ordinary + '''
import asset from "./words.txt?resource";
import again from "./words.txt?resource";
if (asset !== again || asset.mime !== "text/plain") throw "resource";
''' + ('print(text);' if ordinary else 'print(asset.mime);'), encoding='utf-8')
        subprocess.run([sdk / 'ziran', 'build', source, '--target', 'zx', '-o', image], check=True)
        data = image.read_bytes()
        assert data.count(text.encode()) == 1
        assert (text.encode('utf-16-le') in data) == bool(ordinary)
        output = subprocess.check_output([sdk / 'ziran', 'run', image], text=True)
        assert output.strip().endswith(text if ordinary else 'text/plain'), output
