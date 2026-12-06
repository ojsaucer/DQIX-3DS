#include "dqix3ds/ctr/update.h"

#include <3ds.h>
#include <stdio.h>
#include <string.h>

#include "dqix3ds/sha256.h"
#include "dqix3ds/version.h"

#define DQ_UPDATE_NEW_3DSX "/3ds/dqix3ds-new.3dsx"
#define DQ_UPDATE_NEW_CIA "/3ds/dqix3ds-new.cia"
#define DQ_UPDATE_CHUNK 16384u

static uint8_t s_manifest_text[DQ_UPDATE_MANIFEST_MAX];
static uint8_t s_chunk[DQ_UPDATE_CHUNK];

typedef struct watchdog {
    httpcContext *context;
    volatile bool *finished;
    volatile bool *timed_out;
    volatile bool *exited;
    uint32_t milliseconds;
} watchdog;

typedef struct transfer {
    httpcContext context;
    watchdog watch;
    volatile bool finished;
    volatile bool timed_out;
    volatile bool exited;
    uint32_t content;
    bool httpc_open;
} transfer;

static void set_detail(char *detail, size_t cap, const char *text) {
    if (!detail || cap == 0) {
        return;
    }
    size_t i = 0;
    for (; text[i] && i + 1 < cap; i++) {
        detail[i] = text[i];
    }
    detail[i] = '\0';
}

/* The SDK's httpc has no whole-request timeout: httpcReceiveDataTimeout
 * bounds one receive, not a server that drips a body. A low-priority thread
 * cancels the connection after DQ_UPDATE_TIMEOUT_MS so a dead or slow network
 * cannot hang the app; the main thread stays blocked in httpcReceiveData
 * until the cancel. (This image-provided libctru is CTR-025, older than the
 * pinned commit: httpcInit takes a shared-memory size and the cancel call is
 * httpcCancelConnection.) */
static void watchdog_main(void *argument) {
    watchdog *watch = (watchdog *)argument;
    uint32_t waited = 0;
    for (;;) {
        if (*watch->finished) {
            break;
        }
        if (waited >= watch->milliseconds) {
            *watch->timed_out = true;
            httpcCancelConnection(watch->context);
            break;
        }
        svcSleepThread(10000000LL); /* 10 ms */
        waited += 10u;
    }
    /* The only thing the thread still touches after this write is its own
     * argument, so the waiting thread below knows the pointers in this frame
     * are no longer in use. */
    *watch->exited = true;
}

/* A detached thread must never outlive the stack frame it points into.
 *
 * `open_transfer` hands this thread `&t->watch`, `&t->finished`,
 * `&t->timed_out` and `&t->context`, all inside the caller's frame. After
 * the update check returned, the thread could still wake and write through
 * those pointers — the 2026-12-05 crash on exit (data abort, write, PC in
 * this function). Setting `finished` is not enough: the caller has to wait
 * until the worker has actually left `watchdog_main` before the frame, the
 * httpc context or the httpc session is destroyed. */
static void stop_watchdog(transfer *t) {
    t->finished = true;
    for (uint32_t waited = 0; waited < 250u; waited += 1u) {
        if (t->exited) {
            return;
        }
        svcSleepThread(1000000LL); /* 1 ms */
    }
}

