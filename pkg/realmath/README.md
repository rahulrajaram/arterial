# realmath

Exponentials, logarithms, circular and hyperbolic functions and their inverses, powers and square roots, for Blood's `f64` and `f32`. The arguments are
ratios of integers of any size. Every result is the float nearest to the exact value, with ties to the even fraction, rounded once.

```blood
// sin 1/2, and 8 to the power of 1/3
let a = match realmath.value_f64(.Sin, [1u64], [2u64]) { .Float(x) => x, _ => 0.0 }
let b = match realmath.power_f64([8u64], [1u64], [1u64], [3u64]) { .Float(x) => x, _ => 0.0 }
assert a == 0.479425538604203 && b == 2.0
```

- `value_f64` and `value_f32` take a `Function` and a ratio. A single isn't the double rounded again, which can be the wrong neighbour.
- `power_f64`, `log_f64` (to any base) and `root_f64`, and the same for `f32`, also take arguments whose result is rational, exactly halfway between two floats too.
- The answer is `Float`, `TooLarge`, or `TooSmall` for what is not zero but would round to zero. `Undecided` is for a value that 16,384 bits don't tell apart from the middle between
  two floats; no argument that gives it is known, but for logarithms whose check in whole numbers would be too long.
- Each function says which arguments it takes. Where the value of `value_f64` is rational, such as at 0, the answer is the caller's. So are signs: most of them take
  arguments that aren't negative.

It works with intervals: every step rounds outwards, so the true value always lies between two bounds. If both have the same nearest float, that is the answer. If not, the work
is done again with twice the bits. No error bound has to be believed, only that each step rounds the right way.

The tests compare with values from a program of its own, which uses other formulas and more bits.

It depends on `bignum` and `floattext` and needs no capabilities.

## Test

    blood test pkg/realmath

MIT licensed.
