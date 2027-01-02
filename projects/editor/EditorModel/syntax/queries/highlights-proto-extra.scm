; Appended after the upstream proto query (later patterns win).
; The upstream query leaves the proto2 keywords, field/enum/oneof names and
; `stream` uncaptured.

[
  "stream"
  "optional"
  "required"
  "map"
  "extend"
  "extensions"
  "group"
  "weak"
  "public"
] @keyword

(field (identifier) @variable.member)
(map_field (identifier) @variable.member)
(oneof (identifier) @variable.member)
(oneof_field (identifier) @variable.member)
(enum_field (identifier) @constant)
(option (identifier) @variable.member)
