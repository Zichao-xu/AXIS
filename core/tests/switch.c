// Linux hybrid.sh fixture. Two independent one-way streams on a single monotonic clock.
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sched.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

// Twenty probes per 100 ms km_tick. Reuse hybrid.sh's 1 s settling and 8 s recovery windows.
enum { STEP_MS = 5, SECOND = 1000 / STEP_MS, PROBES = 9 * SECOND };
typedef struct {
    struct sockaddr_in addr;
    int rejected, last_seq, before, after;
    int64_t received[PROBES];
    int64_t last, left, right;
} stream;

static void require(int ok, const char *what) {
    if (!ok) { perror(what); exit(1); }
}

static int64_t now(void) {
    struct timespec ts;
    require(!clock_gettime(CLOCK_MONOTONIC, &ts), "clock_gettime");
    return ts.tv_sec * 1000000000LL + ts.tv_nsec;
}

// A wildcard bind survives deletion of the original tunnel address.
static int endpoint(const char *ns, const char *ip, struct sockaddr_in *addr) {
    int fd = open(ns, O_RDONLY | O_CLOEXEC);
    require(fd >= 0 && !setns(fd, CLONE_NEWNET), ns);
    close(fd);
    int s = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, 0);
    addr->sin_family = AF_INET;
    socklen_t len = sizeof *addr;
    require(s >= 0 && !bind(s, (void *)addr, len) && !getsockname(s, (void *)addr, &len), "UDP bind");
    require(inet_pton(AF_INET, ip, &addr->sin_addr) == 1, "fixture address");
    return s;
}

static void receive(int fd, stream *src, int seq, int64_t cut) {
    int n;
    struct sockaddr_in peer;
    socklen_t len = sizeof peer;
    ssize_t bytes = recvfrom(fd, &n, sizeof n, MSG_TRUNC, (void *)&peer, &len);
    int64_t t = now();
    require(bytes >= 0, "recvfrom");
    if (bytes != sizeof n || peer.sin_addr.s_addr != src->addr.sin_addr.s_addr ||
        peer.sin_port != src->addr.sin_port || n < 0 || n > seq || src->received[n]) {
        fprintf(stderr, "unexpected or duplicate probe\n");
        exit(1);
    }
    src->received[n] = t;
    if (cut && src->last && t - src->last > src->right - src->left) {
        src->before = src->last_seq;
        src->after = n;
        src->left = src->last;
        src->right = t;
    }
    src->last_seq = n;
    src->last = t;
}

static int report(const stream *s, const char *direction, int64_t cut) {
    int missing = 0, first = -1, last = -1;
    for (int i = 0; i < PROBES; i++) {
        if (s->received[i]) continue;
        if (!missing) first = i;
        missing++;
        last = i;
    }
    printf("%s attempts=%d received=%d missing=%d local_errors=%d sent_unreceived=%d "
           "first_last_missing=%d..%d gap_seq=%d..%d gap_ms=%.3f edges_ms=%+.3f..%+.3f\n",
           direction, PROBES, PROBES - missing, missing, s->rejected, missing - s->rejected,
           first, last, s->before, s->after, (s->right - s->left) / 1e6, (s->left - cut) / 1e6, (s->right - cut) / 1e6);
    // A later scheduling stall can exceed the actual gap around missing probes.
    if (first > 0 && last < PROBES - 1) {
        int next = first + 1;
        while (!s->received[next]) next++;
        printf("first_loss %s seq=%d..%d gap_ms=%.3f edges_ms=%+.3f..%+.3f\n", direction,
               first - 1, next, (s->received[next] - s->received[first-1]) / 1e6,
               (s->received[first-1] - cut) / 1e6, (s->received[next] - cut) / 1e6);
    }
    // Demand complete delivery before removal and throughout the final second.
    return (missing && first < SECOND) || last >= PROBES - SECOND || !s->right;
}

int main(int argc, char **argv) {
    if (argc < 4) return 2;
    int home = open("/proc/self/ns/net", O_RDONLY | O_CLOEXEC);
    stream src[2] = {0};
    struct pollfd fds[2] = {
        {endpoint("/run/netns/ac1", argv[1], &src[0].addr), POLLIN, 0},
        {endpoint("/run/netns/ac2", argv[2], &src[1].addr), POLLIN, 0}
    };
    require(home >= 0 && !setns(home, CLONE_NEWNET), "restore namespace");
    close(home);
    pid_t child = -1;
    const int64_t step = STEP_MS * 1000000LL;
    int64_t cut = 0, previous = 0, max_step = 0, end = now();
    for (int seq = 0; seq < PROBES; seq++) {
        if (seq == SECOND) {
            cut = now();
            child = fork();
            require(child >= 0, "fork");
            if (!child) { execvp(argv[3], argv + 3); perror(argv[3]); _exit(127); }
        }
        int64_t t = now();
        if (previous && t - previous > max_step) max_step = t - previous;
        previous = t;
        for (int i = 0; i < 2; i++) {
            struct sockaddr_in *to = &src[1-i].addr;
            if (sendto(fds[i].fd, &seq, sizeof seq, 0, (void *)to, sizeof *to) < 0) {
                require(errno == ENETUNREACH || errno == EHOSTUNREACH || errno == ENETDOWN ||
                        errno == EADDRNOTAVAIL, "sendto");
                src[i].rejected++;
            }
        }
        // Pace against absolute deadlines. Skip missed time slots instead of sending a burst.
        end += step;
        if (end <= t) end = t + step;
        if (seq == PROBES - 1) end = t + 1000000000LL; // drain as for ping -W 1
        for (;;) {
            int64_t left = end - now();
            if (left <= 0) break;
            struct timespec wait = {left / 1000000000, left % 1000000000};
            int ready = ppoll(fds, 2, &wait, NULL);
            if (ready < 0 && errno == EINTR) continue;
            require(ready >= 0, "ppoll");
            if (!ready) break;
            for (int i = 0; i < 2; i++)
                if (fds[i].revents) receive(fds[i].fd, &src[1-i], seq, cut);
        }
    }
    int status;
    require(waitpid(child, &status, 0) == child, "waitpid");
    printf("cut_ns=%lld probe=%d ", (long long)cut, getpid());
    printf("switch_seq=%d target_ms=%d max_send_step_ms=%.3f\n", SECOND, STEP_MS, max_step / 1e6);
    int a = report(&src[0], "A->B", cut);
    int b = report(&src[1], "B->A", cut);
    return status || a || b;
}
