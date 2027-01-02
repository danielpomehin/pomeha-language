# Compiler Architecture

**Status:** Initial architecture proposal
**Scope:** Compiler component responsibilities, pipeline boundaries, and implementation transition

This document defines a high-level architecture for the Pomeha compiler without deciding language syntax or semantics that remain open in the language specification. The architecture is a proposed organization of compiler responsibilities, not an additional language specification.

## 1. Goals and constraints

The compiler is custom-built. Its initial implementation is written in C, and its initial native-code target is x86-64. The compiler generates native code directly; inline assembly is not a Pomeha language feature.

Compiler and generated-program design must respect these requirements:

- Generated programs must not require a mandatory Pomeha runtime.
- The resulting language and its programs must have no C dependency. C is only the implementation language of the initial compiler.
- The language has an advanced static type system and compile-time computation, but their detailed rules remain to be specified.
- Performance priorities are, in order: execution performance, memory consumption, binary size, safety, and compilation speed.

The compiler should keep the language core small and avoid making platform integrations intrinsic to the core. Linux and Windows integrations are intended as extensions.

## 2. Compilation pipeline

The logical pipeline is:

1. Source input and compilation configuration.
2. Lexing.
3. Parsing.
4. Semantic analysis.
5. Compile-time evaluation.
6. Lowering to an intermediate representation (IR).
7. IR optimization.
8. Native code generation.
9. Output emission and, where required, external linking.

The implementation may combine stages internally, but their responsibilities and observable boundaries should remain identifiable. A stage consumes a documented representation, reports diagnostics, and either produces its output or stops compilation after an unrecoverable error. The exact diagnostic format and recovery policy are unresolved.

### 2.1 Source input and configuration

The front end receives source files and compilation options and establishes the compilation unit(s) to process. It is responsible for input validation and for making source locations available to later diagnostics. The module and package model, import resolution rules, and build configuration format are unresolved.

### 2.2 Lexing

The lexer converts source text into a token stream with source-location information. It recognizes lexical units only; it does not assign program meaning or resolve names. Token categories, comments, literals, whitespace significance, and lexical error behavior depend on the unresolved syntax specification.

### 2.3 Parsing

The parser converts tokens into a structured syntax representation (for example, an abstract syntax tree). It checks grammatical structure and reports syntax errors. It must not silently decide type rules, name binding, or runtime behavior. The concrete grammar and syntax-tree schema remain unresolved until the language syntax is approved.

### 2.4 Semantic analysis

Semantic analysis checks and enriches the parsed representation using the language's approved semantic and static type rules. Its responsibilities include name and declaration analysis, type checking, and validation of constructs whose correctness can be established without executing runtime code. It produces semantic information needed by compile-time evaluation and lowering.

The exact type constructors, inference rules, generic model, effects, ownership rules, module resolution, and diagnostic guarantees are not defined here. Semantic analysis must implement those rules only after they are specified; this architecture does not select them.

### 2.5 Compile-time evaluation

The compile-time evaluator executes or resolves computations designated for compile time under the language's eventual rules. It exchanges typed or otherwise semantically validated inputs with semantic analysis and supplies evaluated results back to the compiler for subsequent analysis and lowering.

The evaluator must be a distinct responsibility from ordinary runtime code generation. Its permitted operations, interaction with types, memory model, resource limits, determinism, side effects, caching, and failure behavior are unresolved. No assumption is made here that compile-time evaluation has unrestricted access to the host environment.

### 2.6 Intermediate representation

Lowering converts validated program constructs and compile-time results into an IR suitable for optimization and native code generation. The IR is an internal compiler contract, not a user-visible language feature. It should represent the program meaning established by the front end without introducing semantics that the language specification has not approved.

The IR's form, number of levels, type of control-flow representation, memory model, debug metadata, and serialization are unresolved. The initial implementation should choose these only with the target x86-64 backend and language requirements in view.

### 2.7 Optimization

The optimizer transforms IR while preserving the program behavior defined by the language. It is responsible for optimization passes, pass ordering, and any target-aware optimization that operates at the IR level. It must not be the authority for language semantics or silently relax semantic checks.

Optimization policy should reflect the approved priority order: execution performance first, then memory consumption, binary size, safety, and compilation speed. Specific passes, optimization levels, cost models, and correctness-validation strategy remain open decisions.

### 2.8 Native code generation

The backend translates optimized IR into native machine code for the selected target. The initial target is x86-64. It owns target-specific instruction selection, register and stack use, and machine-level layout decisions required to implement the IR.

