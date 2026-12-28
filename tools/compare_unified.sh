#!/bin/bash
# Build the three 48 kHz modes from one revision. No device or settings changes.
set -euo pipefail
cd "$(dirname "$0")/.."
lab=$(mktemp -d)
trap 'rm -rf "$lab"' EXIT
(cd dsp && blood build . --release -o "$lab/current")
cat > "$lab/adaptive" <<'SCRIPT'
#!/bin/bash
exec "$(dirname "$0")/current" "$1" "$2" "$3" "$4" "${5:-15}" 1 adaptive
SCRIPT
sed 's/1 adaptive$/1 0.97/' "$lab/adaptive" > "$lab/fixed"
chmod +x "$lab/adaptive" "$lab/fixed"
for probe in compare_dsp probe_contour probe_texture; do
    uv run --with numpy --with scipy python "tools/$probe.py" "$lab/current" "$lab/fixed" "$lab/adaptive"
done
