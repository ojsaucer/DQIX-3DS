#include "dqix3ds/cp15.h"

#include <stddef.h>

/* One resolver at a time. Nothing else is stored: no register file, no cache
 * state and no timing. */
static dq_cp15_resolver g_resolver;
static bool g_registered;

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
    if (!g_registered) {
        if (detail != NULL) {
            *detail = dq_cp15_refused_name();
        }
        return DQ_CP15_REFUSED;
    }
    uint32_t resolved = *value;
    const char *why = NULL;
    if (g_resolver.access(g_resolver.context, access, &resolved, &why) !=
        DQ_CP15_OK) {
        if (detail != NULL) {
            *detail = why != NULL ? why : "resolver";
        }
        return DQ_CP15_REFUSED;
    }
    *value = resolved;
    return DQ_CP15_OK;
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
