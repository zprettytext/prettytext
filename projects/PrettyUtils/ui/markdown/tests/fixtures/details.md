# Details / summary

The disclosure triangle is a small square in the left gutter, centred on the
first summary line. Clicking **the triangle** toggles the section; clicking the
rest of the summary row does not (so the summary text stays selectable).

<details><summary>Collapsed by default example</summary>

Hidden paragraph one.

Hidden paragraph two with **bold**, `code` and a [link](https://example.com).

- hidden item a
- hidden item b

</details>

<details open><summary>Open example with more content</summary>

### A heading inside the region

| col | value |
|---|---|
| x | 1 |
| y | 2 |

```cpp
int main() { return 0; }
```

</details>

A trailing paragraph, so the surrounding block spacing can be checked too.

## A region that spans markdown blocks

md4c ends a raw-HTML block at the first blank line, so the markdown below
arrives as separate blocks; they are folded back into the region.

<details><summary>Region with markdown content</summary>

> A blockquote inside the collapsible region.

- list item inside
- another item

</details>

Done.
