# GigaPad v1.0.0 Windows compatibility audit

This record covers the Windows x64 executable built on 2026-12-20 with w64devkit GCC 16.2.0 on Windows 11 x64. Windows 10/11 x64 are the target platforms. Windows 7, 8.1 and earlier Windows 10 releases were not available for runtime testing.

## Binary checks

| Check | Result |
|---|---|
| PE format | Windows GUI, pei-x86-64 |
| Size | 430,592 bytes (420.5 KiB) |
| File and product versions | 1.0.0.0 numeric, 1.0.0 string |
| Application icon | All 7 images from [the supplied ICO](../assets/gigapad.ico) found in the PE, from 16 to 256 px |
| Release flags | `-march=x86-64 -msse2` for all C++ compilation units, no host-specific architecture or AVX flags |
| Disassembly | 86,233 instruction lines scanned, 0 mnemonics starting with v, no YMM or ZMM operands, 2 SSE2 pcmpeqb instructions |
| Static imports | 11 Windows DLLs, 0 third-party DLLs |

SHA-256 for this particular build is `6f3fe710e5f4263979c84bbe88a7c04ed5e557f8247953c7c7ae7884f09dd595`. PE timestamps can change the hash on rebuild.

`objdump -p` lists ADVAPI32.dll, comdlg32.dll, d2d1.dll, DWrite.dll, GDI32.dll, IMM32.dll, KERNEL32.dll, msvcrt.dll, ole32.dll, SHELL32.dll and USER32.dll. The compiler runtime is statically linked. The registry import is RegGetValueW. GigaPad writes no registry preferences.

[The audit script](../scripts/audit_release.py) checks the commands printed by GNU Make, the PE imports and the entire disassembled code section. The instruction scan is specific to AVX-family mnemonics and registers. It does not establish hardware compatibility with every x64 CPU.

## API review

[settings.cpp](../src/gui/settings.cpp) resolves optional functions at runtime. None of the four optional functions below are static PE imports.

| API | Behavior when unavailable |
|---|---|
| SetProcessDpiAwarenessContext | Try SetProcessDPIAware. The application manifest also declares DPI awareness. |
| GetDpiForWindow | Use system DPI. |
| GetDpiForSystem | Query LOGPIXELSX on the desktop DC, then use 96 DPI if necessary. |
| DwmSetWindowAttribute | Load dwmapi.dll by its system directory path, try attribute 20 then 19, and keep the normal title bar if unsupported. |

The manifest declares PerMonitorV2, older DPI settings and long path awareness. Direct2D, DirectWrite, IME, shell and common dialog APIs remain native system dependencies. The import review does not cover missing system components or unsupported graphics drivers.

## Paths and reproducibility

File operations use wide Win32 paths, including extended drive and UNC prefixes for long paths. The GUI regression passes an ordinary absolute path longer than 260 characters containing Chinese, spaces and an emoji. It reads the result after single and bulk replacement. The native suite also checks wide Save As paths, including an empty file. Explorer and the common file dialogs may impose their own limits on older systems.

From the repository root run the following in a Windows desktop session with w64devkit and Python 3.11+ on PATH. The clean target deletes the build directory.

~~~powershell
make clean
make -j4 release
make test
make stage1
make stage2
make stage3
make stress
python tests/gui_stage3.py --large
make stage5
make stage5_5
objdump -p build/gigapad.exe
objdump -d build/gigapad.exe
Get-FileHash build/gigapad.exe -Algorithm SHA256
~~~

See [the benchmark table](../README.md) and [the concurrent save tests](../tests/test_save_stress.cpp).
