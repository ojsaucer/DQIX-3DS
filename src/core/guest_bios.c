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

bool dq_bios_swi(uint32_t number, uint32_t regs[16], const dq_bios_mem *mem) {
    if (!regs || !mem || !mem->read || !mem->write) {
        return false;
    }
    switch (number) {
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
