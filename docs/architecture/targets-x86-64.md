# Initial x86-64 Targets and Binary Conventions

**Status:** Initial target architecture specification; platform and ABI selections identified as proposed conventions where approval is still required.

## 1. Purpose and scope

This document defines the initial x86-64 target family for Pomeha and separates hosted operating-system outputs from standalone UEFI outputs. It records the binary and calling-convention distinctions that the compiler backend and output stage must account for. It does not settle language semantics, the complete supported-platform list, or unresolved compiler architecture choices.

The initial compiler is implemented in C, but generated Pomeha programs must not depend on C or a mandatory Pomeha runtime. The compiler generates native machine code directly. Inline assembly is not a Pomeha language feature.

The target family has three distinct target environments:

- **Hosted Linux x86-64:** a program runs under a Linux operating system and uses explicitly selected Linux interfaces or Pomeha extensions.
- **Hosted Windows x86-64:** a program runs under a Windows operating system and uses explicitly selected Windows interfaces or Pomeha extensions.
- **Standalone x86-64 UEFI:** a program runs in the UEFI firmware environment, without assuming that a general-purpose operating system is present.

These are separate target configurations. A shared x86-64 instruction-selection backend may serve them, but the ABI, binary format, entry-point contract, linking, and available system interfaces are target-specific. A single executable format or calling convention must not be assumed for all three.

## 2. Common x86-64 machine target

The common backend target is the x86-64 architecture in 64-bit mode. Target configuration must identify the exact platform ABI and environment in addition to the instruction-set architecture.

The backend is responsible for native instruction selection, register allocation, stack-frame construction, machine-level data layout, and target-appropriate relocation and symbol emission. It must preserve the semantics established by the language front end and IR; this document does not define those semantics.

The following machine properties are relevant to target implementation:

- General-purpose registers are 64-bit in 64-bit mode, with narrower register views available where required by generated code.
- The architecture is little-endian for ordinary scalar memory representation.
- Floating-point and vector code generation must follow the selected target's guaranteed instruction-set baseline and ABI rules.
- Stack alignment, preserved and volatile registers, argument classification, return-value classification, and special-purpose register use are ABI properties, not universal properties of the x86-64 instruction set.

The exact minimum ISA level and permitted extensions (including the baseline for SSE/AVX and any feature-detection or multiversioning policy) require approval. The compiler must not emit instructions beyond the selected target baseline unless the build configuration explicitly selects a stronger requirement.

## 3. Hosted Linux x86-64

### 3.1 Environment and binary conventions

The conventional native Linux x86-64 environment uses ELF64 binaries and the System V AMD64 ABI. These are the proposed initial conventions for a Linux GNU/Linux-style hosted target, not a claim that every x86-64 Linux environment or toolchain has been approved as supported.

Under this convention, the compiler and linker interface must account for ELF sections and segments, symbols, relocations, dynamic linking where selected, and the platform's process-entry contract. The System V AMD64 calling convention includes its own argument and return-value classification, register-preservation rules, stack alignment, and red-zone rules. In particular, its conventional integer/pointer argument registers begin with RDI, RSI, RDX, RCX, R8, and R9; the ABI's complete classification rules, not this abbreviated list, govern all calls.

Linux system calls are distinct from ordinary function calls under the System V AMD64 ABI. If direct system-call support is provided, its register and syscall-number conventions must be implemented as a separate operating-system interface. Pomeha libraries or extensions may instead call selected system libraries through their declared ABI. The language core must not make Linux interfaces intrinsic merely because Linux is an initial hosted target.

### 3.2 Runtime and linking boundary

A Linux executable may use operating-system facilities and selected external libraries, but it must not require a mandatory Pomeha runtime or acquire a C-language dependency. The output strategy may use object files and an external linker or another native-output arrangement; that strategy remains an implementation decision.

The compiler must distinguish static and dynamic linking choices, startup code, dynamic-loader requirements, and library dependencies in the target configuration. No default linking mode or required C library is established by this document.

## 4. Hosted Windows x86-64

### 4.1 Environment and binary conventions

The conventional native Windows x86-64 environment uses the PE/COFF executable and object formats and the Microsoft x64 ABI. These are the proposed initial conventions for a Windows hosted target, subject to approval of the supported Windows toolchain and platform set.

The Microsoft x64 calling convention differs from the System V AMD64 ABI. Its first four integer or pointer argument positions use RCX, RDX, R8, and R9; it also defines a caller-provided 32-byte shadow space, stack alignment, register-preservation rules, and argument/return classification. The full ABI rules govern calls, including floating-point and aggregate arguments. The System V register and stack rules must not be reused for Windows calls.

