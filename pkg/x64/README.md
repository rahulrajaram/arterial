# x64

An x86-64 assembler for Blood. Each method appends one instruction to a buffer; labels handle jumps.
It has no dependencies and needs no capabilities.

```blood
// Sums the integers from 1 to rdi.
let a = x64.Asm.new()
let again = a.new_label()
let done = a.new_label()
a.mov_imm(.Rax, 0)
a.bind(again)
a.test(.Rdi, .Rdi)
a.jump_if(.Equal, done)
a.alu(.Add, .Rax, .Rdi)
a.alu_imm(.Sub, .Rdi, 1)
a.jump(again)
a.bind(done)
a.ret()
let code: Vec<u8> = a.finish()
```

- Memory operands are `x64.at(.Rbp, -8)` and `x64.at_index(.Rdi, .Rcx, .Eight, 0)`.
- Plain names are 64-bit. A `32` suffix is the 32-bit form, and an `8` suffix reads or writes one byte.
- An immediate or displacement that does not fit its field traps, and so does a label that is used but
  never bound, or bound twice.
- The code runs at any address, unless it uses `load_absolute`, `lea_absolute` or `call_absolute`; then `finish_at` needs to know where it will run. Use the `execmem` package, or your own memory, to run it.

It covers integer moves, arithmetic, shifts, comparisons, calls and jumps. There are no floating-point
or vector instructions yet; `raw` appends bytes for anything missing. Jumps to labels always use the
5- or 6-byte form, so instructions never move after they are emitted.

## Test

    blood test pkg/x64
    blood build x64_conformance.main -o /tmp/x64_conformance
    pkg/x64/conformance/run.sh /tmp/x64_conformance

The second check compares about 24,000 instruction forms with GNU `as`, byte for byte.

MIT licensed.