static bool open_transfer(transfer *t, const char *url, uint32_t limit,
                          char *detail, size_t detail_cap) {
    memset(t, 0, sizeof *t);
    if (!dq_update_url_allowed(url, DQ_UPDATE_BASE_URL)) {
        set_detail(detail, detail_cap, "refused-url");
        return false;
    }
    /* 64 KiB of httpc shared memory: enough for one bounded request, small
     * enough never to matter to the app's memory budget. */
    if (R_FAILED(httpcInit(0x10000u))) {
        set_detail(detail, detail_cap, "no-network");
        return false;
    }
    t->httpc_open = true;
    if (R_FAILED(httpcOpenContext(&t->context, HTTPC_METHOD_GET, url, 1))) {
        set_detail(detail, detail_cap, "open-failed");
        httpcExit();
        t->httpc_open = false;
        return false;
    }
    (void)httpcAddRequestHeaderField(&t->context, "User-Agent",
                                     "DQIX-3DS/" DQIX3DS_VERSION);
    (void)httpcAddRequestHeaderField(&t->context, "Accept", "*/*");

    t->watch.context = &t->context;
    t->watch.finished = &t->finished;
    t->watch.timed_out = &t->timed_out;
    t->watch.exited = &t->exited;
    t->watch.milliseconds = DQ_UPDATE_TIMEOUT_MS;
    t->finished = false;
    t->timed_out = false;
    t->exited = false;
    (void)threadCreate(watchdog_main, &t->watch, 0x1000, 0x3C, -2, true);

    if (R_FAILED(httpcBeginRequest(&t->context))) {
        set_detail(detail, detail_cap, t->timed_out ? "timeout"
                                                    : "begin-failed");
        stop_watchdog(t);
        (void)httpcCloseContext(&t->context);
        httpcExit();
        t->httpc_open = false;
        return false;
    }

    u32 status_code = 0;
    if (R_FAILED(httpcGetResponseStatusCode(&t->context, &status_code)) ||
        status_code != 200u) {
        set_detail(detail, detail_cap, t->timed_out ? "timeout"
                                                    : "http-status");
        stop_watchdog(t);
        (void)httpcCloseContext(&t->context);
        httpcExit();
        t->httpc_open = false;
        return false;
    }

    u32 downloaded = 0;
    u32 content = 0;
    if (R_FAILED(httpcGetDownloadSizeState(&t->context, &downloaded,
                                           &content)) ||
        content == 0 || content > limit) {
        set_detail(detail, detail_cap, "manipulated-size");
        stop_watchdog(t);
        (void)httpcCloseContext(&t->context);
        httpcExit();
        t->httpc_open = false;
        return false;
    }
    t->content = content;
    return true;
}

static bool finish_transfer(transfer *t, char *detail, size_t detail_cap) {
    stop_watchdog(t);
    const bool closed = R_SUCCEEDED(httpcCloseContext(&t->context));
    if (t->httpc_open) {
        httpcExit();
        t->httpc_open = false;
    }
    if (t->timed_out) {
        set_detail(detail, detail_cap, "timeout");
        return false;
    }
    if (!closed) {
        set_detail(detail, detail_cap, "close-failed");
        return false;
    }
    return true;
}

static bool fetch_manifest(size_t *length, char *detail, size_t detail_cap) {
    transfer t;
    if (!open_transfer(&t, DQ_UPDATE_MANIFEST_URL, DQ_UPDATE_MANIFEST_MAX,
                       detail, detail_cap)) {
        return false;
    }
    const uint32_t content = t.content;
    size_t total = 0;
    bool received = true;
    while (total < content) {
        uint32_t want = content - (uint32_t)total;
        if (want > 4096u) {
            want = 4096u;
        }
        if (R_FAILED(httpcReceiveData(&t.context, s_manifest_text + total,
                                      want))) {
            received = false;
            break;
        }
        total += want;
    }
    const bool closed = finish_transfer(&t, detail, detail_cap);
    if (!closed) {
        return false;
    }
    if (!received || total != content) {
        set_detail(detail, detail_cap, "receive-failed");
        return false;
    }
    *length = total;
    return true;
}

