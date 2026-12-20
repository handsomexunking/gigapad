"""Audit the built PE and disassemble its entire code section. No SDK required."""
import hashlib
from pathlib import Path
import re
import struct
import subprocess

root = Path(__file__).resolve().parents[1]
exe = root / "build/gigapad.exe"
data = exe.read_bytes()
makefile = (root / "Makefile").read_text(encoding="utf8")
flags = subprocess.check_output(["make", "-Bn", "release"], cwd=root, text=True)
commands = [line for line in flags.splitlines() if " -c " in line and ".cpp " in line]
assert commands and all("-march=x86-64 -msse2" in line for line in commands)
assert not re.search(r"-m(?:arch=native|avx|arch=(?!x86-64\b))", flags + makefile)
imports = subprocess.check_output(["objdump", "-p", exe], text=True)
dlls = re.findall(r"DLL Name:\s+(\S+)", imports)
allowed = set("kernel32 msvcrt user32 gdi32 d2d1 dwrite comdlg32 shell32 imm32 ole32 advapi32".split())
assert dlls and all(d.lower() in {name+".dll" for name in allowed} for d in dlls)
assert 0 < len(data) < 500 * 1024 and "pei-x86-64" in imports
assert re.search(r"Subsystem\s+00000002\b", imports)
for name in ("GetDpiForWindow", "GetDpiForSystem", "SetProcessDpiAwarenessContext", "DwmSetWindowAttribute"):
    assert name not in imports and name.encode() in data, name
assert b"PerMonitorV2" in data and b"longPathAware" in data
assert "1.0.0".encode("utf-16le") in data
ico = (root / "assets/gigapad.ico").read_bytes()
count = struct.unpack_from("<H", ico, 4)[0]
assert count > 1
for index in range(count):
    length, offset = struct.unpack_from("<II", ico, 6 + 16 * index + 8)
    assert 0 < length <= len(ico) - offset and ico[offset:offset + length] in data
print("Embedded ICO images", count)
asm = subprocess.check_output(["objdump", "-d", "--no-show-raw-insn", exe], text=True)
ops = re.findall(r"^\s*[0-9a-f]+:\s+([a-z][a-z0-9.]*)", asm, re.M)
assert len(ops) > 1000 and "pcmpeqb" in ops
vector = [op for op in ops if op.startswith("v")]
assert not vector and not re.search(r"%[yz]mm[0-9]", asm), set(vector)
print("Instructions", len(ops), "AVX/AVX2 mnemonics", len(vector), "SSE2 pcmpeqb", ops.count("pcmpeqb"))
print("Windows imports", ", ".join(dlls))
print(len(data), "bytes SHA-256", hashlib.sha256(data).hexdigest())
