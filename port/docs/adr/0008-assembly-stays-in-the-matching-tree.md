---
status: accepted (2026-12-04)
---
# Hand-written assembly keeps its place; the port has C equivalents of its own

A function that is proven hand-written stays a `.s` file with its proof in `conker/src`. Each routine that the port
needs has a C equivalent in the port's directory, with a test that compares its results with the original routine in the
emulator. Hardware-only assembly (exceptions, paging, boot) has no equivalent. The platform layer satisfies the checks
that read values (the boot chip id, boot-code words). The six code-sum checks cannot pass in a native build and are
switched off by counted port edits.
