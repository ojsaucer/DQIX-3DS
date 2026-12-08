/* Surveys an extracted asset tree for BTX0/TEX0 texture sets.
 *
 * Usage: find <dir> -type f | nsbtx_survey
 *
 * Reads each path once, scans it for "BTX0" (container) and "TEX0" (chunk, as
 * embedded in NSBMD) stamps, parses every candidate with dq_nsbtx_parse, and
 * prints a summary: how many files hold a set, how many textures and palettes,
 * the format histogram, and whether each texture finds a palette with the same
 * name. Only counts are printed; no asset bytes are copied anywhere, and the
 * tool never writes.
 */
#include "dqix3ds/nsbtx.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAX_BYTES (32u * 1024u * 1024u)

static unsigned format_counts[8];
static unsigned files_with_set;
static unsigned sets_parsed;
static unsigned files_multi_set;
static unsigned max_sets_in_a_file;
static unsigned sets_refused;
static unsigned refuse_short;
static unsigned refuse_stamp;
static unsigned refuse_bom;
static unsigned refuse_range;
static unsigned refuse_dict;
static unsigned refuse_too_many;
static unsigned textures_total;
static unsigned palettes_total;
static unsigned name_matches;
static unsigned name_misses;
static unsigned tex_zero_size;
static unsigned tex_unknown_format;
static unsigned decode_ok;
static unsigned decode_failed;
static unsigned decode_format_hist[8];
static unsigned decode_error_format;
static unsigned decode_error_range;
static unsigned decode_error_palette;
static unsigned decode_error_other;

static bool survey_set(const uint8_t *bytes, size_t size) {
    dq_nsbtx set;
    dq_nsbtx_error err = DQ_NSBTX_ERR_SHORT;
    if (!dq_nsbtx_parse(bytes, size, &set, &err)) {
        sets_refused += 1u;
        switch (err) {
        case DQ_NSBTX_ERR_SHORT:
            refuse_short += 1u;
            break;
        case DQ_NSBTX_ERR_STAMP:
            refuse_stamp += 1u;
            break;
        case DQ_NSBTX_ERR_BOM:
            refuse_bom += 1u;
            break;
        case DQ_NSBTX_ERR_RANGE:
            refuse_range += 1u;
            break;
        case DQ_NSBTX_ERR_DICT:
            refuse_dict += 1u;
            break;
        case DQ_NSBTX_ERR_TOO_MANY:
            refuse_too_many += 1u;
            break;
        default:
            break;
        }
        return false;
    }
    sets_parsed += 1u;
    textures_total += set.texture_count;
    palettes_total += set.palette_count;
    for (unsigned i = 0; i < set.texture_count; ++i) {
        const dq_nsbtx_texture *t = &set.textures[i];
        if (t->format < 8u) {
            format_counts[t->format] += 1u;
        }
        if (t->width == 0u || t->height == 0u) {
            tex_zero_size += 1u;
            continue;
        }
        if (t->format == 0u) {
            tex_unknown_format += 1u;
            continue;
        }
        int palette = -1;
        for (unsigned p = 0; p < set.palette_count; ++p) {
            if (strncmp(set.palettes[p].name, t->name, DQ_NSBTX_NAME_SIZE) == 0) {
                palette = (int)p;
                name_matches += 1u;
                break;
            }
        }
        if (palette < 0) {
            name_misses += 1u;
            if (set.palette_count > 0u) {
                palette = 0;
            }
        }
        const size_t need = (size_t)t->width * t->height * 4u;
        uint8_t *rgba = (uint8_t *)malloc(need);
        if (rgba == NULL) {
            continue;
        }
        dq_tex_error terr = DQ_TEX_OK;
        if (dq_nsbtx_decode_rgba8(&set, t, palette, rgba, &terr)) {
            decode_ok += 1u;
            decode_format_hist[t->format & 7u] += 1u;
        } else {
            decode_failed += 1u;
            if (terr == DQ_TEX_ERR_FORMAT) {
                decode_error_format += 1u;
            } else if (terr == DQ_TEX_ERR_RANGE) {
                decode_error_range += 1u;
            } else if (terr == DQ_TEX_ERR_PALETTE) {
                decode_error_palette += 1u;
            } else {
                decode_error_other += 1u;
            }
        }
        free(rgba);
    }
    return true;
}

