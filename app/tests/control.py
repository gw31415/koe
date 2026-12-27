"""Use an isolated control socket. No real HAL or personal settings."""
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(dir="/tmp") as directory, socket.socket(socket.AF_UNIX) as server:
    state = Path(directory) / "state"
    state.mkdir()
    server.bind(str(state / "control.sock"))
    server.listen()
    server.settimeout(5)
    proc = subprocess.Popen([sys.argv[1]], env=dict(os.environ, HOME=directory, AUDIOROUTER_HOME=directory))
    try:
        for i, op in enumerate(["status", "set", "save", "set", "reset", "status"]):
            with server.accept()[0] as client:
                req = json.loads(client.makefile("rb").readline())
                assert req["op"] == "provider.control_" + op
                args = req["args"]
                assert args["uid"] == "Koe_UID"
                if op != "status":
                    assert args["owner_epoch"] == "initial"
                if op == "set":
                    assert args["set"] == {"pitch": 4 if i == 1 else 5}
                if op in ("save", "reset"):
                    assert args["revision"] == ("a" if op == "save" else "b")
                data = dict(uid="Koe_UID", owner_epoch="initial" if i < 5 else "new",
                            mode="busy" if i < 5 else "preset", owned=i == 5, delegated=i < 5,
                            params=dict(pitch=[2, 4, 4, 5, 4, 9][i], formant=1),
                            revision="a" if i < 2 else "b")
                client.sendall((json.dumps(dict(ok=True, data=data)) + "\n").encode())
        assert proc.wait(timeout=5) == 0
        assert not (Path(directory) / ".config/koe/config.toml").exists()
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait()
