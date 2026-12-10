Purpose: Host unit tests, own main, no framework, for stage 4 codegen and pe_write: test_min/rich/fold/narrow/struct/nest/arr/union/union_mix/size_of hand-build ASTs from parser.h layouts in static pools, run codegen_init/codegen_run + pe_write, byte-scan .text, check PE header/sections and fixups; union and size_of run both targets; test_union_facts checks cg_union_size/align directly.
API:
- (not listed yet; the next worker or summarizer chat fills this in)
