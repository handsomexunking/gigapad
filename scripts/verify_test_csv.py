"""Independently verify generator fixtures. Run AFTER the cold-open benchmark."""
import argparse
import codecs
import csv
import random
from pathlib import Path


def verify(path, encoding, size):
    decoder = codecs.getincrementaldecoder(encoding)("strict")
    lf = 0
    with path.open("rb") as f:
        while data := f.read(1 << 20):
            lf += data.count(b"\n")
            decoder.decode(data)
        decoder.decode(b"", final=True)
        assert f.tell() == size
        f.seek(0)
        assert f.readline().decode(encoding) == "id,城市,comment,price\r\n"
        rng = random.Random(368)
        for _ in range(2000):
            f.seek(rng.randrange(size - 16384))
            f.readline()
            rows = list(csv.reader((f.readline().decode(encoding) for _ in range(60)), strict=True))
            assert len(rows) == 60
            assert all(len(r) == 4 and '测试, sample "' in r[2] for r in rows)
    print(path, encoding, size, lf, "LF, strict full decode and 2000 x 60 CSV samples passed")


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("path", type=Path)
    p.add_argument("--encoding", default="utf-8", choices=["utf-8", "gbk", "gb18030"])
    p.add_argument("--mib", type=int, default=2048)
    args = p.parse_args()
    verify(args.path, args.encoding, args.mib << 20)
