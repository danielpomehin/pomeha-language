#ifndef POMEHA_COMPILER_DIAGNOSTIC_H
#define POMEHA_COMPILER_DIAGNOSTIC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Source locations use one-based line and column numbers. Byte offsets are
 * zero-based from the beginning of the source file.
 *
 * The file string is borrowed: its storage must remain valid for as long as
 * any position or span referring to it is used.
 */
typedef struct PomehaSourcePosition {
    const char *file;
    uint32_t line;
    uint32_t column;
    size_t byte_offset;
} PomehaSourcePosition;

/* A half-open source range: start is included and end is excluded. */
typedef struct PomehaSourceSpan {
    PomehaSourcePosition start;
    PomehaSourcePosition end;
} PomehaSourceSpan;

typedef enum PomehaDiagnosticSeverity {
    POMEHA_DIAGNOSTIC_NOTE = 0,
    POMEHA_DIAGNOSTIC_WARNING,
    POMEHA_DIAGNOSTIC_ERROR,
    POMEHA_DIAGNOSTIC_FATAL
} PomehaDiagnosticSeverity;

/*
 * A diagnostic message is borrowed for the duration of the callback only.
 * Consumers that need to retain it must make their own copy.
 */
typedef struct PomehaDiagnostic {
    PomehaDiagnosticSeverity severity;
    PomehaSourceSpan span;
    const char *message;
} PomehaDiagnostic;

/* Receives a diagnostic and caller-owned context. */
typedef void (*PomehaDiagnosticHandler)(
    void *user_data,
    const PomehaDiagnostic *diagnostic
);

/*
 * A reporter is a lightweight callback interface. A null handler disables
 * reporting; user_data is passed through unchanged.
 */
typedef struct PomehaDiagnosticReporter {
    PomehaDiagnosticHandler handler;
    void *user_data;
} PomehaDiagnosticReporter;

/*
 * Dispatches a diagnostic to reporter->handler when both are non-null.
 * The diagnostic and its message need remain valid only for this call.
 */
void pomeha_diagnostic_report(
    const PomehaDiagnosticReporter *reporter,
    const PomehaDiagnostic *diagnostic
);

#ifdef __cplusplus
}
#endif

#endif /* POMEHA_COMPILER_DIAGNOSTIC_H */
