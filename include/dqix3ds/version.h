/* DQIX-3DS build identity. */
#ifndef DQIX3DS_VERSION_H
#define DQIX3DS_VERSION_H

#define DQIX3DS_VERSION "0.1.0-m2"

/* Overridden by the build (-DDQIX3DS_BUILD_ID="...") with build-id.txt when
 * it exists, otherwise the short git hash.
 * Never derived at runtime: a report must identify the binary that produced it. */
#ifndef DQIX3DS_BUILD_ID
#define DQIX3DS_BUILD_ID "dev"
#endif

/* Report schema version written into dqix3ds-report.json. */
#define DQIX3DS_REPORT_SCHEMA 1

#endif /* DQIX3DS_VERSION_H */
