# Keystone (prebuilt static library)

| | |
|---|---|
| Upstream | <https://github.com/keystone-engine/keystone> |
| Authors | Nguyen Anh Quynh and the Keystone contributors; the assembler core is LLVM's MC layer (LLVM Team, University of Illinois at Urbana-Champaign) |
| License | GNU GPL **version 2 only** ([COPYING](COPYING)) with the Keystone FOSS License Exception ([EXCEPTIONS-CLIENT](EXCEPTIONS-CLIENT)); the LLVM-derived code is under the University of Illinois/NCSA license ([LICENSE-LLVM.TXT](LICENSE-LLVM.TXT)), the regex code under the OpenBSD/Henry Spencer license ([COPYRIGHT.regex](COPYRIGHT.regex)) |
| Version | 0.9.2 API (`KS_VERSION_EXTRA 2`) from upstream `master`; most likely commit `fb92f32` (2023-05-20), the head of `master` from 2023-05-20 until 2026-07-18 |
| Files here | `include/keystone/*.h` (upstream headers; `keystone.h` has upstream's `#include <stdlib.h>` and `#include <stdio.h>` removed), `lib/libkeystone.a` |
| `libkeystone.a` SHA-256 | `cae97fd163a6c966c2871563dbdf56889c8a99678da5cf285b0ddfa98897f22e` |
| Used by | `source/util/source/cheats/cheat_engine_parser_shnext.c` only: `ks_open(KS_ARCH_X86, KS_MODE_64)` + `ks_asm` assemble the x86-64 text of ShnExt cheat files. Linked into `util.elf`, which is embedded in the release ELF. |

Keystone's own README states the license as "Version 2 of the GNU General
Public License (GPLv2). (I.e. Without the "any later version" clause.)".
This copy of Keystone may be distributed under the FOSS License Exception in
[EXCEPTIONS-CLIENT](EXCEPTIONS-CLIENT) (this sentence is the FOSS Notice the
exception asks for).

## Where the archive came from

OnionHEN added the archive in commit `de590a5e` (2026-07-10, "replace
CheatManager with flat-file cheat engine") without a build recipe. What the
archive itself shows:

- 83 objects, x86-64 ELF, built for the PS5 payload SDK: FreeBSD libc
  (`__error`) and LLVM libc++ (`std::__1`), X86 target only (no ARM, MIPS,
  PPC, SPARC, SystemZ, Hexagon or RISC-V objects), libraries only (no
  `kstool`).
- Compiler: `Ubuntu clang version 18.1.8 (++20240731024944+3b5b5c1ec4a3-1~exp1~20240731145000.144)`,
  the apt.llvm.org build of clang 18.
- The headers match upstream `master` after the RISC-V commits of 2023;
  the archive predates the 2026-07-18 upstream commit `0d9567f`.

## Building it from source

The build does not need the prebuilt archive: the commands below, run in the
repository's Docker image (`aniketoshen-build:local`, PS5 payload SDK in
`/opt/ps5-payload-sdk`), build a `libkeystone.a` with exactly the same 83
objects (checked on 2026-11-08). The objects are not byte-identical to the
committed archive: that one was built with clang 18.1.8 and unknown
optimisation flags, the image has Ubuntu's clang 18.1.3.

```bash
git clone https://github.com/keystone-engine/keystone.git
cd keystone
git checkout fb92f32
mkdir build && cd build
"$PS5_PAYLOAD_SDK/bin/prospero-cmake" -G "Unix Makefiles" \
  -DCMAKE_BUILD_TYPE=Release \
  -DBUILD_SHARED_LIBS=OFF \
  -DBUILD_LIBS_ONLY=ON \
  -DLLVM_TARGETS_TO_BUILD=X86 \
  -DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY \
  -DHAVE_CXX_ATOMICS_WITHOUT_LIB=ON \
  -DHAVE_CXX_ATOMICS64_WITHOUT_LIB=ON \
  ..
make -j8 keystone
cp llvm/lib/libkeystone.a /path/to/repo/third_party/keystone/lib/
```

`CMAKE_TRY_COMPILE_TARGET_TYPE` and the two `HAVE_CXX_ATOMICS*` values are
needed because LLVM's configure checks try to link a host program, which a
PS5 payload toolchain cannot do.

The host unit tests do not use this archive; they link the `libkeystone.so`
from the `keystone-engine` Python wheel (see the repository `Dockerfile`).
