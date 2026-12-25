# bignum

Exact integers of any size for Blood, on memory you provide. It allocates nothing, has no dependencies and needs no capabilities.
The operations are those of Common Lisp: division rounds in four ways, and negative integers behave as two's complement in bit operations.

```blood
// 30 factorial, in place of a buffer that a language runtime would own.
let product: [u64; 4] = [1, 0, 0, 0]
let n: u64 = 1
for i in 2..31u64 {
    let out: [u64; 4] = [0; 4]
    n = bignum.multiply(product[0..n], [i], mut out)
    product = out
}
let text: [u8; 80] = [0; 80]
let work: [u64; 4] = [0; 4]
let length = bignum.print(product[0..n], 10, mut text, mut work)
assert std.text.from_utf8_slice(text[0..length])? == "265252859812191058636308480000000"
```

- **An integer** is a slice of 64-bit words, lowest first, in two's complement and as short as possible. Zero is `[0]`, and `[x.to_u64()]` is the
  integer `x: i64`.
- **Room.** Each operation writes its result into `out` and returns the number of words used. `add_room`, `multiply_room`, `quotient_room` and so on
  say beforehand how much it can need, from the lengths of the operands. The words after the result hold nothing useful.
- **Work space** is passed separately where an operation needs any; its documentation says how much.
- **Checks.** Too little room, an operand that is not as short as possible, and division by zero trap. In a *library* build of Blood, a trap
  returns 0 to the C caller instead of ending the program, so check `blood_last_trap_code()` there.

| | |
| --- | --- |
| Order | `compare`, `is_negative`, `is_shortest` |
| Arithmetic | `add`, `subtract`, `negate`, `multiply`, `divide` (`Floor`, `Ceiling`, `Truncate`, `Round` to even), `gcd` |
| Bits | `logic` (the ten operations from `And` to `Xor`), `complement`, `shift_left`, `shift_right`, `bit`, `count_bits`, `bit_length` |
| Text | `read` and `print`, in radix 2 to 36 |

Multiplying, dividing, `gcd`, `read` and `print` take time proportional to the square of the length: a few milliseconds at 1,024 words.

## Test

    blood test pkg/bignum

MIT licensed.
