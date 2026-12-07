/* Physical ARM11 configuration: the console's own clock and cache policy.
 *
 * This is the other half of the correction #2 split. Guest code talks to the
 * ARM946E-S CP15 model (dqix3ds/cp15_guest.h). The *host* ARM11 configuration
 * is this interface, and it has no connection to the guest CP15 path: the
 * resolver registry (dq_cp15_*) never calls it, and nothing here is reachable
 * from an MRC/MCR the game executes. Only the platform layer (src/ctr) is
 * expected to install an implementation; on the host the default is "no ops
 * installed", which makes an accidental call fail visibly instead of silently
 * pretending to configure a console.
 *
 * Why a separate interface rather than calls sprinkled in the runtime: the
 * bug class the directive names is exactly borrowing a physical concept for a
 * guest one (or the reverse). Keeping the two behind different headers, with
 * different callers, makes that conflation a compile-time-visible mistake.
 *
 * Libctru-free: the ops table is filled by the platform layer.
 */
#ifndef DQIX3DS_HOST_ARM11_H
#define DQIX3DS_HOST_ARM11_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif


typedef struct dq_host_arm11_config {
    unsigned clock_mhz;    /* requested ARM11 clock, e.g. 268 or 804 */
    bool caches_enabled;   /* host cache policy for the port's own code */
} dq_host_arm11_config;

typedef struct dq_host_arm11_ops {
    const char *name; /* named in diagnostics; never NULL when installed */
    /* Applies the configuration to the real console. Returns false when the
     * platform cannot honour it (the caller reports, never assumes). */
    bool (*apply)(void *context, const dq_host_arm11_config *config);
} dq_host_arm11_ops;

/* Installs the platform implementation. One at a time; false when another is
 * installed or the record is incomplete. */
bool dq_host_arm11_install(const dq_host_arm11_ops *ops, void *context);
void dq_host_arm11_uninstall(void);

/* The installed ops, or NULL. */
const dq_host_arm11_ops *dq_host_arm11_ops_get(void);

/* Applies a configuration through the installed ops. False when none is
 * installed; the call is still counted so a test can prove the guest path
 * never reached here. */
bool dq_host_arm11_apply(const dq_host_arm11_config *config);

/* Number of apply() attempts since init, whatever their result. */
unsigned dq_host_arm11_apply_count(void);
void dq_host_arm11_reset_count(void);

#ifdef __cplusplus
}
#endif
#endif /* DQIX3DS_HOST_ARM11_H */
