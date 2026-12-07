#include "dqix3ds/anim_speed.h"

bool dq_anim_speed_configure(dq_anim_speed *speed, uint32_t address,
                             uint32_t factor) {
    if (!speed) {
        return false;
    }
    speed->address = 0u;
    speed->factor = DQ_ANIM_SPEED_IDENTITY;
    speed->applied = 0u;
    speed->primed = false;
    if (factor == 0u) {
        return false;
    }
    if (address == 0u) {
        /* Documented "off": succeeded, feature disabled. */
        return true;
    }
    if ((address & 3u) != 0u) {
        return false;
    }
    speed->address = address;
    speed->factor = factor;
    return true;
}

bool dq_anim_speed_is_active(const dq_anim_speed *speed) {
    return speed && speed->address != 0u &&
           speed->factor != DQ_ANIM_SPEED_IDENTITY;
}

int32_t dq_anim_speed_scale(int32_t raw, uint32_t factor) {
    if (factor == DQ_ANIM_SPEED_IDENTITY) {
        return raw;
    }
    /* 64-bit product: a bad factor must not wrap animation time backwards.
     * fix4.12 values are ~0x0F00 at 16 ms, so saturation is unreachable for
     * any sane factor, which is exactly why it is cheap to keep. */
    const int64_t product =
        (int64_t)raw * (int64_t)(int32_t)factor + 0x800;
    int64_t scaled = product >> 12;
    if (scaled > (int64_t)INT32_MAX) {
        scaled = (int64_t)INT32_MAX;
    } else if (scaled < (int64_t)INT32_MIN) {
        scaled = (int64_t)INT32_MIN;
    }
    return (int32_t)scaled;
}

bool dq_anim_speed_apply(dq_anim_speed *speed, dq_bus *bus) {
    if (!dq_anim_speed_is_active(speed) || !bus) {
        return false;
    }
    uint32_t raw = 0u;
    if (!dq_bus_read32(bus, speed->address, &raw)) {
        return false;
    }
    /* The guest's frame clock writes this field once per frame; this module is
     * called between frames too. Scaling the value it already wrote would
     * compound the factor every frame, so a value this module wrote is left
     * alone until the guest produces a different one. */
    if (speed->primed && raw == speed->applied) {
        return false;
    }
    const uint32_t scaled =
        (uint32_t)dq_anim_speed_scale((int32_t)raw, speed->factor);
    if (!dq_bus_write32(bus, speed->address, scaled)) {
        return false;
    }
    speed->applied = scaled;
    speed->primed = true;
    return true;
}
