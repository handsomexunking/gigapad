"""Run both native search benchmarks on disposable, unbuffered 2 GiB fixtures."""
from pathlib import Path
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory(dir=root / "build") as tmp:
    for encoding in ["utf-8", "gbk"]:
        path = Path(tmp) / (encoding + ".csv")
        subprocess.run([sys.executable, "scripts/gen_test_csv.py", path, "--direct",
                        "--encoding", encoding], cwd=root, check=True)
        subprocess.run(["build/test_stage3.exe", path], cwd=root, check=True)
        path.unlink()
