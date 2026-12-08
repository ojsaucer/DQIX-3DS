/* Card window: read-only ROM bytes at 0x08000000 (see the header for why).
 *
 * The bus routes an access here only inside the attached region, so `read` still
 * re-checks the range: the region's size and the image size can only differ if a
 * caller attached one window to two buses, and a wrong answer there would be a
 * silent one.
 */
#include "dqix3ds/card_window.h"

#include <string.h>

static uint32_t io_read(void *context, uint32_t address, unsigned width) {
    dq_card_window *card = (dq_card_window *)context;
    uint32_t value = 0u;
    /* A refused access returns zero here because the bus IO callback has no
     * failure return; the refusal is counted and the bus fault is raised by the
     * caller through dq_bus_read*, which checks the region first. */
    if (!dq_card_window_read(card, address, width, &value)) {
        return 0u;
    }
    return value;
}

void dq_card_window_init(dq_card_window *card) {
    if (card) {
        memset(card, 0, sizeof *card);
    }
}

bool dq_card_window_attach_memory(dq_card_window *card, const uint8_t *bytes,
                                  size_t size) {
    if (card == NULL || bytes == NULL || size == 0u) {
        return false;
    }
    if (size > 0xFFFFFFFFu) {
        return false;
    }
    if (card->file != NULL || card->bytes != NULL) {
        /* One source at a time: a memory image must not silently shadow the
         * file a caller opened, nor replace an image already attached. */
        return false;
    }
    card->bytes = bytes;
    card->size = size;
    return true;
}

bool dq_card_window_open(dq_card_window *card, const char *path,
                         size_t *out_size) {
    if (card == NULL || path == NULL || path[0] == '\0') {
        return false;
    }
    if (card->bytes != NULL || card->file != NULL) {
        return false;
    }
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return false;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return false;
    }
    const long end = ftell(file);
    if (end <= 0) {
        fclose(file);
        return false;
    }
    if (fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return false;
    }
    card->file = file;
    card->size = (size_t)end;
    if (out_size != NULL) {
        *out_size = card->size;
    }
    return true;
}

void dq_card_window_close(dq_card_window *card) {
    if (card == NULL) {
        return;
    }
    if (card->file != NULL) {
        fclose(card->file);
        card->file = NULL;
    }
    card->bytes = NULL;
    card->size = 0u;
}

bool dq_card_window_present(const dq_card_window *card) {
    return card != NULL && (card->bytes != NULL || card->file != NULL) &&
           card->size != 0u;
}

size_t dq_card_window_size(const dq_card_window *card) {
    return card != NULL ? card->size : 0u;
}

dq_card_stats dq_card_window_stats(const dq_card_window *card) {
    dq_card_stats stats;
    memset(&stats, 0, sizeof stats);
    if (card == NULL) {
        return stats;
    }
    stats.present = dq_card_window_present(card);
    stats.size = card->size > 0xFFFFFFFFu ? 0xFFFFFFFFu : (uint32_t)card->size;
    stats.reads = card->reads;
    stats.refused = card->refused;
    return stats;
}

bool dq_card_window_read(dq_card_window *card, uint32_t address, unsigned width,
                         uint32_t *out) {
    if (card == NULL || out == NULL) {
        return false;
    }
    if (width == 0u || width > 4u) {
        /* An impossible width is a refused access, not a caller mistake to be
         * silent about: the guest bus never asks for one. */
        card->refused++;
        return false;
    }
    if (!dq_card_window_present(card)) {
        if (card != NULL) {
            card->refused++;
        }
        return false;
    }
    const uint64_t offset = (uint64_t)address - (uint64_t)DQ_CARD_BASE;
    if (address < DQ_CARD_BASE || offset + width > (uint64_t)card->size) {
        card->refused++;
        return false;
    }
    uint8_t bytes[4] = {0u, 0u, 0u, 0u};
    if (card->bytes != NULL) {
        memcpy(bytes, card->bytes + (size_t)offset, width);
    } else {
        if (fseek(card->file, (long)offset, SEEK_SET) != 0) {
            card->refused++;
            return false;
        }
        if (fread(bytes, 1u, width, card->file) != width) {
            card->refused++;
            return false;
        }
    }
    uint32_t value = 0u;
    for (unsigned i = 0; i < width; i++) {
        value |= (uint32_t)bytes[i] << (8u * i);
    }
    card->reads++;
    *out = value;
    return true;
}

bool dq_card_window_attach_bus(dq_card_window *card, dq_bus *bus) {
    if (card == NULL || bus == NULL || !dq_card_window_present(card)) {
        return false;
    }
    if (card->size > 0xFFFFFFFFu) {
        return false;
    }
    dq_bus_io_region region;
    memset(&region, 0, sizeof region);
    region.base = DQ_CARD_BASE;
    region.size = (uint32_t)card->size;
    region.read = &io_read;
    region.write = NULL; /* a card is read-only: a write is a refusal */
    region.context = card;
    return dq_bus_attach_io(bus, &region);
}