The backend must emit native code directly rather than requiring a C compilation step or a C runtime. The ABI, calling convention, object format, relocation model, debug-information format, target operating-system details, and strategy for additional architectures are unresolved. Inline assembly is not introduced as a source-language escape hatch.

### 2.9 Output emission

Output emission turns backend results into the requested build artifact. Depending on the eventual object-file and linker strategy, this stage may write object files and invoke or integrate a linker, or may use another native-output arrangement. The architecture does not yet select among these options.

The output stage is responsible for reporting file and tool failures and for ensuring that the produced artifact contains only the support required by its selected target. Existing-operating-system and standalone targets are required, but their concrete environments and artifact formats are not yet specified.

## 3. Component boundaries and data flow

The front-end boundary is source text to semantically validated program information. The compile-time evaluator participates in semantic processing but remains a separate subsystem because it has its own execution and resource policies. Lowering establishes the IR boundary. Optimization operates on IR. The backend consumes IR and target configuration and produces native-code output for the emission stage.

Representations passed between stages should have explicit ownership and lifetime rules in the implementation. Diagnostics should retain source locations where available. These are engineering interface requirements, not decisions about Pomeha's source-level ownership or memory-management semantics.

The initial implementation should favor narrow interfaces between stages so that a stage can be replaced or reimplemented without changing unrelated stages. No particular C data structure, allocation strategy, file layout, or public compiler API is mandated by this document.

## 4. Bootstrap and self-hosting

### 4.1 Initial C implementation

The first compiler is implemented in C, as required. This is a bootstrap implementation constraint only. It does not imply that Pomeha source programs link against C, that the language depends on C, or that generated programs require a C runtime.

The C compiler implementation should establish the stage boundaries in Section 2 and provide the initial x86-64 native-code path. The exact bootstrap toolchain, host platforms, build system, and minimum C language version are not specified by the available requirements.

### 4.2 Transition to a self-hosted compiler

A self-hosting compiler is a planned transition, but the approved requirements do not define its schedule or exact milestones. A safe conceptual transition is:

1. Implement enough of the Pomeha language and its compiler in C to compile an initial subset and generate native x86-64 output.
2. Implement compiler components in Pomeha as the language becomes capable of expressing them.
3. Use the established compiler to compile the Pomeha implementation of the compiler, while retaining a known-good bootstrap compiler.
4. Compare and validate successive compiler outputs and preserve a reproducible path back to the bootstrap compiler.
5. Treat the compiler as self-hosting only when a Pomeha-built compiler can reliably build the compiler implementation under the project's agreed validation process.

These are architectural transition stages, not claims that the language subset, bootstrap chain, reproducibility requirements, or validation thresholds have already been selected. The project must decide how long the C bootstrap remains supported and what evidence is required before it can be retired.

## 5. Runtime and dependency boundary

The compiler executable may use implementation facilities available to its host environment; that fact must not leak into the dependency requirements of generated Pomeha programs. The generated artifact must not require a mandatory Pomeha runtime and must not acquire a C dependency merely because the bootstrap compiler is written in C.

Facilities needed by a program must be supplied by generated native code, selected Pomeha libraries, target operating-system interfaces, or explicitly optional support components, subject to future design decisions. This document does not determine which facilities belong in libraries, which are compiler-provided, or whether optional runtime support will exist.

## 6. Unresolved architecture decisions

The following decisions remain open and must be recorded explicitly before being treated as settled:

- Source grammar, syntax-tree schema, and source/module/package organization.
- Semantic rules and the complete static type-system model.
- Compile-time evaluation semantics, permitted effects, resource limits, and memory-management behavior.
- IR structure, typing, control-flow model, number of lowering levels, and debug metadata.
- Optimization passes, levels, target-specific optimization policy, and validation strategy.
- x86-64 ABI and calling convention choices, object format, relocation model, and debug-information format.
- Linker integration and final artifact strategy for operating-system and standalone targets.
- Primary operating-system goal, supported platform list, and details of standalone environments.
- Pomeha library organization, optional runtime-support boundary, and platform extension interfaces.
- Compiler command-line interface, build configuration, diagnostics format, incremental compilation, and development-tool integration.
- Bootstrap host requirements, self-hosting milestones, reproducible-build expectations, and criteria for retiring the C bootstrap.

These questions are intentionally not answered by this document. Decisions affecting language behavior must also be reflected in the language specification. Implementation-specific decisions should be recorded as architecture decisions when made.