dq_update_status dq_update_check(dq_update_manifest *manifest, char *detail,
                                 size_t detail_cap) {
    if (manifest == NULL) {
        set_detail(detail, detail_cap, "no-manifest-buffer");
        return DQ_UPDATE_MANIFEST_INVALID;
    }
    memset(manifest, 0, sizeof *manifest);

    size_t length = 0;
    if (!fetch_manifest(&length, detail, detail_cap)) {
        return DQ_UPDATE_MANIFEST_INVALID;
    }
    const char *error = NULL;
    if (!dq_update_parse((const char *)s_manifest_text, length, manifest,
                         &error)) {
        set_detail(detail, detail_cap, error ? error : "manifest-invalid");
        return DQ_UPDATE_MANIFEST_INVALID;
    }
    const dq_update_status status = dq_update_compare(
        manifest, DQIX3DS_VERSION, DQIX3DS_BUILD_ID);
    set_detail(detail, detail_cap,
               status == DQ_UPDATE_MANIFEST_INVALID ? "manifest-invalid"
                                                    : "ok");
    return status;
}

const char *dq_update_destination(const char *artifact_name) {
    if (artifact_name == NULL) {
        return NULL;
    }
    const size_t len = strlen(artifact_name);
    if (len > 5 && strcmp(artifact_name + len - 5, ".3dsx") == 0) {
        return DQ_UPDATE_NEW_3DSX;
    }
    if (len > 4 && strcmp(artifact_name + len - 4, ".cia") == 0) {
        return DQ_UPDATE_NEW_CIA;
    }
    return NULL;
}

bool dq_update_download(const dq_update_file *file, const char *dest,
                        char *detail, size_t detail_cap) {
    if (file == NULL || dest == NULL) {
        set_detail(detail, detail_cap, "no-artifact");
        return false;
    }
    if (dq_update_destination(file->name) == NULL) {
        set_detail(detail, detail_cap, "unsupported-artifact");
        return false;
    }
    if (!dq_update_sha256_hex_ok(file->sha256)) {
        set_detail(detail, detail_cap, "bad-manifest-hash");
        return false;
    }
    if (file->size == 0 || file->size > DQ_UPDATE_MAX_ARTIFACT_BYTES) {
        set_detail(detail, detail_cap, "bad-manifest-size");
        return false;
    }

    transfer t;
    if (!open_transfer(&t, file->url, file->size, detail, detail_cap)) {
        return false;
    }
    if (t.content != file->size) {
        (void)finish_transfer(&t, detail, detail_cap);
        set_detail(detail, detail_cap, "size-mismatch");
        return false;
    }

    FILE *fp = fopen(dest, "wb");
    if (fp == NULL) {
        (void)finish_transfer(&t, detail, detail_cap);
        set_detail(detail, detail_cap, "cannot-write");
        return false;
    }

    dq_sha256_ctx sha;
    dq_sha256_init(&sha);
    uint32_t total = 0;
    bool streamed = true;
    while (total < file->size) {
        uint32_t want = file->size - total;
        if (want > DQ_UPDATE_CHUNK) {
            want = DQ_UPDATE_CHUNK;
        }
        if (R_FAILED(httpcReceiveData(&t.context, s_chunk, want))) {
            streamed = false;
            break;
        }
        if (fwrite(s_chunk, 1, want, fp) != want) {
            streamed = false;
            break;
        }
        dq_sha256_update(&sha, s_chunk, want);
        total += want;
    }
    if (fflush(fp) != 0) {
        streamed = false;
    }
    if (fclose(fp) != 0) {
        streamed = false;
    }

    const bool closed = finish_transfer(&t, detail, detail_cap);
    if (!streamed) {
        remove(dest);
        if (t.timed_out) {
            set_detail(detail, detail_cap, "timeout");
        } else {
            set_detail(detail, detail_cap, "receive-or-write");
        }
        return false;
    }
    if (!closed) {
        remove(dest);
        return false;
    }

    uint8_t digest[DQ_SHA256_BYTES];
    dq_sha256_final(&sha, digest);
    char actual[DQ_SHA256_HEX + 1];
    dq_sha256_digest_hex(digest, actual);
    if (strcmp(actual, file->sha256) != 0) {
        remove(dest);
        set_detail(detail, detail_cap, "sha256-mismatch");
        return false;
    }
    set_detail(detail, detail_cap, "verified");
    return true;
}
