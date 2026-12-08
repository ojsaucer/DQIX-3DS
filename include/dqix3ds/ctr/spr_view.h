/* Opt-in first PICA200 frame: one of the game's own sprites, drawn with
 * citro2d. The sprite is read from the SD card, never from the repository.
 *
 *   sdmc:/3ds/dqix3ds/sprite.spr
 *
 * When that file exists, the application draws it on the bottom screen and
 * waits for START before continuing. Without it the application takes its
 * ordinary path, so this costs one failed fopen per boot.
 */
#ifndef DQIX3DS_CTR_SPR_VIEW_H
#define DQIX3DS_CTR_SPR_VIEW_H

#include <stdbool.h>

#define DQ_SPR_VIEW_PATH "sdmc:/3ds/dqix3ds/sprite.spr"

/* Decodes the sprite, prints its size and RGBA hash on the console, then
 * renders it on the bottom screen until START. Requires gfx to be initialised.
 *
 * Returns false when there is nothing to show (the file is absent or cannot be
 * read), so the caller keeps its ordinary boot; true means the view took over
 * the bottom screen and has already finished. */
bool dq_spr_view_run(void);

#endif /* DQIX3DS_CTR_SPR_VIEW_H */
