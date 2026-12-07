#include "dqix3ds/cp15_guest.h"

#include <stddef.h>

/* The guest model stores exactly what the game wrote. It deliberately does not
 * validate reserved bits: the TRM says they read Unpredictable, and a port that
 * silently masks them would hide a game bug rather than reproduce the machine. */

static dq_cp15_result accepted(uint32_t *value, const char **detail) {
    if (detail != NULL) {
        *detail = NULL;
    }
    (void)value;
    return DQ_CP15_OK;
}

static dq_cp15_result refused(const char *why, const char **detail) {
    if (detail != NULL) {
        *detail = why;
    }
    return DQ_CP15_REFUSED;
}

/* TCM area encoding: b0000..b0010 = 0KB, b0011 = 4KB, doubling per step. */
uint32_t dq_guest_cp15_tcm_area(uint32_t region) {
    return (region >> 1u) & 0x1Fu;
}

uint32_t dq_guest_cp15_tcm_base(uint32_t region) {
    return region & 0xFFFFF000u;
}

uint32_t dq_guest_cp15_tcm_bytes(uint32_t region) {
    const uint32_t area = dq_guest_cp15_tcm_area(region);
    if (area < 3u) {
        return 0u;
    }
    return 4096u << (area - 3u);
}

void dq_guest_cp15_init(dq_guest_cp15 *cp15) {
    if (cp15 == NULL) {
        return;
    }
    *cp15 = (dq_guest_cp15){0};
    cp15->id = DQ_GUEST_ARM9_MAIN_ID;
    cp15->cache_type = DQ_GUEST_NDS9_CACHE_TYPE;
    cp15->tcm_size = DQ_GUEST_NDS9_TCM_SIZE;
    /* TRM: at reset the TCM region base is 0 and the area size takes the value
     * defined in the TCM size register. That register holds 0x6 (32 KB) for the
     * instruction TCM at [9:6] and 0x5 (16 KB) for the data TCM at [21:18]. */
    cp15->tcm_region[0] = (5u << 1u); /* data TCM, 16 KB */
    cp15->tcm_region[1] = (6u << 1u); /* instruction TCM, 32 KB */
}

static dq_cp15_result access_c0(dq_guest_cp15 *cp15,
                                const dq_cp15_access *access, uint32_t *value,
                                const char **detail) {
    if (access->crm != 0u) {
        return refused("c0-crm", detail);
    }
    if (access->kind == DQ_CP15_WRITE) {
        /* TRM Table 2-1: writes to c0 are Unpredictable. The model ignores
         * them and keeps the documented identity, rather than faulting on an
         * access real hardware accepts. */
        cp15->ignored_writes++;
        return accepted(value, detail);
    }
    switch (access->op2) {
    case 0u: *value = cp15->id; return accepted(value, detail);
    case 1u: *value = cp15->cache_type; return accepted(value, detail);
    case 2u: *value = cp15->tcm_size; return accepted(value, detail);
    default: return refused("c0-op2", detail);
    }
}

static dq_cp15_result access_c1(dq_guest_cp15 *cp15,
                                const dq_cp15_access *access, uint32_t *value,
                                const char **detail) {
    if (access->crm != 0u || access->op2 != 0u) {
        return refused("c1-encoding", detail);
    }
    if (access->kind == DQ_CP15_WRITE) {
        cp15->control = *value;
    } else {
        *value = cp15->control;
    }
    return accepted(value, detail);
}

static dq_cp15_result access_pair(uint32_t *slot,
                                  const dq_cp15_access *access, uint32_t *value,
                                  const char **detail) {
    if (access->kind == DQ_CP15_WRITE) {
        *slot = *value;
    } else {
        *value = *slot;
    }
    return accepted(value, detail);
}

