/* EXPERIMENTAL, disabled, and NOT established as presentation-only.
 *
 * A fix4.12 scale on the guest's stored animation delta: `GameState + 0x3C0`,
 * written by GameState::CalculateDeltaTime at `0x020101F4` on the measured USA
 * images. The clock the game paces movement and AI by (`GameState + 0x3B4`,
 * GetEffectiveDeltaTime) is a different field and this module never touches it.
 * That separation is real and is all that is proven.
 *
 * Why a non-identity factor is still a timing change, from the image and the
 * decompilation (docs/re/OVERLAY_025_ANIMATION.md section 10):
 *
 *   - the getter `0x02010218` has exactly four callers, all in the main image:
 *     Object3D::AdvanceAnimations_v0 (`0x02034E9C`) and _v1 (`0x02035188`),
 *     func_02015554 (`0x0201557C`, feeds Animation3D::AdvanceTimer) and
 *     func_02048f64 (`0x02048FA4`, actor playback-speed blend through
 *     SetAnimationPlaybackSpeed).
 *     No overlay calls the getter;
 *   - the two AdvanceAnimations paths advance `animationTime_` by the scaled
 *     step and set `animationReachedEnd_` / `animationEnded_` when the clip's
 *     end time is crossed, and HasAnimationReachedEnd / HasAnimationStopped
 *     (0x02037180 / 0x02037170) return exactly those flags. Animation
 *     completion is therefore derived from this clock, not from a separate one;
 *   - overlay 025's battle actor state machine dispatches through the handler
 *     table at `0x021EF538` (`ldr ip,[r6,r1,lsl #2]` / `blx ip` at
 *     `0x021E984C`/`0x021E9860` and `0x021E9884`/`0x021E9890`) and advances the
 *     actor's state when the handler returns nonzero. Three of its handlers
 *     return nonzero when the animation stopped or reached its end:
 *     func_ov025_021e2c34 (entry `0x021EF548`), func_ov025_021e4868
 *     (`0x021EF5A0`) and func_ov025_021e6f44 (`0x021EF68C`).
 *
 * So a factor makes those states complete sooner and the battle advance sooner.
 * Whether damage is applied at action start or at animation end is still
 * untraced, but the state-duration change alone keeps this off.
 *
 * Identity is the only enabled mode: `dq_game_runtime_init` configures a zero
 * address and nothing in the tree sets another one. A non-identity factor
 * requires the action-boundary A/B test in
 * docs/re/OVERLAY_025_ANIMATION.md section 8, which has not been run.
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
 * documented "off" and succeeds with the feature disabled. Callers must not
 * pass a non-identity factor without the section 8 evidence; see the header. */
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
