Status: locked v0.1 (2026-12-05)

# Backend strategy: x86_64 machine-code emission

How the pomeha compiler turns the checked program into runnable x86_64 images. Scope of this document: instruction encoding, register policy, ABI abstraction, and the two output targets, stated identically in the design docs: first target UEFI x86_64 (PE32+), second Linux x86_64 (ELF64) — UEFI as the `.efi` application with the Microsoft x64 ABI, Linux as the ELF64 executable with System V ABI. Zero dependencies in the pipeline: no assembler, no external linker, no libc, no other-language tooling. The host C toolchain builds the compiler itself; the backend's output is always a final image.

## 1. Decision: direct machine-code emission

Codegen selects instructions and encodes them directly into x86_64 bytes in per-section buffers. A fixup list is patched once after section layout, and two format writers serialize the final image. There is no textual assembly and no internal assembler module. The difference is structural, not cosmetic: between instruction selection and the emitted bytes there is no second instruction representation anywhere.

Rationale against priorities 1-2:

- Minimal memory (priority 1): an instruction exists in exactly one representation — the emitted bytes. An internal assembler would add a second instruction model, its encode state, and duplicated fixup tables.
- Speed (priority 2): encoding happens once, inline with codegen. The only post-passes are one linear fixup patch and image serialization. No assembly pass, no object files, no relocation processing, no branch relaxation loop.
- An internal assembler buys nothing here: the compiler controls instruction selection itself, so nothing needs to be parsed or re-encoded from a human-facing form. The alternative is recorded and rejected.

Consequences, explicit:

- The compiler is also the linker. Whole-program compilation in one invocation; all symbols resolved in memory; no object files, no symbol tables, no cross-image relocations.
- Branches are always rel32, so every instruction size is final at emit time and the patch pass never moves code (3.1).
- Floating point is SSE2 only (baseline on x86_64). No x87, no AVX, no VEX/EVEX encodings.
- The encoder is table-driven and small, which keeps the later self-hosting rewrite (compiler in pomeha) cheap.

## 2. Pipeline

All stages run in memory, one pass over code:

1. Emit: codegen writes the target entry stub into .text (6.2 / 7.2), then instruction bytes and static data into section buffers, recording fixups (3.2).
2. Layout: assign every section its final virtual address and file offset per target rules (6.1 / 7.1).
3. Patch: one linear walk of the fixup lists writes final values (3.3).
4. Serialize: the target writer (PE32+ or ELF64) emits headers and section contents. The image is final.

Layout facts (T61): stage 4 consumes the composite layout facts the semantic stage recorded (sema.h SemaStruct rows, published to codegen before emission) instead of recomputing the struct layout rule; the emitted bytes are identical to the previous stage-4 recomputation. The Decl-only union helpers keep the same formula as the single fallback for runs without rows (host unit tests over hand-built ASTs).

Section set, fixed on both targets: .text (code), .rodata (constants), .data (initialized writable), plus .reloc on UEFI when ABS64 fixups exist. There is no .bss: v0.1 has no zero-filled data — every global is compile-time initialized (docs/syntax.md §5). The PE writer names .rodata as .rdata; buffer contents are identical.

## 3. Instruction encoding

3.1 Encoding subset — fixed once, implemented by one table-driven encoder:

- Legacy encodings only: REX prefix (0x40-0x4F; W = 64-bit operand, R/X/B = extended reg/index/rm); mandatory prefixes 0x66/0xF2/0xF3 for SSE2 forms; opcodes from the one-byte map and the 0F two-byte map only.
- Operands: register, imm8, imm32 (sign-extended), and memory via ModRM/SIB with disp8 or disp32. RIP-relative (mod=00, rm=101) is the only indirect form for code labels and globals. Stack slots use [RSP+disp] (SIB with base RSP, no index); struct fields use any base register with disp8/disp32.
- Absolute 64-bit constants: movabs (REX.W, B8+r, imm64). Label addresses are materialized with lea RIP-relative disp32. The table fixes one encoding per operation; the encoder never picks instruction sizes dynamically.
- Branches and calls are always rel32: jmp E9, call E8, jcc 0F 8x + rel32. Fixed size means no relaxation pass and no resizes during patching. A rel8 size-reduction pass may be added later if image size ever matters (deferred).

