#!/usr/bin/env bash
# SPDX-License-Identifier: MPL-2.0
# tools/cpu/test_calls.sh: calls with stack arguments, guest calls inside traps and host imports,
# and guest code rewritten while it runs (tests/test_calls.c), translated and interpreted.
set -euo pipefail
cd -- "$(dirname -- "$0")/../.."
D=${BB_DEPS:-deps}
mkdir -p out
# The guest's code: x86-64, linked for its references and taken out of the file (never run natively).
clang -arch x86_64 -shared tests/calls_guest.S -o out/calls_guest.dylib
segedit out/calls_guest.dylib -extract __TEXT __text out/calls_guest.bin
clang -arch arm64 -O2 -std=gnu11 -I"$D/include" -Wl,-undefined,dynamic_lookup -shared tests/recomp_calls.c \
    -o out/recomp_calls.dylib
clang -arch arm64 -O2 -g -std=gnu11 -Wall -Wextra -Wno-unused-parameter -I"$D/include" tests/test_calls.c src/cpu/*.c \
    src/cpu/hostcall.S "$D/lib/libZydis.a" "$D/lib/libZycore.a" -o out/test_calls
echo "== interpreter"; BB_JIT=0 out/test_calls out/calls_guest.bin out/recomp_calls.dylib
echo "== JIT"; out/test_calls out/calls_guest.bin out/recomp_calls.dylib
