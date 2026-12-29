// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#include <stdio.h>
#include <string.h>
#include "axis/core.h"
#include "axis/device.h"
#include "axis/crypto.h"

int main(int argc, char **argv) {
    unsigned char seed[32];
    axis_device dev;
    if (axis_randombytes(seed, sizeof seed) || axis_device_init(&dev, seed, 1)) return 1;
    axis_wipe(seed, sizeof seed);
    axis_device_free(&dev);
    if (axiscore_run("relative", "profile") != -1) return 1;
    puts(axiscore_version());
    if (argc == 3) return axiscore_run(argv[1], argv[2]);
    return argc == 2 && !strcmp(argv[1], axiscore_version()) ? 0 : 1;
}
