/* EXPERIMENTAL, off by default: scale the guest's stored animation delta.
 *
 * This is the Hook A prototype from docs/re/OVERLAY_025_ANIMATION.md. Overlay
 * 025 is the battle scene's actor choreography; the field it advances animation
 * with is `GameState + 0x3C0` — `0x020101F4` on the measured USA images — and
 * the field the whole game paces movement by (`GameState + 0x3B4`,
 * GetEffectiveDeltaTime) is a different one. Scaling `+0x3C0` therefore does not
 * change the simulation clock.
 *
 * What this does NOT establish, and why the feature is experimental:
 *
 *   - overlay 025 polls HasAnimationReachedEnd / HasAnimationStopped and
 *     IsTransitioningAnimations, so whether a battle's damage and turn
 *     resolution land at action start or at animation end is unproven. If they
 *     land at animation end, a factor other than identity changes combat timing,
 *     which is a simulation change and not allowed by AGENTS.md;
 *   - overlay 25 resets per-actor `animationPlaybackSpeed_` to identity in two
 *     places, so a global factor belongs on the stored delta (this module), not
 *     on the per-actor setter;
 *   - overlay 025 has an OBJECT3D_FLAG_18 exception that skips advancing some
 *     clips unless the active record matches the hit-reaction clip, so any "the
 *     fight looks identical" check must include a hit reaction.
 *
 * The identity path must be byte-identical to the unpatched game: with the
 * address unset or the factor at identity this module writes nothing at all.
 *
 * The address is configuration, not a constant: the caller supplies the guest
 * address it established for its own image (0x020101F4 on the measured USA
 * dump), and this module never guesses one.
 */
#ifndef DQIX3DS_ANIM_SPEED_H
#define DQIX3DS_ANIM_SPEED_H

#include <stdbool.h>
#include <stdint.h>

#include "dqix3ds/memory.h"

#ifdef __cplusplus
extern "C" {
#endif

/* fix4.12 identity: multiplying by 0x1000 changes nothing. */
#define DQ_ANIM_SPEED_IDENTITY 0x1000u

typedef struct dq_anim_speed {
    uint32_t address;   /* guest address of the animation delta; 0 disables */
    uint32_t factor;    /* fix4.12; DQ_ANIM_SPEED_IDENTITY disables writes */
    uint32_t applied;   /* the last value this module wrote (change detector) */
    bool primed;        /* `applied` holds a value this module wrote */
} dq_anim_speed;

/* Configures the scale. Returns false for a zero factor, a misaligned address,
 * or NULL, and leaves `speed` disabled in that case. A zero address is the
 * documented "off" and succeeds with the feature disabled. */
bool dq_anim_speed_configure(dq_anim_speed *speed, uint32_t address,
                             uint32_t factor);

/* True when a change of factor would change guest bytes: an address is set and
 * the factor is not identity. False is the byte-identical path. */
bool dq_anim_speed_is_active(const dq_anim_speed *speed);

/* fix4.12 multiply with rounding and saturation to int32. */
int32_t dq_anim_speed_scale(int32_t raw, uint32_t factor);

/* Reads the guest word and scales it once per distinct value. Returns true when
 * it wrote (or would have written) a scaled value this call; false when the
 * feature is off, the read fails, or the value is the one already written (so
 * repeated calls between guest writes cannot compound the factor). */
bool dq_anim_speed_apply(dq_anim_speed *speed, dq_bus *bus);

#ifdef __cplusplus
}
#endif

#endif /* DQIX3DS_ANIM_SPEED_H */
