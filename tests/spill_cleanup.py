"""Kill only our test child after confirming its actual overflow file exists."""
import os
from pathlib import Path
import subprocess
import tempfile
import time

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(dir=root / "build") as folder:
    tmp = Path(folder)
    sample = tmp / "dense.txt"
    sample.write_bytes(b"a" * (4 << 20))
    env = dict(os.environ, TMP=folder, TEMP=folder)
    child = subprocess.Popen([root/"build/test_save_stress.exe",sample],env=env,
                             stdout=subprocess.PIPE, text=True)
    try:
        assert child.stdout.readline().strip()=="SPILLED"
        files = list(tmp.glob(f"gigapad-hits-{child.pid}-*.tmp"))
        assert len(files)==1, files
        child.kill()
        child.wait(10)
        deadline = time.monotonic()+3
        while files[0].exists() and time.monotonic()<deadline:
            time.sleep(.01)
        assert list(tmp.iterdir())==[sample], list(tmp.iterdir())
        print("Forced termination after confirmed spill: 0 orphan files")
    finally:
        if child.poll() is None:
            child.kill()
            child.wait(10)