3.2 Fixups — recorded while emitting as (section, offset, kind, target label, addend):

- REL32_BR: rel32 to a code label. Patch value: target_vaddr - (site_vaddr + 4).
- REL32_RIP: RIP-relative reference to code or data. Patch value: target_vaddr - (site_vaddr + 4) + addend (addend folds struct offsets and table indices).
- ABS64: 64-bit absolute address stored in .data/.rdata (function or data pointers kept in memory). Patch value: target_vaddr + addend.

3.3 Patching — one pass per section after layout. REL32_BR and REL32_RIP are self-relative and identical on both targets. ABS64 differs: on UEFI it resolves to the preferred ImageBase and additionally emits a DIR64 base-relocation entry (6.1) so the loader can fix it when it loads the image elsewhere; on Linux it resolves statically to the fixed ET_EXEC base (7.1).

## 4. Register policy

Fixed pools derived from the target ABI descriptor (5). Deterministic assignment; no general-purpose register allocator.

- Volatile pool (free use, never saved): every integer register the target ABI declares volatile — SysV: RAX RCX RDX RSI RDI R8 R9 R10 R11; MS x64: RAX RCX RDX R8 R9 R10 R11 (RSI and RDI are nonvolatile there). SSE: XMM0-XMM5 on both targets.
- Nonvolatile pool: allocated only for values that must live across calls; every allocated register is saved and restored exactly once in the prologue/epilogue. SysV integers: RBX R12 R13 R14 R15. MS x64 integers: RBX RDI RSI R12 R13 R14 R15; MS x64 SSE: XMM6-XMM15.
- RBP is never used as a frame pointer and is excluded from all pools. Frames are static; addressing is RSP-relative. No alloca, no dynamic stack growth.
- Frame layout, per function: the prologue pushes used nonvolatile registers in a fixed order (R15 down to R8, then RBX, then RSI/RDI where nonvolatile), then reserves one block with sub rsp, F. From the new RSP upward: outgoing call area (MS x64: 32-byte shadow space plus stack arguments; SysV: stack arguments), sized as the maximum over all calls in the function; above it, spill slots at fixed [RSP+off]; above those, saved nonvolatile registers and the return address. Stack arguments are written into the outgoing area at fixed offsets; no push-based argument passing. F is rounded so RSP stays 16-byte aligned immediately before every call.
- The direction flag is assumed clear on entry and exit of every function (ABI guarantee); the backend never sets it.

Rationale: volatile-only code has zero save/restore cost and the smallest prologues (speed, priority 2; less memory traffic, priority 1). The nonvolatile pool is used exactly when a value would otherwise be spilled to memory around every call — the cheaper choice precisely for values that survive many calls.

## 5. ABI abstraction

Codegen, the encoder and the register policy are target-independent; they read one ABI descriptor per target. Nothing else in the backend branches on the target.

Descriptor fields:

- int_arg_regs[], sse_arg_regs[] — ordered argument registers.
- arg_slots: positional (integer and SSE share the same slots — MS x64) or per-class streams (SysV).
- int_return_regs (RAX / RAX+RDX), sse_return_regs (XMM0 / XMM0+XMM1).
- large_return: hidden-pointer register (RCX on MS x64, RDI on SysV), size threshold (8 / 16 bytes); RAX receives the buffer address on both.
- shadow_space_bytes: 32 (MS x64) / 0 (SysV).
- stack_arg_base: first stack argument offset at callee entry — 40 (MS x64: 8 return address + 32 shadow space) / 8 (SysV).
- callee_saved_int[], callee_saved_sse[], and the volatile pools of section 4.
- stack_align: 16 on both targets. red_zone: 0 on both — the SysV 128-byte red zone exists but is not used, keeping one codegen path; the cost is a few single-byte instructions per function.
- entry_stub generator hook (6.2 / 7.2) and image writer hook (6.1 / 7.1).

v0.1 scope: pomeha has no floating-point values and no aggregate arguments or returns (docs/syntax.md §4.5, §10) — every v0.1 argument and return is an integer, bool or pointer, all in the integer class. The SSE and aggregate rules below are fixed now so a later proposal changes no descriptor field and no codegen path.

