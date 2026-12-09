## T64 Document composite overflow rejection
Files: docs/syntax.md
Read: -
Do: Document in docs/syntax.md next to the struct and union sections (4.6/4.7) the composite overflow rejection implemented in T62: a composite whose size or field offset exceeds the u32 offset range is rejected with a positioned error. Relies on T62 for the exact rule.
Check: -

