"""Run with a test executable compiled from Embedded.m and a signed KoeUI.dylib."""
import json
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile
import threading

with tempfile.TemporaryDirectory(dir="/tmp") as home, socket.socket(socket.AF_UNIX) as server:
    root = Path(home)
    config = root / ".config/koe/config.toml"
    config.parent.mkdir(parents=True)
    initial = "pitch = 2.5\nformant = -1.5\n"
    config.write_text(initial)
    (root / "state").mkdir()
    server.bind(str(root / "state/control.sock"))
    server.listen()
    requests = []

    def serve():
        while True:
            try:
                conn, _ = server.accept()
            except OSError:
                return
            with conn:
                req = json.loads(conn.makefile("rb").readline())
                requests.append(req)
                if req["op"] == "provider.control_status":
                    assert req["args"] == {"uid":"Koe_UID"}
                    state = dict(uid="Koe_UID", mode="standalone", owner_epoch="owner", owned=True,
                                 revision="default", params=dict(pitch=3, formant=-2))
                    conn.sendall((json.dumps(dict(ok=True, data=state)) + "\n").encode())
                    continue
                key = req["args"]["id"]
                if key in ("voice", "paused") or (root / "recover").exists():
                    state = dict(id=key, healthy=True, active=key != "paused", scene="あまいも",
                                 reason=None if key != "paused" else "paused",
                                 selection_generation=4, params=dict(pitch=-4, formant=5))
                    conn.sendall((json.dumps(dict(ok=True, revision=3, data=state)) + "\n").encode())

    threading.Thread(target=serve, daemon=True).start()
    subprocess.run(sys.argv[1:], check=True, timeout=20,
                   env=dict(os.environ, HOME=home, AUDIOROUTER_HOME=home))
    assert config.read_text() == initial
    assert requests[0]["op"] == requests[-1]["op"] == "provider.control_status"
    requests = [r for r in requests if r["op"] != "provider.control_status"]
    assert all(req["op"] == "processor.get" for req in requests)
    ids = [req["args"]["id"] for req in requests]
    assert set(ids) == {"voice", "paused", "offline"} and ids == sorted(ids, reverse=True), ids
    print("embedded checks passed", ids)
