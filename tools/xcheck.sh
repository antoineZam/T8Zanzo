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
cc=(clang++ --target=x86_64-w64-mingw32 -fms-extensions -std=c++20 -O1 -Wall -Wextra -Wformat=2 -Werror
    -Wno-unused-command-line-argument -Wno-missing-field-initializers -Wno-cast-function-type
    -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -DNDEBUG
    -isystem "$gcc/include/c++" -isystem "$gcc/include/c++/x86_64-w64-mingw32" -isystem /usr/x86_64-w64-mingw32/include
    -fuse-ld=lld -L"$gcc" -L/usr/x86_64-w64-mingw32/lib -static -nostdlib++ -lstdc++)
x86_64-w64-mingw32-windres -I src src/Zanzo.rc -O coff -o "$out/Zanzo.res.o"
"${cc[@]}" -shared src/*.cpp "$out/Zanzo.res.o" -o "$out/Zanzo.asi"
while IFS=: read -r name sources; do  # the tests of tests/tests.txt
    [[ -z $name || $name == \#* ]] && continue
    # shellcheck disable=SC2086  # $sources is a list of files
    "${cc[@]}" -municode "tests/$name.cpp" $sources -o "$out/$name.exe"
done < tests/tests.txt
python3 -c "import ast, sys; [ast.parse(open(p).read(), p) for p in sys.argv[1:]]" tools/*.py
echo "compiled: $(ls "$out" | tr '\n' ' ')"
