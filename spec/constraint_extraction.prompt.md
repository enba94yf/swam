# Prompt

## Task

Given one WebAssembly instruction name and the corresponding specification
excerpt, extract:

- prerequisite constraints `P(op)` that must hold for any spec-defined execution
- boundary predicates `B*(op)` that determine whether the instruction traps
- boundary dimensions `D(op)` used to organize boundary scenarios

The output must be a single valid JSON object, without Markdown fences and
without additional commentary.

## Input format

Provide the following two fields:

1. `INSTRUCTION`: the instruction name, for example `i32.load`
2. `SPEC_EXCERPT`: the smallest relevant excerpt from the official
   specification that defines validation and trapping conditions for the
   instruction

## Output format

Return JSON with the following keys only:

```json
{
  "instruction": "string",
  "needs_more_spec": false,
  "prerequisites": {
    "features": ["string"],
    "module_shape": ["string"],
    "execution_context": ["string"],
    "operands": ["string"]
  },
  "boundary_predicates": ["string"],
  "boundary_dimensions": [
    {
      "name": "string",
      "values": ["string"],
      "predicate": "string"
    }
  ]
}
```

Rules:

- `needs_more_spec` must be `true` if the excerpt is insufficient to determine
  any required prerequisite, predicate, or dimension.
- Use short, canonicalized predicate forms in strings, for example `ea + W <= M`
  rather than prose.
- Use `ea` for effective address, `W` for access width in bytes, and `M` for the
  current memory size in bytes, when applicable.
- When an instruction uses index-type address arithmetic, represent the
  no-wrap condition as `i_u + offset < 2^N`, where `i_u` is the base address
  interpreted as an unsigned natural number, and `N` is the index bit-width
  (typically 32 for i32-indexed memories and 64 for memory64).

## Example 1

INSTRUCTION:
`i32.load`

SPEC_EXCERPT:

- There is a default linear memory at index `0`.
- The operand stack provides a base address `i : i32`.
- The instruction has an immediate `offset : u32`.
- Base address is interpreted as an unsigned natural number `i_u`.
- Effective address is `ea = i_u + offset`.
- The access width is `W = 4`.
- Trap condition is `ea + W > M`, where `M` is current memory size in bytes.

EXPECTED OUTPUT:

{
  "instruction": "i32.load",
  "needs_more_spec": false,
  "prerequisites": {
    "features": [],
    "module_shape": [
      "Memory 0 exists and is addressable by i32 indices"
    ],
    "execution_context": [
      "Operand stack provides base address i : i32"
    ],
    "operands": [
      "i_u = unsigned(i)",
      "ea = i_u + offset",
      "W = 4",
      "M = |mem[0].bytes|"
    ]
  },
  "boundary_predicates": [
    "ea + W <= M"
  ],
  "boundary_dimensions": [
    {
      "name": "Layout",
      "values": ["INTERIOR", "BOUNDARY", "OOB"],
      "predicate": "ea + W <= M"
    },
    {
      "name": "Wrap",
      "values": ["NO_WRAP", "OVERFLOW"],
      "predicate": "i_u + offset < 2^32"
    }
  ]
}

## Example 2

INSTRUCTION:
`i32.atomic.load`

SPEC_EXCERPT:

- Shared-memory and atomic operations are enabled.
- Memory 0 is declared as shared.
- The operand stack provides a base address `i : i32`.
- The instruction has an immediate `offset : u32`.
- Base address is interpreted as an unsigned natural number `i_u`.
- Effective address is `ea = i_u + offset`.
- The access width is `W = 4`.
- Trap if `ea + W > M`, where `M` is current memory size in bytes.
- Trap if `ea mod W != 0`.

EXPECTED OUTPUT:

{
  "instruction": "i32.atomic.load",
  "needs_more_spec": false,
  "prerequisites": {
    "features": [
      "threads",
      "atomics"
    ],
    "module_shape": [
      "Memory 0 exists and is declared shared"
    ],
    "execution_context": [
      "Operand stack provides base address i : i32"
    ],
    "operands": [
      "i_u = unsigned(i)",
      "ea = i_u + offset",
      "W = 4",
      "M = |mem[0].bytes|"
    ]
  },
  "boundary_predicates": [
    "ea + W <= M",
    "ea mod W = 0"
  ],
  "boundary_dimensions": [
    {
      "name": "Layout",
      "values": ["INTERIOR", "BOUNDARY", "OOB"],
      "predicate": "ea + W <= M"
    },
    {
      "name": "Align",
      "values": ["ALIGNED", "MISALIGNED"],
      "predicate": "ea mod W = 0"
    },
    {
      "name": "Wrap",
      "values": ["NO_WRAP", "OVERFLOW"],
      "predicate": "i_u + offset < 2^32"
    }
  ]
}

## Checklist

- Feature requirements are listed under `prerequisites.features`.
- Module configuration requirements are listed under `prerequisites.module_shape`.
- Stack and local requirements are listed under `prerequisites.execution_context`.
- Operand definitions that appear in predicates are listed under `prerequisites.operands`.
- Trap-relevant guards are listed in `boundary_predicates`.
- Dimensions reflect only predicates that change the trap outcome for this
  instruction.