Aggregate rules, both ABIs: scalars travel in registers of their class (integer/pointer to integer registers, floating to SSE registers); aggregates up to the large_return threshold are classified per eightbyte, and an INTEGER/SSE mix passes in both register classes; larger aggregates are MEMORY — caller-allocated buffer plus hidden pointer. Variadic functions are not supported initially; when added, both ABIs require AL = number of vector registers used (0-4 on MS x64, 0-8 on SysV).

## 6. Target: UEFI (PE32+ .efi, Microsoft x64 ABI)

6.1 Image format — the PE writer emits, all multi-byte fields little-endian:

- DOS header, 64 bytes: "MZ" at offset 0, e_lfanew (offset 0x3C) = 0x40. PE signature "PE\0\0" at 0x40.
- COFF file header, 20 bytes: Machine 0x8664 (IMAGE_FILE_MACHINE_X64), NumberOfSections 3 or 4, TimeDateStamp 0, symbol table fields 0, SizeOfOptionalHeader 0xF0, Characteristics 0x0022 (EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE).
- Optional header, PE32+ (112 bytes) plus 16 data directories of 8 bytes each (total 0xF0): Magic 0x20B; linker version fields 0; AddressOfEntryPoint = _Start RVA; BaseOfCode = .text RVA; ImageBase default 0x10000000; SectionAlignment 0x1000; FileAlignment 0x200; all OS/image/subsystem version fields 0; Win32VersionValue 0; SizeOfImage = end of the last section's memory rounded up to SectionAlignment; SizeOfHeaders = header bytes rounded up to FileAlignment; CheckSum 0 (UEFI loaders do not verify it); Subsystem 10 (IMAGE_SUBSYSTEM_EFI_APPLICATION); 11 (EFI_BOOT_SERVICE_DRIVER) and 12 (EFI_RUNTIME_DRIVER) are valid when such images are needed later; DllCharacteristics 0; SizeOfStackReserve 0x100000, SizeOfStackCommit 0x1000, heap fields 0 — conventional values, the firmware provides its own stack; LoaderFlags 0; NumberOfRvaAndSizes 16. Data directory 5 (BaseRelocationTable) points at .reloc when present; every other directory is 0.
- Section headers, 40 bytes each, in order:
  - .text, 0x60000020 (code, execute, read).
  - .rdata, 0x40000040 (initialized data, read).
  - .data, 0xC0000040 (initialized data, read, write).
  - .reloc, 0x42000040 (initialized, read, discardable), only when ABS64 fixups exist: one base-relocation block per occupied 4-KB page — PageRVA (4 bytes), BlockSize (4 bytes, includes the 8-byte block header), then 2-byte entries (type 10 = IMAGE_REL_BASED_DIR64 in the high 4 bits, page offset in the low 12 bits). Blocks are 4-byte aligned.
- First section RVA 0x1000 (headers fit one page); raw data 0x200-aligned; a section's RVA follows the previous section's memory rounded up to SectionAlignment; SizeOfRawData is the raw bytes rounded up to FileAlignment. There is no .bss (section 2); NumberOfSections is 4 exactly when .reloc exists.
- Address independence: all internal code and data references are RIP-relative and need no relocation. Only ABS64 slots (function/data pointers stored in .data/.rdata) produce DIR64 entries. If the loader places the image at an address other than ImageBase, it applies .reloc; nothing else in the image depends on the load address.

6.2 Entry stub (_Start, emitted into .text):

- UEFI calls AddressOfEntryPoint per Microsoft x64: RCX = EFI_HANDLE image handle, RDX = EFI_SYSTEM_TABLE* system table. The entry is `main` with the fixed signature `fn main() -> i32` (docs/syntax.md §2); it declares no parameters, so the stub ignores RCX and RDX, calls `main` per MS x64 (no arguments, 32-byte shadow space) and returns the entry's i32 result in RAX as the EFI_STATUS.
- No firmware-service wrappers are generated; everything beyond the stub is program code.

6.3 Microsoft x64 rules implemented (descriptor values):