static void survey_file(const char *path) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return;
    }
    uint8_t *bytes = (uint8_t *)malloc(MAX_BYTES);
    if (bytes == NULL) {
        fclose(file);
        return;
    }
    const size_t read = fread(bytes, 1u, MAX_BYTES, file);
    fclose(file);
    bool found = false;
    unsigned parsed_here = 0u;
    for (size_t at = 0; at + 4u <= read; ++at) {
        const bool btx0 = memcmp(bytes + at, "BTX0", 4u) == 0;
        const bool tex0 = memcmp(bytes + at, "TEX0", 4u) == 0;
        if (!btx0 && !tex0) {
            continue;
        }
        found = true;
        if (!survey_set(bytes + at, read - at)) {
            continue;
        }
        parsed_here += 1u;
        /* A parsed BTX0 contains its own TEX0 chunk, and a parsed TEX0 chunk
         * has a declared size: skip it so one set is not counted twice. */
        size_t span = 0u;
        if (btx0 && at + 12u <= read) {
            const uint8_t *p = bytes + at + 8u;
            span = (size_t)p[0] | ((size_t)p[1] << 8) | ((size_t)p[2] << 16) |
                   ((size_t)p[3] << 24);
        } else if (tex0 && at + 8u <= read) {
            const uint8_t *p = bytes + at + 4u;
            span = (size_t)p[0] | ((size_t)p[1] << 8) | ((size_t)p[2] << 16) |
                   ((size_t)p[3] << 24);
        }
        if (span > 4u && at + span > at) {
            at += span - 1u;
        }
    }
    if (found) {
        files_with_set += 1u;
    }
    if (parsed_here > 1u) {
        files_multi_set += 1u;
    }
    if (parsed_here > max_sets_in_a_file) {
        max_sets_in_a_file = parsed_here;
    }
    free(bytes);
}

int main(void) {
    char line[4096];
    while (fgets(line, sizeof line, stdin) != NULL) {
        size_t len = strlen(line);
        while (len > 0u && (line[len - 1u] == '\n' || line[len - 1u] == '\r')) {
            line[--len] = '\0';
        }
        if (len > 0u) {
            survey_file(line);
        }
    }
    printf("files with a BTX0/TEX0 candidate: %u\n", files_with_set);
    printf("files holding more than one parsed set: %u (max %u)\n",
           files_multi_set, max_sets_in_a_file);
    printf("sets parsed: %u, refused: %u (short %u, stamp %u, bom %u, range %u, "
           "dict %u, too many %u)\n",
           sets_parsed, sets_refused, refuse_short, refuse_stamp, refuse_bom,
           refuse_range, refuse_dict, refuse_too_many);
    printf("textures: %u, palettes: %u\n", textures_total, palettes_total);
    printf("format histogram (1 A3I5, 2 PAL4, 3 PAL16, 4 PAL256, 5 COMP, 6 A5I3, 7 DIRECT):\n");
    for (unsigned f = 0; f < 8u; ++f) {
        printf("  format %u: %u\n", f, format_counts[f]);
    }
    printf("palette pairing: %u by name, %u fell back to palette 0\n",
           name_matches, name_misses);
    printf("degenerate: %u zero-size, %u format 0\n", tex_zero_size,
           tex_unknown_format);
    printf("decode: %u ok, %u failed (format %u, range %u, palette %u, other %u)\n",
           decode_ok, decode_failed, decode_error_format, decode_error_range,
           decode_error_palette, decode_error_other);
    printf("decoded by format:\n");
    for (unsigned f = 0; f < 8u; ++f) {
        printf("  format %u: %u\n", f, decode_format_hist[f]);
    }
    return 0;
}
