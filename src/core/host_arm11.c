#include "dqix3ds/host_arm11.h"

#include <stddef.h>

static dq_host_arm11_ops g_ops;
static void *g_context;
static bool g_installed;
static unsigned g_applies;

bool dq_host_arm11_install(const dq_host_arm11_ops *ops, void *context) {
    if (ops == NULL || ops->apply == NULL || ops->name == NULL ||
        ops->name[0] == '\0') {
        return false;
    }
    if (g_installed) {
        return false;
    }
    g_ops = *ops;
    g_context = context;
    g_installed = true;
    return true;
}

void dq_host_arm11_uninstall(void) {
    g_installed = false;
    g_context = NULL;
    g_ops.name = NULL;
    g_ops.apply = NULL;
}

const dq_host_arm11_ops *dq_host_arm11_ops_get(void) {
    return g_installed ? &g_ops : NULL;
}

bool dq_host_arm11_apply(const dq_host_arm11_config *config) {
    g_applies++;
    if (!g_installed || config == NULL) {
        return false;
    }
    return g_ops.apply(g_context, config);
}

unsigned dq_host_arm11_apply_count(void) { return g_applies; }

void dq_host_arm11_reset_count(void) { g_applies = 0u; }
