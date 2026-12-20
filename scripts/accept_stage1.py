"""Run native validation with a new, unbuffered fixture for each first open."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def run(*args):
    print("+", *args, flush=True)
    subprocess.run(args, cwd=ROOT, check=True)


def main():
    build = ROOT / "build"
    run(build / "test_piece_table.exe")
    for encoding in ("utf-8", "gbk"):
        with tempfile.TemporaryDirectory(dir=build, prefix="stage1-") as tmp:
            path = Path(tmp) / (encoding + ".csv")
            run(sys.executable, "scripts/gen_test_csv.py", path, "--encoding", encoding, "--direct")
            run(build / "bench_large_file.exe", path)
            run(sys.executable, "scripts/verify_test_csv.py", path, "--encoding", encoding)
    print("Stage 1 native checks passed")


if __name__ == "__main__":
    main()
