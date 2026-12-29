/* SPDX-FileCopyrightText: 2026 NERV Systems Lab */
/* SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0 */
#pragma once
#ifdef __cplusplus
extern "C" {
#endif
const char *axiscore_version(void);
// Run a dedicated tunnel process until it stops. Supply absolute trusted paths.
// Returns its exit status or -1 on launch/wait failure. Inherits console signals.
int axiscore_run(const char *engine, const char *profile);
#ifdef __cplusplus
}
#endif
