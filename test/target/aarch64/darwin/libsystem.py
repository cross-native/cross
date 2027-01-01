# Copyright (C) 2026 Cross contributors
# SPDX-License-Identifier: GPL-3.0-or-later
"""Link the complete example from the manual with a minimal SDK stub."""
from pathlib import Path
import shutil
import sys

sys.dont_write_bytecode = True
from objects import Object, run

cc, assembler = sys.argv[1:3]
if not shutil.which("ld64.lld"):
    sys.exit(77)
manual = Path(__file__).resolve().parents[4] / "doc/invoke.md"
block = manual.read_text().split("### Linking on Apple Silicon\n")[1]
Path("hello.x").write_text(block.split("```text\n")[1].split("```")[0])
Path("libSystem.tbd").write_text("""--- !tapi-tbd
tbd-version: 4
targets: [ arm64-macos ]
install-name: '/usr/lib/libSystem.B.dylib'
exports:
  - targets: [ arm64-macos ]
    symbols: [ _puts, dyld_stub_binder ]
...
""")
target = "aarch64-apple-darwin"
run(cc, "-target", target, "-c", "hello.x", "-o", "hello.o")
run(cc, "-target", target, "-S", "hello.x", "-o", "hello.s")
run(assembler, "-target", target, "hello.s", "-o", "via.o")
assert Path("hello.o").read_bytes() == Path("via.o").read_bytes()
assert "_puts" in Object("hello.o").symbols
run("ld64.lld", "-arch", "arm64", "-platform_version", "macos", "11.0", "11.0",
    "-e", "_main", "-o", "hello", "hello.o", "-L.", "-lSystem")
image = Path("hello").read_bytes()
assert b"/usr/lib/libSystem.B.dylib\0" in image and b"Hello from Cross on Apple Silicon!\0" in image
