#include "dqix3ds/guest_bios.h"

/* CpuSet (SWI 0x0B): copy or fill through the guest bus.
 *
 * The control word says how many units and how wide. Fill mode reads the
 * source unit once and writes it everywhere, which is what the reset path's
 * caller depends on (it points the source at a zero it just stored on the
 * stack). Destination and source are aligned down to the unit width, as the
 * hardware does, and the count is used exactly as given: a count of zero
 * transfers nothing, rather than being silently widened to the maximum.
 */
static void cpuset(uint32_t *regs, const dq_bios_mem *mem) {
    const uint32_t control = regs[2];
    uint32_t count = control & DQ_BIOS_CPUSET_COUNT_MASK;
    const unsigned width = (control & DQ_BIOS_CPUSET_32BIT) ? 4u : 2u;
    const uint32_t align = width - 1u;
    uint32_t source = regs[0] & ~align;
    uint32_t destination = regs[1] & ~align;

    if (count == 0u) {
        return;
    }
    if ((control & DQ_BIOS_CPUSET_FILL) != 0u) {
        const uint32_t value = mem->read(mem->context, source, width);
        while (count-- != 0u) {
            mem->write(mem->context, destination, width, value);
            destination += width;
        }
        return;
    }
    while (count-- != 0u) {
        mem->write(mem->context, destination, width,
                   mem->read(mem->context, source, width));
        source += width;
        destination += width;
    }
}

/* The destination of an LZ77 stream. `written` is the logical byte count, so a
 * back reference can address bytes this call already produced. The Wram form
 * writes bytes one at a time; the Vram form writes the same bytes as 16-bit
 * units, which leaves at most one byte waiting for its partner, and a copy may
 * read that waiting byte back before it is stored. */
typedef struct lz77_out {
    const dq_bios_mem *mem;
    uint32_t base;      /* destination address of logical byte 0 */
    uint32_t written;   /* logical bytes produced so far */
    uint32_t pending;   /* the low byte of a half-not-yet-written unit */
    unsigned width;
} lz77_out;

static void lz77_put(lz77_out *out, uint32_t byte) {
    byte &= 0xFFu;
    if (out->width == 1u) {
        out->mem->write(out->mem->context, out->base + out->written, 1u, byte);
        out->written += 1u;
        return;
    }
    if ((out->written & 1u) == 0u) {
        out->pending = byte;
        out->written += 1u;
        return;
    }
    out->mem->write(out->mem->context, out->base + out->written - 1u, 2u,
                    out->pending | (byte << 8));
    out->written += 1u;
}

static uint32_t lz77_get(const lz77_out *out, uint32_t logical) {
    if (out->width == 1u) {
        return out->mem->read(out->mem->context, out->base + logical, 1u) &
               0xFFu;
    }
    /* The odd byte of an unwritten unit is still only in `pending`. */
    if ((out->written & 1u) != 0u && logical + 1u == out->written) {
        return out->pending;
    }
    const uint32_t address = out->base + logical;
    const uint32_t half = out->mem->read(out->mem->context, address & ~1u, 2u);
    return (half >> ((address & 1u) * 8u)) & 0xFFu;
}

/* LZ77UnComp (SWI 0x11 Wram, 0x12 Vram): GBATEK's stream. A header whose type
 * byte is not 0x10 is refused, because running the wrong stream through this
 * decoder would write plausible bytes that the guest never asked for. */
static bool lz77(uint32_t *regs, const dq_bios_mem *mem, unsigned width) {
    uint32_t source = regs[0] & ~3u;
    const uint32_t header = mem->read(mem->context, source, 4u);
    if ((header & 0xFFu) != DQ_BIOS_LZ77_TYPE) {
        return false;
    }
    const uint32_t size = header >> 8;
    source += 4u;
    lz77_out out;
    out.mem = mem;
    out.base = regs[1];
    out.written = 0u;
    out.pending = 0u;
    out.width = width;
    while (out.written < size) {
        const uint32_t flags = mem->read(mem->context, source++, 1u);
        for (int bit = 7; bit >= 0 && out.written < size; --bit) {
            if (((flags >> (unsigned)bit) & 1u) != 0u) {
                const uint32_t first = mem->read(mem->context, source, 1u);
                const uint32_t second =
                    mem->read(mem->context, source + 1u, 1u);
                source += 2u;
                const uint32_t length = (first >> 4) + 3u;
                const uint32_t distance =
                    (((first & 0x0Fu) << 8) | (second & 0xFFu)) + 1u;
                for (uint32_t i = 0; i < length && out.written < size; ++i) {
                    lz77_put(&out, lz77_get(&out, out.written - distance));
                }
            } else {
                lz77_put(&out, mem->read(mem->context, source++, 1u));
            }
        }
    }
    return true;
}

bool dq_bios_swi(uint32_t number, uint32_t regs[16], const dq_bios_mem *mem) {
    if (!regs || !mem || !mem->read || !mem->write) {
        return false;
    }
    switch (number) {
    case DQ_BIOS_SWI_LZ77_WRAM:
        return lz77(regs, mem, 1u);
    case DQ_BIOS_SWI_LZ77_VRAM:
        return lz77(regs, mem, 2u);
    case DQ_BIOS_SWI_CPUSET:
        cpuset(regs, mem);
        return true;
    case DQ_BIOS_SWI_WAITBYLOOP:
        /* R0 start, R1 end: the BIOS spins until they meet. Nothing the guest
         * can observe changes, and this model does not advance time, so the
         * service retires here. */
        return true;
    default:
        /* Not modelled: the caller records the boundary instead of running a
         * fabricated service. */
        return false;
    }
}
