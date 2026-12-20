# Read objdump -p output. All tools used by make release ship with w64devkit.
BEGIN {
    split("kernel32 msvcrt user32 gdi32 d2d1 dwrite comdlg32 shell32 imm32 ole32 advapi32", libs)
    for (n in libs) allowed[libs[n] ".dll"]=1
}
/file format pei-x86-64/ { x64=1 }
$1=="Subsystem" && $2=="00000002" { gui=1 }
$1=="DLL" && $2=="Name:" {
    print "Import", $3
    count++
    if (!(tolower($3) in allowed)) unknown++
}
END {
    print "Size", bytes, "bytes"
    if (!x64 || !gui || !count || unknown || bytes+0 <= 0 || bytes+0 >= 512000) {
        print "Release check failed. Expected Windows x64 GUI, system imports only, under 500 KiB."
        exit 1
    }
}
