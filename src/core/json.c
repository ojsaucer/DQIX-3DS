#include "dqix3ds/json.h"

#include <string.h>

static void jw_putc(dq_json *json, char c) {
    if (json->cap == 0) {
        json->truncated = true;
        return;
    }
    if (json->len + 1 < json->cap) {
        json->buf[json->len++] = c;
        json->buf[json->len] = '\0';
    } else {
        json->truncated = true;
    }
}

static void jw_write(dq_json *json, const char *text, size_t len) {
    for (size_t i = 0; i < len; i++) {
        jw_putc(json, text[i]);
    }
}

static void jw_escaped(dq_json *json, const char *text) {
    static const char hex[] = "0123456789abcdef";
    jw_putc(json, '"');
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        const unsigned char c = *p;
        switch (c) {
        case '"': jw_write(json, "\\\"", 2); break;
        case '\\': jw_write(json, "\\\\", 2); break;
        case '\b': jw_write(json, "\\b", 2); break;
        case '\f': jw_write(json, "\\f", 2); break;
        case '\n': jw_write(json, "\\n", 2); break;
        case '\r': jw_write(json, "\\r", 2); break;
        case '\t': jw_write(json, "\\t", 2); break;
        default:
            if (c < 0x20) {
                char esc[6] = {'\\', 'u', '0', '0', hex[c >> 4], hex[c & 0xF]};
                jw_write(json, esc, sizeof esc);
            } else {
                jw_putc(json, (char)c);
            }
            break;
        }
    }
    jw_putc(json, '"');
}

static void jw_prefix(dq_json *json, const char *key) {
    if (json->depth > 0) {
        const uint32_t parent = json->depth - 1;
        if (parent < DQ_JSON_MAX_DEPTH) {
            if (json->need_comma[parent]) {
                jw_putc(json, ',');
            }
            json->need_comma[parent] = true;
        }
    }
    if (key) {
        jw_escaped(json, key);
        jw_putc(json, ':');
    }
}

static void jw_open(dq_json *json, const char *key, char open) {
    jw_prefix(json, key);
    jw_putc(json, open);
    if (json->depth < DQ_JSON_MAX_DEPTH) {
        json->need_comma[json->depth] = false;
    } else {
        json->truncated = true;
    }
    json->depth++;
}

static void jw_close(dq_json *json, char close) {
    if (json->depth == 0) {
        json->truncated = true;
        return;
    }
    json->depth--;
    jw_putc(json, close);
}

void dq_json_init(dq_json *json, char *buf, size_t cap) {
    if (!json) {
        return;
    }
    memset(json, 0, sizeof *json);
    json->buf = buf;
    json->cap = (buf && cap > 0) ? cap : 0;
    if (json->cap == 0) {
        json->truncated = true;
        return;
    }
    buf[0] = '\0';
}

void dq_json_obj_begin(dq_json *json, const char *key) {
    if (json) {
        jw_open(json, key, '{');
    }
}

void dq_json_obj_end(dq_json *json) {
    if (json) {
        jw_close(json, '}');
    }
}

void dq_json_arr_begin(dq_json *json, const char *key) {
    if (json) {
        jw_open(json, key, '[');
    }
}

void dq_json_arr_end(dq_json *json) {
    if (json) {
        jw_close(json, ']');
    }
}

void dq_json_str(dq_json *json, const char *key, const char *value) {
    if (!json) {
        return;
    }
    jw_prefix(json, key);
    if (value) {
        jw_escaped(json, value);
    } else {
        jw_write(json, "null", 4);
    }
}

static void jw_digits(dq_json *json, uint64_t value) {
    char tmp[24];
    size_t n = 0;
    do {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    } while (value != 0 && n < sizeof tmp);
    while (n > 0) {
        jw_putc(json, tmp[--n]);
    }
}

static void jw_u64(dq_json *json, const char *key, uint64_t value) {
    jw_prefix(json, key);
    jw_digits(json, value);
}

void dq_json_u32(dq_json *json, const char *key, uint32_t value) {
    if (json) {
        jw_u64(json, key, value);
    }
}

void dq_json_u64(dq_json *json, const char *key, uint64_t value) {
    if (json) {
        jw_u64(json, key, value);
    }
}

void dq_json_i64(dq_json *json, const char *key, int64_t value) {
    if (!json) {
        return;
    }
    jw_prefix(json, key);
    if (value < 0) {
        jw_putc(json, '-');
        jw_digits(json, (uint64_t)(-(value + 1)) + 1u);
    } else {
        jw_digits(json, (uint64_t)value);
    }
}

void dq_json_bool(dq_json *json, const char *key, bool value) {
    if (!json) {
        return;
    }
    jw_prefix(json, key);
    jw_write(json, value ? "true" : "false", value ? 4 : 5);
}

void dq_json_q16_3(dq_json *json, const char *key, uint32_t q16) {
    if (!json) {
        return;
    }
    const uint32_t whole = q16 >> 16;
    uint32_t frac = (((q16 & 0xFFFFu) * 1000u) + 32768u) >> 16;
    uint32_t whole_out = whole;
    if (frac >= 1000u) {
        frac -= 1000u;
        whole_out++;
    }

    jw_prefix(json, key);
    jw_digits(json, whole_out);
    jw_putc(json, '.');
    jw_putc(json, (char)('0' + (frac / 100)));
    jw_putc(json, (char)('0' + ((frac / 10) % 10)));
    jw_putc(json, (char)('0' + (frac % 10)));
}

void dq_json_raw(dq_json *json, const char *key, const char *text) {
    if (!json) {
        return;
    }
    jw_prefix(json, key);
    if (text) {
        jw_write(json, text, strlen(text));
    } else {
        jw_write(json, "null", 4);
    }
}

bool dq_json_ok(const dq_json *json) {
    return json && !json->truncated && json->depth == 0;
}
