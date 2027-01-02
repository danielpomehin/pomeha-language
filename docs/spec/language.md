# Pomeha Language Specification

**Status:** Initial specification  
**Scope:** Approved project requirements and explicitly unresolved design decisions

This document records the language requirements currently approved for Pomeha. It is not a complete grammar or implementation contract. Where the available requirements do not determine a design, this specification marks the matter as unresolved rather than selecting behavior by assumption.

## 1. Purpose and scope

Pomeha is a general-purpose programming language. It is intended to support both software targeting existing operating systems and standalone software targets.

The language is intended to have a small core, an advanced static type system, compile-time computation, and a complete development ecosystem. Pomeha libraries are a project constraint and are expected to form part of the language ecosystem.

The primary operating-system goal is an approved requirement, but the particular operating system is not identified in the available project context. The supported platform list is also unresolved.

## 2. Design priorities

The approved priority order is:

1. Maximum execution performance.
2. Memory consumption.
3. Binary size.
4. Safety.
5. Compilation speed.

These priorities guide trade-offs in language and implementation design. They do not, by themselves, prescribe particular algorithms, representations, guarantees, or optimization levels. Those details require separate design decisions.

## 3. Language core and programming model

### 3.1 Small core

The language must have a small core. The precise boundary between core language features, standard facilities, and libraries remains to be specified.

### 3.2 Static type system

Pomeha must provide an advanced static type system. The requirements do not yet define its type constructors, inference rules, subtyping or equivalence model, generics, effects, ownership rules, or diagnostics. These are open design decisions.

### 3.3 Memory management

Compile-time memory management is the preferred direction and is an approved constraint. The exact model is unresolved, including how allocation is expressed, what is evaluated or decided at compile time, how resources are released, and whether any runtime-managed allocation facilities are permitted as optional libraries.

### 3.4 Compile-time computation

The language must support compile-time computation. Its evaluation model, permitted operations, interaction with the type system, resource limits, determinism, diagnostics, and boundary between compile-time and runtime execution require design decisions.

### 3.5 Runtime

A mandatory runtime must not be required. Programs must be able to target environments without depending on a language runtime being present. This does not decide whether optional runtime libraries or runtime support for selected facilities may be provided.

## 4. Compilation and code generation

Pomeha will use a custom compiler. The initial compiler implementation is to be written in C; this is an implementation constraint and does not make C a dependency of the resulting language.

The compiler must generate native code directly. The initial target architecture is x86-64.

Inline assembly is not permitted as a language feature. This specification does not define the compiler's internal architecture, intermediate representation, object-file strategy, linker integration, ABI, or exact native-code generation pipeline.

The resulting language must have no C dependency. This constraint is distinct from the approved use of C to implement the initial compiler.

## 5. Libraries and integrations

Pomeha libraries are a project constraint. Linux and Windows integrations are intended to be provided as extensions rather than making them part of the small language core.

The exact library organization, package and module model, standard-library scope, extension mechanism, and operating-system API bindings are unresolved.

## 6. Targets and ecosystem

The development ecosystem is required to be complete. Pomeha must support targets for existing operating systems and standalone software.

The precise meaning and supported set of existing operating systems, the standalone target environments, platform-specific capabilities, and the tools that constitute the complete ecosystem have not yet been specified.

## 7. Implementation constraints

The following constraints are approved:

- The initial compiler implementation is in C.
- The resulting language has no C dependency.
- Native code is generated directly.
- The initial code-generation target is x86-64.
- Inline assembly is not part of the language.
- A mandatory runtime is not required.
- The project is distributed under the MIT License.

The license requirement is recorded here as project context; this task does not define or modify license files.

## 8. Approved requirements and unresolved decisions

### 8.1 Approved

The following are treated as approved requirements in the available project context:

- General-purpose language.
- Priority order: execution performance, memory consumption, binary size, safety, then compilation speed.
- Small language core.
- Preference for compile-time memory management.
- Advanced static type system.
- Compile-time computation.
- No mandatory runtime.
- No inline assembly.
- Pomeha libraries.
- Custom compiler, initially implemented in C.
- No C dependency in the resulting language.
- Direct native code generation, initially targeting x86-64.
- Linux and Windows integrations as extensions.
- Support for existing operating-system targets and standalone software targets.
- Complete development ecosystem.
- MIT License.

### 8.2 Unresolved

The following decisions are not settled by the available approved requirements and must not be inferred from this document:

- Concrete syntax, grammar, surface notation, keywords, punctuation, and formatting conventions.
- Detailed semantics and evaluation order.
- Type-system rules and the exact meaning of “advanced”.
- Compile-time computation semantics and restrictions.
- Compile-time memory-management model and its guarantees.
- Optional runtime support, if any, and the boundary between language, libraries, and runtime.
- Core-versus-library feature boundary.
- Pomeha library organization and distribution model.
- Compiler architecture, intermediate representation, linker and ABI strategy.
- The primary operating system and complete supported-platform list.
- Additional target architectures beyond the initial x86-64 target.
- The detailed IDE, debugger, build, package, testing, documentation, and other development-tool capabilities.

A decision on any item above should be recorded as an explicit design decision before it is treated as part of the language specification.

## 9. Change control

This document distinguishes approved requirements from unresolved design decisions. New syntax, semantics, platform commitments, guarantees, or implementation mechanisms must not be treated as approved solely because they appear as examples or possibilities in later discussion. Update this specification when those decisions are explicitly made.