The PE/COFF output path must account for Windows sections, symbols, relocations, imports/exports, and the selected executable or object type. Windows process startup and interaction with operating-system APIs are separate from the UEFI firmware entry contract.

### 4.2 Runtime and linking boundary

Windows-targeted programs may use selected Windows system interfaces and Pomeha extensions. They must not require a mandatory Pomeha runtime or a C dependency. The compiler's choice of linker, import-library handling, startup support, static or dynamic linking, and debug-information format remains open.

## 5. Standalone x86-64 UEFI

### 5.1 Environment and binary conventions

Standalone x86-64 UEFI is a firmware target, not a hosted Linux or Windows target. It must not assume a process environment, operating-system services, or hosted C runtime. The conventional x86-64 UEFI image format is PE32+; the UEFI x64 procedure-call convention is based on the Microsoft x64 calling convention. The compiler must follow the applicable UEFI specification and firmware interface requirements rather than treating an ordinary Windows application as a UEFI image.

The output path must account for UEFI image headers and sections, relocation requirements, image entry point, and the firmware's image-loading and invocation contract. Calls through UEFI Boot Services and Runtime Services use firmware-defined interfaces and must be represented with the correct ABI and data layouts. Firmware service availability and lifecycle constraints differ from hosted operating-system APIs.

### 5.2 Standalone boundary

A UEFI target executes before or independently of a general-purpose operating system. The compiler must not inject hosted Linux or Windows startup code, imports, or assumptions into this target. It must not require a mandatory Pomeha runtime or C runtime. Any support code needed for initialization, memory handling, diagnostics, or firmware interaction must be supplied by generated native code or explicitly selected Pomeha components, subject to future design approval.

This target definition does not yet select whether the first deliverable is a UEFI application, boot service driver, runtime driver, or another UEFI image class. Nor does it define a bootloader, kernel, graphics, filesystem, or hardware-driver framework.

## 6. Cross-target implementation requirements

The compiler's target description must keep at least the following properties explicit rather than deriving them from the x86-64 architecture name alone:

- Operating environment: hosted Linux, hosted Windows, or standalone UEFI.
- Object and final-image format, including required image class where applicable.
- ABI and calling convention, including argument/return classification and preserved/volatile registers.
- Stack alignment, caller/callee stack responsibilities, and red-zone or shadow-space behavior.
- Symbol naming, visibility, import/export, and relocation rules.
- Entry-point and startup contract.
- External linker and library integration, if any.
- Debug-information and unwind requirements, where supported.
- Guaranteed instruction-set baseline and optional extensions.

The backend may share implementation between targets only where the relevant machine behavior is genuinely common. ABI lowering, object emission, startup, and system-interface integration must remain target-aware. Cross-target calls or linking between incompatible ABIs must not be assumed to work without an explicit interoperable interface.

## 7. Decisions requiring approval

The following choices remain unresolved in the approved project context and must be recorded before they become fixed project commitments:

1. **Supported platform matrix:** the exact Linux distributions/ABIs, Windows versions and toolchains, and UEFI specification revisions and firmware environments to support.
2. **Linux ABI and binary policy:** confirmation of ELF64 and System V AMD64 as the initial Linux conventions; supported dynamic loaders, object variants, relocation models, and static/dynamic linking policy.
3. **Windows ABI and binary policy:** confirmation of PE/COFF and Microsoft x64 as the initial Windows conventions; minimum Windows version, linker/toolchain integration, import-library policy, and static/dynamic linking policy.
4. **UEFI image class and version:** application versus driver or another image class, supported UEFI revision, entry-point contract, and required firmware services.
5. **ISA baseline:** minimum x86-64 level and guaranteed SIMD features, optional extensions, CPU feature detection, and any target-specific optimization policy.
6. **Data and binary layout:** Pomeha type layout, aggregate passing, alignment guarantees, bit-field or packed-layout facilities if any, and interoperability guarantees. These must follow approved language semantics and target ABI rules rather than be inferred here.
7. **Linking and artifacts:** whether the compiler emits relocatable object files, links internally or invokes external linkers, and the exact artifact types produced for each target.
8. **Startup and support components:** the amount of target-specific startup code, optional runtime support, exception/unwind support, TLS, and initialization/finalization facilities, if any.
9. **Debug and diagnostics integration:** debug-information format, symbol format, unwind metadata, and debugger/toolchain interoperability for each target.
10. **System interfaces and libraries:** the supported Linux and Windows extension APIs, UEFI service bindings, and the boundary between Pomeha libraries and any optional support components.

Until these decisions are approved, the conventions described above are target-planning baselines and must not be interpreted as a complete compatibility guarantee. The target specification should be updated when the project records those decisions.
