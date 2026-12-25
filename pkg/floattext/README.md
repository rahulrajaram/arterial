# floattext

Floats from decimal digits, floats from ratios, and floats to the fewest decimal digits, for Blood's `f64` and `f32`. Every result is
the float nearest to the exact value, with ties to the even fraction, rounded once. That includes subnormals.

```blood
// 6.02214076e23: the digits and the exponent come separately, so any syntax will do.
let x = match floattext.read_f64(false, "6.02214076", 23)? {
    .Float(f) => f,
    .TooLarge => 1.0 / 0.0, // your choice: here, infinity
    .TooSmall => 0.0
}
let digits: [u8; 17] = [0; 17]
let (count, point) = floattext.shortest_f64(x, mut digits)
assert std.text.from_utf8_slice(digits[0..count])? == "602214076"
assert point == 24 // 0.602214076 * 10^24
```

- `read_f64` and `read_f32` take digits, with at most one point among them, and a power of ten. They report a value that is out of range, or that is
  not zero but would round to zero, instead of returning infinity or zero. Reading a single is not the same as reading a double and
  converting it, which rounds twice.
- `ratio_f64` and `ratio_f32` take two integers as in the `bignum` package, and work space of `ratio_room` words. With a denominator of 1 they
  convert an integer.
- `shortest_f64` and `shortest_f32` give the fewest digits that read back as the same float and, among those, the nearest to it. They ignore
  the sign. Where to put the point is up to you.

Reading and ratios are worked out in whole numbers straight from the definition. Printing uses Blood's own printer; the slow, exact way is there as
`shortest_f64_by_definition`, and the tests compare them.

It depends on `bignum` and needs no capabilities.

## Test

    blood test pkg/floattext

MIT licensed.
