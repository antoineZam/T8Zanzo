#!/bin/bash
# Compile check without Visual Studio (Linux, e.g. a cloud session): builds Zanzo.asi and the tests with clang for
# x86_64-w64-mingw32, warnings as errors. It is a check, not the release build (build.bat, MSVC /W4 /WX), and the
# Windows tests are not run (no Windows here). Needs clang, lld and mingw-w64 (apt install clang lld mingw-w64).
# Usage: tools/xcheck.sh [output dir, default /tmp/zanzo-xcheck]
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-/tmp/zanzo-xcheck}
mkdir -p "$out"
gcc=$(ls -d /usr/lib/gcc/x86_64-w64-mingw32/*-win32 | tail -1)
cc=(clang++ --target=x86_64-w64-mingw32 -fms-extensions -std=c++20 -O1 -Wall -Wextra -Werror
    -Wno-unused-command-line-argument -Wno-missing-field-initializers -Wno-cast-function-type
    -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DNDEBUG
    -isystem "$gcc/include/c++" -isystem "$gcc/include/c++/x86_64-w64-mingw32" -isystem /usr/x86_64-w64-mingw32/include
    -fuse-ld=lld -L"$gcc" -L/usr/x86_64-w64-mingw32/lib -static -nostdlib++ -lstdc++)
"${cc[@]}" -shared src/*.cpp -lversion -o "$out/Zanzo.asi"
"${cc[@]}" -municode tests/static_scan.cpp src/mem.cpp src/ue.cpp src/game.cpp -o "$out/static_scan.exe"
"${cc[@]}" tests/hook_test.cpp src/hook.cpp src/mem.cpp -o "$out/hook_test.exe"
"${cc[@]}" tests/rollback_test.cpp src/track.cpp src/mem.cpp src/log.cpp -o "$out/rollback_test.exe"
"${cc[@]}" tests/datacheck_test.cpp src/track.cpp src/mem.cpp src/log.cpp -o "$out/datacheck_test.exe"
"${cc[@]}" tests/settings_test.cpp src/settings.cpp -o "$out/settings_test.exe"
python3 -c "import ast, sys; [ast.parse(open(p).read(), p) for p in sys.argv[1:]]" tools/*.py
echo "compiled: $(ls "$out" | tr '\n' ' ')"
