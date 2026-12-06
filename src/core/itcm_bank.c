#include "dqix3ds/itcm_bank.h"

#include <stddef.h>
#include <string.h>

#include "dqix3ds/game_runtime.h"
#include "dqix3ds/sha1.h"

static const char HEX[] = "0123456789abcdef";

const char *dq_itcm_bank_status_name(dq_itcm_bank_status status) {
    switch (status) {
    case DQ_ITCM_BANK_OK: return "ok";
    case DQ_ITCM_BANK_NO_BUS: return "no-bus";
    case DQ_ITCM_BANK_NO_BANK: return "no-bank";
    case DQ_ITCM_BANK_EMPTY: return "bank-empty";
    case DQ_ITCM_BANK_OVERSIZED: return "bank-oversized";
    case DQ_ITCM_BANK_WRONG_SIZE: return "bank-wrong-size";
    case DQ_ITCM_BANK_WINDOW_MISSING: return "window-missing";
    case DQ_ITCM_BANK_IDENTITY_MISMATCH: return "identity-mismatch";
    case DQ_ITCM_BANK_UNREADABLE: return "bank-unreadable";
    }
    return "unknown";
}

/* A 40-character lowercase hex digest into `out`. */
static void sha1_hex(const uint8_t *data, size_t size, char out[41]) {
    uint8_t digest[20];
    dq_sha1(data, size, digest);
    for (unsigned i = 0; i < 20; i++) {
        out[i * 2] = HEX[(digest[i] >> 4) & 0xFu];
        out[i * 2 + 1] = HEX[digest[i] & 0xFu];
    }
    out[40] = '\0';
}

bool dq_itcm_bank_identity(const uint8_t *bank, size_t size,
                           const char *expected_hex) {
    if (bank == NULL || size == 0u || expected_hex == NULL) {
        return false;
    }
    /* Exactly 40 lowercase hex characters: anything else is malformed,
     * never a match with a truncated or padded prefix. */
    if (strlen(expected_hex) != 40u) {
        return false;
    }
    for (unsigned i = 0; i < 40; i++) {
        const char c = expected_hex[i];
        const bool digit = c >= '0' && c <= '9';
        const bool lower = c >= 'a' && c <= 'f';
        if (!digit && !lower) {
            return false;
        }
    }
    char actual[41];
    sha1_hex(bank, size, actual);
    return strcmp(actual, expected_hex) == 0;
}

/* A window that covers the ITCM base and the whole recorded bank (code and
 * BSS), inside the 32 KiB ITCM window (M2-161 attaches it). */
static bool itcm_window_present(const dq_bus *bus) {
    if (bus == NULL || bus->window_count == 0u) {
        return false;
    }
    const uint64_t needed_end =
        (uint64_t)DQ_GAME_ITCM_BASE + DQ_ITCM_BANK_CODE_SIZE +
        DQ_ITCM_BANK_BSS_SIZE;
    for (uint32_t i = 0; i < bus->window_count; i++) {
        const dq_bus_ram_window *window = &bus->window[i];
        if (window->size == 0u || window->base > DQ_GAME_ITCM_BASE) {
            continue;
        }
        const uint64_t end = (uint64_t)window->base + window->size;
        if (end >= needed_end) {
            return true;
        }
    }
    return false;
}

dq_itcm_bank_status dq_itcm_bank_place(dq_bus *bus, const uint8_t *bank,
                                      size_t size) {
    if (bus == NULL) {
        return DQ_ITCM_BANK_NO_BUS;
    }
    if (bank == NULL) {
        return DQ_ITCM_BANK_NO_BANK;
    }
    if (size == 0u) {
        return DQ_ITCM_BANK_EMPTY;
    }
    /* The bank is bounded by the window before its recorded size is
     * checked, so an oversized bank is named as oversized rather than as a
     * wrong size. */
    if (size > (size_t)DQ_GAME_ITCM_SIZE ||
        (uint64_t)DQ_ITCM_BANK_CODE_SIZE + DQ_ITCM_BANK_BSS_SIZE >
            (uint64_t)DQ_GAME_ITCM_SIZE) {
        return DQ_ITCM_BANK_OVERSIZED;
    }
    if (size != (size_t)DQ_ITCM_BANK_CODE_SIZE) {
        return DQ_ITCM_BANK_WRONG_SIZE;
    }
    if (!itcm_window_present(bus)) {
        return DQ_ITCM_BANK_WINDOW_MISSING;
    }

    for (size_t i = 0; i < size; i++) {
        if (!dq_bus_write8(bus, DQ_GAME_ITCM_BASE + (uint32_t)i, bank[i])) {
            return DQ_ITCM_BANK_UNREADABLE;
        }
    }
    /* The loader's record names the BSS after the code: zero it explicitly,
     * because a reused bus would otherwise hold a previous bank's bytes. */
    for (uint32_t i = 0; i < DQ_ITCM_BANK_BSS_SIZE; i++) {
        const uint32_t address =
            DQ_GAME_ITCM_BASE + DQ_ITCM_BANK_CODE_SIZE + i;
        if (!dq_bus_write8(bus, address, 0u)) {
            return DQ_ITCM_BANK_UNREADABLE;
        }
    }
    return DQ_ITCM_BANK_OK;
}

dq_itcm_bank_status dq_itcm_bank_place_verified(dq_bus *bus,
                                               const uint8_t *bank,
                                               size_t size) {
    if (bus == NULL) {
        return DQ_ITCM_BANK_NO_BUS;
    }
    if (bank == NULL) {
        return DQ_ITCM_BANK_NO_BANK;
    }
    if (size == 0u) {
        return DQ_ITCM_BANK_EMPTY;
    }
    if (!dq_itcm_bank_identity(bank, size, DQ_ITCM_BANK_SHA1)) {
        return DQ_ITCM_BANK_IDENTITY_MISMATCH;
    }
    return dq_itcm_bank_place(bus, bank, size);
}
