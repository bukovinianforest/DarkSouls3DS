Lua 5.0.3 from https://www.lua.org/ftp/lua-5.0.3.tar.gz
SHA-256: 1193a61b0e08acaa6eee0eecf29709179ee49c71baebc59b682a25c3b5a45671
License: MIT (LICENSE). Core, auxiliary, base, table and math library sources only.

Local changes: Instruction is uint32-sized unsigned int; the binary loader reads
4/8-byte serialized string lengths independently of host size_t; allocations per
Lua state are capped at 9 MiB (6 until 2026-12-22). DSR chunks have 8-byte size_t and 4-byte instructions.
The adapter executes original bytecode, not decompiler output. This preserves
Lua 5.0 numeric-for semantics (assignments to the loop variable affect iteration).
The native library supplied by devkitPro is 5.1 and cannot execute these chunks.

Two upstream undefined-behavior issues found by UBSan are corrected: bootstrap
of the default metatable initializes its pointer before first use, and the
nullable GC-to-upvalue conversion checks NULL before taking a union-member address.
