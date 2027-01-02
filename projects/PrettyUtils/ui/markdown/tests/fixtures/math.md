# Math rendering

Inline math like $E = mc^2$ and $\frac{a+b}{c}$ sits on the text baseline.

Display math:

$$\int_0^1 x\,dx = \frac{1}{2}$$

Sums, limits and stretchy delimiters:

$$\sum_{i=1}^{n} i^2 \quad \lim_{x \to 0} \frac{\sin x}{x} \quad \left( \frac{1}{2} \right)$$

Greek letters and relations: $\alpha, \beta, \gamma, \leq, \geq, \neq, \to$.

Nested fractions and roots: $\sqrt{x^2 + 1}$ and $\frac{\frac{a}{b}}{\frac{c}{d}}$.

Unsupported input falls back to raw TeX in code style: $\notacommand{...}$.

## Mixed with other markdown

| Symbol | Meaning |
|---|---|
| $\alpha$ | alpha |
| $\sum$ | summation |

- item with $\pi \approx 3.14159$
- **bold** and `code` next to $x_i^2$

> A quote with $\hat{x}$ and a vector $\vec{v}$.

```
code block next to math: $x^2$ stays literal here
```
