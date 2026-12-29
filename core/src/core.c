// SPDX-FileCopyrightText: 2026 NERV Systems Lab
// SPDX-License-Identifier: GPL-2.0-only OR Apache-2.0
#ifdef AXISCORE_VERSION
#include "axis/core.h"
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#include <stdio.h>
#else
#include <errno.h>
#include <spawn.h>
#include <sys/wait.h>
extern char **environ;
#endif

const char *axiscore_version(void) { return AXISCORE_VERSION; }

int axiscore_run(const char *engine, const char *profile) {
    if (!engine || !profile) return -1;
#ifdef _WIN32
    char args[2 * MAX_PATH + 16];
    STARTUPINFOA startup = { .cb = sizeof startup };
    PROCESS_INFORMATION child;
    if (strlen(engine) >= MAX_PATH || strlen(profile) >= MAX_PATH ||
        strlen(engine) < 3 || strlen(profile) < 3 ||
        strncmp(engine + 1, ":\\", 2) || strncmp(profile + 1, ":\\", 2) ||
        strchr(engine, '"') || strchr(profile, '"')) return -1;
    snprintf(args, sizeof args, "\"%s\" -f \"%s\"", engine, profile);
    if (!CreateProcessA(engine, args, NULL, NULL, FALSE, 0, NULL, NULL, &startup, &child)) return -1;
    CloseHandle(child.hThread);
    DWORD code;
    int ok = WaitForSingleObject(child.hProcess, INFINITE) == WAIT_OBJECT_0 &&
             GetExitCodeProcess(child.hProcess, &code);
    CloseHandle(child.hProcess);
    return ok ? (int)code : -1;
#else
    pid_t child;
    int status;
    char *args[] = { (char *)engine, "-f", (char *)profile, NULL };
    if (*engine != '/' || *profile != '/' ||
        posix_spawn(&child, engine, NULL, NULL, args, environ)) return -1;
    while (waitpid(child, &status, 0) < 0) if (errno != EINTR) return -1;
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
#endif
}
#endif
