#!/bin/bash
# Checks without Visual Studio (Linux, e.g. a cloud session or CI): builds Zanzo.asi and the tests of tests/tests.txt
# with clang for x86_64-w64-mingw32, warnings as errors, builds and runs the tests that need no Windows
# (tests/linux.txt), then runs the checks that are installed: clang-format (.clang-format), clang-tidy (.clang-tidy),
# ruff (ruff.toml) and mypy --strict on the Python tools, their tests (tools/find_fields_test.py, and
# tools/make_mist_test.py where numpy is installed), shellcheck on the scripts. It is a check, not the release build
# (build.bat, MSVC), and the Windows tests are not run here.
# Needs clang, lld and mingw-w64 (apt install clang lld mingw-w64; clang-tidy shellcheck; pip install ruff mypy numpy:
# mypy reads numpy's types in make_mist.py).
# Usage: tools/xcheck.sh [output dir, default a new one of mktemp's: no fixed /tmp path another user could make first]
set -euo pipefail
cd "$(dirname "$0")/.."
out=${1:-$(mktemp -d)}
mkdir -p "$out"
gccs=(/usr/lib/gcc/x86_64-w64-mingw32/*-win32)
gcc=${gccs[-1]}
target=(--target=x86_64-w64-mingw32 -fms-extensions -std=c++20 -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX
        -isystem "$gcc/include/c++" -isystem "$gcc/include/c++/x86_64-w64-mingw32"
        -isystem /usr/x86_64-w64-mingw32/include)
cc=(clang++ "${target[@]}" -O1 -Wall -Wextra -Wformat=2 -Werror
    -Wno-unused-command-line-argument -Wno-missing-field-initializers -Wno-cast-function-type
    -fuse-ld=lld -L"$gcc" -L/usr/x86_64-w64-mingw32/lib -static -nostdlib++ -lstdc++)

x86_64-w64-mingw32-windres -I src src/Zanzo.rc -O coff -o "$out/Zanzo.res.o"
"${cc[@]}" -shared src/*.cpp "$out/Zanzo.res.o" -o "$out/Zanzo.asi"
built=(Zanzo.asi)
while IFS=: read -r name sources; do  # the tests of tests/tests.txt
    [[ -z $name || $name == \#* ]] && continue
    # shellcheck disable=SC2086  # $sources is a list of files
    "${cc[@]}" -municode "tests/$name.cpp" $sources -o "$out/$name.exe"
    built+=("$name.exe")
done < tests/tests.txt
echo "compiled: ${built[*]}"

# The tests that need no Windows (tests/linux.txt), built for Linux with the sources tests.txt gives them, and run.
passed=()
while read -r name; do
    [[ -z $name || $name == \#* ]] && continue
    sources=$(sed -n "s/^$name:[[:space:]]*//p" tests/tests.txt)
    # shellcheck disable=SC2086  # $sources is a list of files
    clang++ -std=c++20 -O1 -Wall -Wextra -Wformat=2 -Werror "tests/$name.cpp" $sources -o "$out/$name.linux"
    "$out/$name.linux" > "$out/$name.linux.txt" || { cat "$out/$name.linux.txt"; exit 1; }
    passed+=("$name")
done < tests/linux.txt
echo "run on Linux: ${passed[*]:-none}"

ran=()  # a finding stops the script (set -e)
if command -v clang-format > /dev/null; then
    clang-format --dry-run --Werror src/*.cpp src/*.h tests/*.cpp
    ran+=(clang-format)
fi
if command -v clang-tidy > /dev/null; then
    clang-tidy --quiet src/*.cpp tests/*.cpp -- "${target[@]}"
    ran+=(clang-tidy)
fi
if command -v ruff > /dev/null; then
    ruff check tools
    ruff format --check tools
    ran+=(ruff)
fi
if command -v mypy > /dev/null; then
    mypy --strict tools/*.py
    ran+=(mypy)
fi
if command -v python3 > /dev/null; then  # find_fields.py's reader on good and malformed recordings
    python3 tools/find_fields_test.py > "$out/find_fields_test.txt" || { cat "$out/find_fields_test.txt"; exit 1; }
    ran+=(find_fields_test)
fi
if command -v python3 > /dev/null && python3 -c 'import numpy' 2> /dev/null; then  # make_mist.py's textures
    python3 tools/make_mist_test.py > "$out/make_mist_test.txt" || { cat "$out/make_mist_test.txt"; exit 1; }
    ran+=(make_mist_test)
fi
if command -v shellcheck > /dev/null; then
    shellcheck tools/*.sh
    ran+=(shellcheck)
fi
echo "analysed with: ${ran[*]:-nothing installed}"
