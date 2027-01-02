# Mermaid diagrams

Flowchart:

```mermaid
graph TD
  A[Start] --> B{Choice}
  B -->|yes| C(Right)
  B -->|no| D[Left]
  C --> E([Done])
  D --> E
```

Sequence:

```mermaid
sequenceDiagram
  participant A as Alice
  participant B as Bob
  A->>B: Hello Bob
  B-->>A: Hi Alice
  A->>B: How are you?
```

Pie:

```mermaid
pie title Pets
  "Dogs" : 50
  "Cats" : 30
  "Birds" : 20
```

State:

```mermaid
stateDiagram-v2
  [*] --> Idle
  Idle --> Running: start
  Running --> Idle: stop
  Running --> [*]
```

Class:

```mermaid
classDiagram
  class Animal {
    +int age
    +eat()
  }
  Animal <|-- Dog
```

## Mixed with other markdown

An ordered list next to a diagram:

1. first
2. second

> A quote with a `code` span and **bold** text.

| Kind | Keyword |
|---|---|
| flow | `graph` / `flowchart` |
| sequence | `sequenceDiagram` |
| pie | `pie` |
