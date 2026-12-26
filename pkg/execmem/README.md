# execmem

Memory for code generated at run time, for Blood on x86-64 Linux.

```blood
provide { std.Unsafe } { provide { execmem.Sys } {
    let code = execmem.Region.new(65536)?
    // lea rax, [rdi+rsi]; ret
    let add = code.install([0x48u8, 0x8d, 0x04, 0x37, 0xc3])?
    assert execmem.call(add, 40, 2, 0) == 42
    code.close()
} }
```

- **Never writable and executable at once.** The region is mapped twice: code is written through one
  view and runs through the other.
- **Reuse.** `mark` then `rewind` drops everything installed in between; `keep` ends a mark and drops
  nothing. Marks nest, and using one that has ended traps. Installing into reused space makes the
  processor discard the old instructions first.
- **Data beside the code.** `Region.with_data` also reserves writable memory that ends where the code starts, and
  `next` tells where the next code will go. So code can reach its data relative to itself.
- **Code made earlier.** `install_from` copies code from an address and fills in its distances to what lies around it.
- `install` fails with `Error.Full` when there is no room, and leaves the region as it was.

Running generated code is unsafe: `call` trusts the address and the code. Installing and calling are
meant for one thread at a time. After `fork`, parent and child share the same code memory.

## Use it

The package calls the C library, so Blood asks for permission in two places in your `package.blood`:

```blood
Package {
    name: "app"
    entry: "app.main"
    deps: [Dep { name: "execmem", allow_ffi: true }]
    ffi: Ffi {}
}
```

## Test

    blood test pkg/execmem

MIT licensed.
