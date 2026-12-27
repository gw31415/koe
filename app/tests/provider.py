"""Exercise the signed, single-request settings helper with a private HOME."""
import hashlib
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile

app = Path(sys.argv[1]) / "Contents"
helper = app / "Helpers/AudioRouterDeviceProvider"
declaration = json.loads((app / "Resources/AudioRouterDeviceProvider.json").read_text())
assert declaration["helperSHA256"] == hashlib.sha256(helper.read_bytes()).hexdigest()

with tempfile.TemporaryDirectory() as home:
    root = Path(home)
    config = root / ".config/koe/config.toml"
    def call(op="load", **args):
        packet = dict(version=1, op=op, args={"uid":"Koe_UID", **args})
        result = subprocess.run([helper], input=json.dumps(packet), text=True,
                                env=dict(os.environ, HOME=home, XDG_CONFIG_HOME=str(root / ".config")),
                                capture_output=True, check=True, timeout=3)
        return json.loads(result.stdout)

    initial = call()["data"]
    assert initial["revision"] == "default" and not config.exists()
    assert not call(uid="other")["ok"]
    for p in [13, True, "4"]:
        assert not call("save", expected_revision="default", params=dict(pitch=p, formant=2))["ok"]
    assert not config.exists()
    values = dict(pitch=1.5, formant=-4)
    saved = call("save", expected_revision="default", params=values)["data"]
    assert saved["params"] == values and call()["data"] == saved
    assert saved["revision"] == hashlib.sha256(config.read_bytes()).hexdigest()
    assert not call("save", expected_revision="default", params=values)["ok"]
    config.write_text("pitch = invalid")
    assert not call()["ok"]
    assert not call("save", expected_revision=saved["revision"], params=values)["ok"]
    assert config.read_text() == "pitch = invalid"
    print("Provider load, save, validation and stale revision passed")
