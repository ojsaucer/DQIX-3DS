#include "dqix3ds/cp15.h"

#include <stddef.h>

/* One resolver and one write handler at a time. Nothing else is stored: no
 * register file, no cache state and no timing. */
static dq_cp15_resolver g_resolver;
static bool g_registered;
static dq_cp15_writer g_writer;
static bool g_writer_registered;

const char *dq_cp15_result_name(dq_cp15_result result) {
    switch (result) {
    case DQ_CP15_OK: return "ok";
    case DQ_CP15_REFUSED: break;
    }
    return "refused";
}

const char *dq_cp15_refused_name(void) { return "coprocessor"; }

bool dq_cp15_register(const dq_cp15_resolver *resolver) {
    if (resolver == NULL || resolver->access == NULL ||
        resolver->name == NULL || resolver->name[0] == '\0') {
        return false;
    }
    if (g_registered) {
        return false;
    }
    g_resolver = *resolver;
    g_registered = true;
    return true;
}

void dq_cp15_unregister(void) {
    g_registered = false;
    g_resolver.name = NULL;
    g_resolver.access = NULL;
    g_resolver.context = NULL;
}

const dq_cp15_resolver *dq_cp15_resolver_get(void) {
    return g_registered ? &g_resolver : NULL;
}

bool dq_cp15_register_writer(const dq_cp15_writer *writer) {
    if (writer == NULL || writer->record == NULL || writer->name == NULL ||
        writer->name[0] == '\0') {
        return false;
    }
    if (g_writer_registered) {
        return false;
    }
    g_writer = *writer;
    g_writer_registered = true;
    return true;
}

void dq_cp15_unregister_writer(void) {
    g_writer_registered = false;
    g_writer.name = NULL;
    g_writer.record = NULL;
    g_writer.context = NULL;
}

const dq_cp15_writer *dq_cp15_writer_get(void) {
    return g_writer_registered ? &g_writer : NULL;
}

static dq_cp15_result dispatch(dq_cp15_kind kind,
                               const dq_cp15_access *access, uint32_t *value,
                               const char **detail) {
    if (detail != NULL) {
        *detail = NULL;
    }
    if (access == NULL || value == NULL || access->kind != kind) {
        /* A mismatched kind or a missing argument is named, never guessed. */
        if (detail != NULL) {
            *detail = "argument";
        }
        return DQ_CP15_REFUSED;
    }
    if (access->cp != 15u) {
        if (detail != NULL) {
            *detail = dq_cp15_refused_name();
        }
        return DQ_CP15_REFUSED;
    }
    const char *resolver_why = NULL;
    if (g_registered) {
        uint32_t resolved = *value;
        if (g_resolver.access(g_resolver.context, access, &resolved,
                              &resolver_why) == DQ_CP15_OK) {
            *value = resolved;
            return DQ_CP15_OK;
        }
    }
    /* A write the resolver refused is offered to the write handler, which
     * records it and changes no bus/TCM state. A read never reaches it. If the
     * handler answers, the write executed and the resolver's refusal is moot. */
    if (kind == DQ_CP15_WRITE) {
        const uint32_t written = *value;
        const char *why = NULL;
        if (g_writer_registered &&
            g_writer.record(g_writer.context, access, written, &why) ==
                DQ_CP15_OK) {
            return DQ_CP15_OK;
        }
        if (g_writer_registered && detail != NULL && why != NULL) {
            *detail = why;
            return DQ_CP15_REFUSED;
        }
    }
    if (detail != NULL) {
        *detail = resolver_why != NULL ? resolver_why
                                      : (g_registered ? "resolver"
                                                      : dq_cp15_refused_name());
    }
    return DQ_CP15_REFUSED;
}

dq_cp15_result dq_cp15_read(const dq_cp15_access *access, uint32_t *value,
                            const char **detail) {
    return dispatch(DQ_CP15_READ, access, value, detail);
}

dq_cp15_result dq_cp15_write(const dq_cp15_access *access, uint32_t value,
                             const char **detail) {
    uint32_t held = value;
    return dispatch(DQ_CP15_WRITE, access, &held, detail);
}