- Argument slots are positional and shared between classes: integer/pointer arguments 1-4 to RCX RDX R8 R9; floating arguments 1-4 to XMM0-XMM3, bound to the same slots — f(int a, double b, int c, double d) passes a to RCX, b to XMM1, c to R8, d to XMM3. Arguments 5+ go to the stack after the shadow space.
- Return: at most 8 bytes integer/pointer in RAX; at most 8 bytes floating in XMM0; larger aggregates: caller-allocated buffer passed as hidden first argument RCX (visible arguments shift right), RAX = buffer address.
- Shadow space: the caller places 32 bytes above the return address at every call — home area for RCX/RDX/R8/R9 — even for parameterless calls. At callee entry stack arguments begin at [RSP+40] (8 return address + 32 shadow space). The caller cleans the stack.
- 16-byte stack alignment immediately before call. No red zone. Callee-saved (nonvolatile): RBX RBP RDI RSI RSP R12 R13 R14 R15, XMM6-XMM15; volatile: RAX RCX RDX R8 R9 R10 R11, XMM0-XMM5 (RBP excluded from use, section 4).
- Variadic functions: not supported initially; when added, AL = number of XMM registers used.

## 7. Target: Linux x86_64 (ELF64 executable, System V ABI)

7.1 Image format — the ELF writer emits, all fields little-endian:

- ELF header, 64 bytes: 0x7F "ELF", EI_CLASS 2 (ELFCLASS64), EI_DATA 1 (LSB), EI_VERSION 1, e_type 2 (ET_EXEC), e_machine 62 (EM_X86_64), e_entry = _Start vaddr, e_phoff 64, e_phentsize 56, e_phnum 3, e_ehsize 64, e_flags 0, e_shentsize/e_shoff/e_shnum/e_shstrndx 0 — no section headers, no symbol tables, no debug data; the kernel needs program headers only.
- Program headers, exactly three:
  - PT_LOAD (1), p_flags 5 (R+X): file offset 0, covers ELF header, program headers, .text, .rodata; p_filesz = p_memsz. .rodata shares the RX segment (one fewer page of padding); splitting it into a read-only segment is a possible later refinement.
  - PT_LOAD (1), p_flags 6 (R+W): covers .data; p_filesz = p_memsz = .data size (there is no .bss, section 2).
  - PT_GNU_STACK (0x6474E551), p_flags 6, all other fields 0: declares a non-executable stack; without it the kernel creates an executable stack.
- Layout rule: segment starts are 0x1000-aligned in both file and memory, p_vaddr = 0x400000 + p_offset (so p_vaddr is congruent to p_offset modulo p_align), p_align = 0x1000.
- Fixed base 0x400000. No PT_INTERP, no dynamic section, no relocation tables: ABS64 slots resolve statically at patch time (3.3).

7.2 Entry stub (_Start, emitted into .text):

- At process entry RSP is 16-byte aligned and points at argc; there is no return address. The entry is `main` with the fixed signature `fn main() -> i32` (docs/syntax.md §2); it declares no parameters, so the stub reads no argc/argv/envp, calls `main` per SysV with no arguments, then invokes exit_group (RAX 231, RDI = the entry's i32 result) directly as a syscall.
- No crt0, no libc, no teardown machinery: process exit is exit_group.

7.3 System V AMD64 rules implemented (descriptor values):

- Integer/pointer arguments 1-6: RDI RSI RDX RCX R8 R9. Floating arguments 1-8: XMM0-XMM7. Integer and SSE positions count as independent streams: f(int a, double b, int c, double d) passes a to RDI, b to XMM0, c to RSI, d to XMM1. Arguments beyond the registers go to the stack.
- Return: at most 8 bytes integer/pointer in RAX; at most 8 bytes floating in XMM0; two-eightbyte aggregates in RAX+RDX / XMM0+XMM1 by eightbyte class; larger than 16 bytes: hidden RDI buffer argument, RAX = buffer address.
- Stack arguments: the first stack argument sits at the lowest address; at callee entry stack arguments begin at [RSP+8]; the caller cleans the stack.
- 16-byte stack alignment immediately before call. Callee-saved: RBX RBP R12 R13 R14 R15 and RSP (RBP excluded from use, section 4). All XMM registers volatile. MXCSR and the x87 control word are callee-saved; the compiler never changes them. The 128-byte red zone exists but is not used (section 5).

## 8. Explicit non-goals

- No object-file output, no import/export tables, no dynamic linking on either target.
- No debug information, no exception or unwind tables: the language has no exceptions and frames are static.
- No third target. Adding one means a new ABI descriptor and a new writer; encoding, registers and pipeline do not change.
