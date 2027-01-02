; JSON highlight query (PrettyUtils override).
;
; The syntax service resolves overlaps with "later pattern wins", so the
; key capture is listed after the generic (string) capture to override it for
; object keys. The tree-sitter-json upstream file has them in the other order,
; which (under that rule) would color keys like ordinary strings.
(string) @string
(number) @number
[
  (null)
  (true)
  (false)
] @constant.builtin
(escape_sequence) @escape
(comment) @comment
(pair key: (_) @property)
