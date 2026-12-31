"""Exercise the signed executable and its packaged dylib without touching HAL."""
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(dir="/tmp") as home, socket.socket(socket.AF_UNIX) as server:
    root = Path(home)
    (root / "state").mkdir()
    server.bind(str(root / "state/control.sock"))
    server.listen()
    server.settimeout(6)
    env = dict(os.environ, HOME=home, AUDIOROUTER_HOME=home, XDG_CONFIG_HOME=home)
    app = subprocess.Popen([Path(sys.argv[1]) / "Contents/MacOS/Koe"], env=env)
    try:
        for op in ("ui_status", "open_ui", "control_status"):
            with server.accept()[0] as client:
                client.settimeout(3)
                request = json.loads(client.makefile("rb").readline())
                assert request["op"] == "provider." + op, request
                data = dict(available=True, discovering=False, opened=True)
                if op == "control_status":
                    data = dict(uid="Koe_UID", mode="preset", owned=True, revision="test",
                                owner_epoch="host", params=dict(pitch=0, formant=0))
                client.sendall((json.dumps(dict(ok=True, data=data)) + "\n").encode())
        assert app.wait(timeout=6) == 0
    finally:
        if app.poll() is None:
            app.kill()
            app.wait()
    print("Signed app launch and AudioRouter handoff passed")
