"""Generate an exact-size bilingual CSV. Use --direct for uncached Windows writes."""
import argparse
import ctypes as ct
import os
from pathlib import Path

MIB = 1 << 20


def chunks(size, encoding):
    header = "id,城市,comment,price\r\n".encode(encoding)
    cities = ["广州", "北京", "上海", "深圳", "杭州"]
    # Repeat batches for throughput. The final record pads to an exact byte size.
    batch = b"".join(
        f'{i},{cities[i % 5]},"测试, sample ""{i}"" {"x" * (i % 71)}",{i}.05\r\n'.encode(encoding)
        for i in range(8192)
    )
    buf = header
    left = size - len(header)
    while left > len(batch) + 64:
        buf += batch
        left -= len(batch)
        if len(buf) >= MIB:
            yield buf[:MIB]
            buf = buf[MIB:]
    end = batch.rfind(b"\r\n", 0, left - 32) + 2
    last = b'0,END,"",0\r\n'
    buf += batch[:end] + last[:7] + b"x" * (left - end - len(last)) + last[7:]
    for i in range(0, len(buf), MIB):
        yield buf[i:i+MIB]


def direct(path, data):
    from ctypes import wintypes as w
    k = ct.WinDLL("kernel32", use_last_error=True)
    k.CreateFileW.argtypes = [w.LPCWSTR, w.DWORD, w.DWORD, ct.c_void_p, w.DWORD, w.DWORD, w.HANDLE]
    k.CreateFileW.restype = w.HANDLE
    k.WriteFile.argtypes = [w.HANDLE, ct.c_void_p, w.DWORD, ct.POINTER(w.DWORD), ct.c_void_p]
    k.CloseHandle.argtypes = [w.HANDLE]
    k.FlushFileBuffers.argtypes = [w.HANDLE]
    mem = ct.create_string_buffer(MIB + 65536)
    ptr = (ct.addressof(mem) + 65535) & ~65535
    # CREATE_NEW, FILE_FLAG_NO_BUFFERING
    h = k.CreateFileW(str(path), 0x40000000, 0, None, 1, 0x20000000, None)
    if h == w.HANDLE(-1).value:
        raise ct.WinError(ct.get_last_error())
    try:
        for block in data:
            n = w.DWORD()
            assert len(block) == MIB
            ct.memmove(ptr, block, MIB)
            if not k.WriteFile(h, ptr, MIB, ct.byref(n), None) or n.value != MIB:
                raise ct.WinError(ct.get_last_error())
        if not k.FlushFileBuffers(h):
            raise ct.WinError(ct.get_last_error())
    finally:
        k.CloseHandle(h)


if __name__ == "__main__":
    p = argparse.ArgumentParser()
    p.add_argument("path", type=Path)
    p.add_argument("--mib", type=int, default=2048)
    p.add_argument("--encoding", choices=["utf-8", "gbk", "gb18030"], default="utf-8")
    p.add_argument("--direct", action="store_true")
    args = p.parse_args()
    if args.mib < 1:
        p.error("--mib must be positive")
    args.path.parent.mkdir(parents=True, exist_ok=True)
    size = args.mib * MIB
    data = chunks(size, args.encoding)
    if args.direct:
        direct(args.path, data)
    else:
        with args.path.open("xb") as f:
            f.writelines(data)
            f.flush()
            os.fsync(f.fileno())
    assert args.path.stat().st_size == size
    print(args.path, size, args.encoding, "direct" if args.direct else "buffered")
