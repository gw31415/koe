#!/bin/bash
# Same LPC implementation and radius, changing only the input of Analysis.step.
set -euo pipefail
cd "$(dirname "$0")/.."
lab=$(mktemp -d)
trap 'rm -rf "$lab"' EXIT
(cd dsp && blood build . --release -o "$lab/current")
mkdir "$lab/control"
cp dsp/*.blood "$lab/control/"
python3 - "$lab/control/lpc.blood" <<'PY'
from pathlib import Path
import sys
path = Path(sys.argv[1])
source = path.read_text()
raw = '        l.core.ana.step(l.raw)\n'
ready = '        l.core.ring[t&MASK] = residual\n'
assert source.count(raw) == source.count(ready) == 1
path.write_text(source.replace(raw, '').replace(ready, ready+'        l.core.ana.step(l.core.ring)\n'))
PY
(cd "$lab/control" && blood build . --release -o "$lab/residual-engine")
cat > "$lab/raw" <<'SCRIPT'
#!/bin/bash
exec "$(dirname "$0")/current" "$1" "$2" "$3" "$4" "${5:-15}" 1 0.97
SCRIPT
sed 's@/current"@/residual-engine"@' "$lab/raw" > "$lab/residual"
chmod +x "$lab/raw" "$lab/residual"
for probe in compare_dsp probe_contour probe_texture; do
    uv run --with numpy --with scipy python "tools/$probe.py" "$lab/current" "$lab/residual" "$lab/raw"
done