dq_cp15_result dq_guest_cp15_access(void *context,
                                    const dq_cp15_access *access,
                                    uint32_t *value, const char **detail) {
    dq_guest_cp15 *cp15 = (dq_guest_cp15 *)context;
    if (cp15 == NULL || access == NULL || value == NULL) {
        return refused("argument", detail);
    }
    if (access->cp != 15u) {
        return refused(dq_cp15_refused_name(), detail);
    }
    /* Every ARM946E-S register in this map uses op1 = 0. */
    if (access->op1 != 0u) {
        return refused("cp15-op1", detail);
    }

    dq_cp15_result result;
    switch (access->crn) {
    case 0u:
        result = access_c0(cp15, access, value, detail);
        break;
    case 1u:
        result = access_c1(cp15, access, value, detail);
        break;
    case 2u:
        if (access->crm != 0u || access->op2 > 1u) {
            return refused("c2-encoding", detail);
        }
        result = access_pair(&cp15->cache_config[access->op2], access, value,
                             detail);
        break;
    case 3u:
        if (access->crm != 0u || access->op2 != 0u) {
            return refused("c3-encoding", detail);
        }
        result = access_pair(&cp15->write_buffer, access, value, detail);
        break;
    case 5u:
        if (access->crm > 3u) {
            return refused("c5-encoding", detail);
        }
        result = access_pair(&cp15->access_permission[access->crm], access,
                             value, detail);
        break;
    case 6u:
        if (access->crm > 7u || access->op2 > 1u) {
            return refused("c6-encoding", detail);
        }
        result = access_pair(&cp15->protection[access->crm][access->op2], access,
                             value, detail);
        break;
    case 7u:
        /* Write-only maintenance; TRM says the read value is Unpredictable, so
         * it is the documented no-op 0 rather than a stored register. */
        if (access->kind == DQ_CP15_WRITE) {
            cp15->cache_ops++;
            result = accepted(value, detail);
        } else {
            *value = 0u;
            result = accepted(value, detail);
        }
        break;
    case 9u:
        if (access->crm > 1u || access->op2 > 1u) {
            return refused("c9-encoding", detail);
        }
        if (access->crm == 0u) {
            result = access_pair(&cp15->lockdown[access->op2], access, value,
                                 detail);
        } else {
            result = access_pair(&cp15->tcm_region[access->op2], access, value,
                                 detail);
        }
        break;
    case 13u:
        if (access->crm != 0u || access->op2 != 0u) {
            return refused("c13-encoding", detail);
        }
        result = access_pair(&cp15->process_id, access, value, detail);
        break;
    case 15u:
        if (access->op2 > 2u) {
            return refused("c15-encoding", detail);
        }
        result = access_pair(&cp15->test_state[access->op2], access, value,
                             detail);
        break;
    default:
        /* TRM Table 2-1: c4, c8, c10, c11, c12, c14 are Unpredictable. Named,
         * not silently answered. */
        return refused("cp15-register", detail);
    }
    if (result == DQ_CP15_OK) {
        cp15->accesses++;
    }
    return result;
}

dq_cp15_resolver dq_guest_cp15_make_resolver(dq_guest_cp15 *cp15) {
    dq_cp15_resolver resolver;
    resolver.name = "arm946e-s-guest";
    resolver.access = dq_guest_cp15_access;
    resolver.context = cp15;
    return resolver;
}

bool dq_guest_cp15_install(dq_guest_cp15 *cp15) {
    if (cp15 == NULL) {
        return false;
    }
    const dq_cp15_resolver resolver = dq_guest_cp15_make_resolver(cp15);
    return dq_cp15_register(&resolver);
}

void dq_guest_cp15_uninstall(void) { dq_cp15_unregister(); }

bool dq_guest_cp15_dtcm_enabled(const dq_guest_cp15 *cp15) {
    return cp15 != NULL && (cp15->control & DQ_GUEST_CP15_C1_DTCM_ENABLE) != 0u;
}

bool dq_guest_cp15_itcm_enabled(const dq_guest_cp15 *cp15) {
    return cp15 != NULL && (cp15->control & DQ_GUEST_CP15_C1_ITCM_ENABLE) != 0u;
}

bool dq_guest_cp15_big_endian(const dq_guest_cp15 *cp15) {
    return cp15 != NULL && (cp15->control & DQ_GUEST_CP15_C1_BIG_ENDIAN) != 0u;
}
