#define _POSIX_C_SOURCE 200809L

#include "ctrl_state.h"

#include <errno.h>
#include <fcntl.h>
#include <inttypes.h>
#include <math.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define DIAG_SCHEMA "pn2-ctrl-diag/1"
#define DIAG_VERSION "1"
#define OBSERVE_PERIOD_NS 100000000l

struct diag_options {
    const char *path;
    const char *file;
    int slot;
    bool path_set;
    bool json;
    bool observe;
    bool probe;
    bool raw;
};

struct slot_report {
    int which;
    uint8_t pose_flag;
    uint8_t key_flag;
    uint64_t hash;
    bool data;
    const char *status;
    struct ctrl_state state;
};

static void usage(FILE *out) {
    fprintf(out,
            "usage: pn2_ctrl_diag [--path PATH | --file CAPTURE] [--slot left|right|both]\n"
            "                     [--json] [--observe] [--probe] [--raw]\n"
            "                     [--version] [--help]\n"
            "\n"
            "Read-only CtrlShareMem diagnostic. --path reads the live file, --file reads\n"
            "a captured 1024 byte snapshot. Exit status is 0 complete, 2 no data,\n"
            "3 incomplete flags, or 1 usage/IO.\n");
}

static int parse_slot(const char *arg) {
    if (!strcmp(arg, "left") || !strcmp(arg, "0")) return CTRL_LEFT;
    if (!strcmp(arg, "right") || !strcmp(arg, "1")) return CTRL_RIGHT;
    if (!strcmp(arg, "both")) return -1;
    return -2;
}

static int parse_args(int argc, char **argv, struct diag_options *opt) {
    memset(opt, 0, sizeof(*opt));
    opt->slot = -1;
    opt->path = CTRL_SHARE_PATH;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--path")) {
            if (++i >= argc) return -1;
            opt->path = argv[i];
            opt->path_set = true;
        } else if (!strcmp(argv[i], "--file")) {
            if (++i >= argc) return -1;
            opt->file = argv[i];
        } else if (!strcmp(argv[i], "--slot")) {
            if (++i >= argc) return -1;
            opt->slot = parse_slot(argv[i]);
            if (opt->slot == -2) return -1;
        } else if (!strcmp(argv[i], "--json")) {
            opt->json = true;
        } else if (!strcmp(argv[i], "--observe")) {
            opt->observe = true;
        } else if (!strcmp(argv[i], "--probe")) {
            opt->probe = true;
        } else if (!strcmp(argv[i], "--raw")) {
            opt->raw = true;
        } else if (!strcmp(argv[i], "--version")) {
            printf("pn2-ctrl-diag %s\n", DIAG_VERSION);
            exit(0);
        } else if (!strcmp(argv[i], "--help")) {
            usage(stdout);
            exit(0);
        } else {
            return -1;
        }
    }
    if (opt->file && (opt->path_set || opt->probe)) return -1;
    return 0;
}

static void selected_slots(int slot, int out[2], int *count) {
    if (slot < 0) {
        out[0] = CTRL_LEFT;
        out[1] = CTRL_RIGHT;
        *count = 2;
    } else {
        out[0] = slot;
        *count = 1;
    }
}

static int read_capture(const char *path, uint8_t buf[CTRL_SHARE_SIZE]) {
    int fd = open(path, O_RDONLY | O_CLOEXEC);
    if (fd < 0) {
        fprintf(stderr, "open %s: %s\n", path, strerror(errno));
        return -1;
    }
    size_t got = 0;
    while (got < CTRL_SHARE_SIZE) {
        ssize_t r = read(fd, buf + got, CTRL_SHARE_SIZE - got);
        if (r == 0) break;
        if (r < 0) {
            if (errno == EINTR) continue;
            fprintf(stderr, "read %s: %s\n", path, strerror(errno));
            close(fd);
            return -1;
        }
        got += (size_t)r;
    }
    if (got == CTRL_SHARE_SIZE) {
        uint8_t extra;
        ssize_t r;
        do {
            r = read(fd, &extra, 1);
        } while (r < 0 && errno == EINTR);
        if (r < 0) {
            fprintf(stderr, "read %s: %s\n", path, strerror(errno));
            close(fd);
            return -1;
        }
        if (r != 0) got++;
    }
    close(fd);
    if (got != CTRL_SHARE_SIZE) {
        if (got > CTRL_SHARE_SIZE) {
            fprintf(stderr, "%s: larger than %u bytes\n", path,
                    (unsigned)CTRL_SHARE_SIZE);
        } else {
            fprintf(stderr, "%s: expected %u bytes, got %zu\n", path,
                    (unsigned)CTRL_SHARE_SIZE, got);
        }
        return -1;
    }
    return 0;
}

static void fill_report(const uint8_t buf[CTRL_SHARE_SIZE], int which,
                        struct slot_report *report) {
    report->which = which;
    report->pose_flag = buf[CTRL_POSE_FLAG(which)];
    report->key_flag = buf[CTRL_KEY_FLAG(which)];
    report->hash = ctrl_state_hash(buf, which);
    report->data = ctrl_block_has_data(buf, which) != 0;
    ctrl_state_decode(buf, which, &report->state);

    bool writing = report->pose_flag == CTRL_FLAG_WRITING ||
                   report->key_flag == CTRL_FLAG_WRITING;
    bool invalid_flag = report->pose_flag > CTRL_FLAG_DONE ||
                        report->key_flag > CTRL_FLAG_DONE;
    if (writing || invalid_flag) {
        report->status = "incomplete";
    } else if (!report->data) {
        report->status = "no-data";
    } else if (!report->state.pose_ok || !report->state.keys_ok) {
        report->status = "incomplete";
    } else {
        report->status = "complete";
    }
}

static int probe_wire(const char *path, int slot) {
    struct ctrl_probe probe = {0};
    int which = slot < 0 ? -1 : slot;
    if (!ctrl_probe_start(&probe, path, which, CTRL_PROBE_SPIN_NS)) return 0;
    int verdict = 0;
    for (int i = 0; i < 200 && verdict == 0; i++) {
        verdict = ctrl_probe_poll(&probe);
        if (verdict != 0) break;
        struct timespec ts = {0, 1000000};
        nanosleep(&ts, NULL);
    }
    if (verdict == 0) ctrl_probe_wait(&probe);
    return verdict > 0;
}

static void json_string(const char *s) {
    putchar('"');
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') {
            putchar('\\');
            putchar(c);
        } else if (c == '\n') {
            fputs("\\n", stdout);
        } else if (c < 0x20) {
            printf("\\u%04x", c);
        } else {
            putchar(c);
        }
    }
    putchar('"');
}

static void json_float(float value) {
    if (isfinite(value)) {
        printf("%.9g", (double)value);
    } else {
        fputs("null", stdout);
    }
}

static void print_pose_json(const struct ctrl_pose *pose) {
    fputs("{\"position\":[", stdout);
    json_float(pose->x);
    putchar(',');
    json_float(pose->y);
    putchar(',');
    json_float(pose->z);
    fputs("],\"orientation\":[", stdout);
    json_float(pose->q0);
    putchar(',');
    json_float(pose->qx);
    putchar(',');
    json_float(pose->qy);
    putchar(',');
    json_float(pose->qz);
    fputs("],\"status\":", stdout);
    printf("%" PRId32 ",\"timestamp\":%" PRId64 "}", pose->status, pose->timestamp);
}

static void print_raw_hex(const uint8_t buf[CTRL_SHARE_SIZE], int which) {
    const uint8_t *p = buf + which * 512;
    for (int i = 0; i < 512; i++) printf("%02x", p[i]);
}

static void print_json_sample(const struct diag_options *opt,
                              const uint8_t buf[CTRL_SHARE_SIZE],
                              const struct slot_report *reports, int count,
                              int probe_edge, unsigned long sequence) {
    const char *source = opt->file ? opt->file : opt->path;
    fputs("{\"schema\":", stdout);
    json_string(DIAG_SCHEMA);
    fputs(",\"sequence\":", stdout);
    printf("%lu", sequence);
    fputs(",\"source\":{\"kind\":", stdout);
    json_string(opt->file ? "file" : "live");
    fputs(",\"path\":", stdout);
    json_string(source);
    fputs("},\"probe\":{\"requested\":", stdout);
    fputs(opt->probe ? "true" : "false", stdout);
    fputs(",\"edge\":", stdout);
    if (opt->probe) {
        fputs(probe_edge ? "true" : "false", stdout);
    } else {
        fputs("null", stdout);
    }
    fputs("},\"slots\":[", stdout);
    for (int i = 0; i < count; i++) {
        const struct slot_report *r = &reports[i];
        const struct ctrl_keys *k = &r->state.keys;
        if (i) putchar(',');
        fputs("{\"slot\":", stdout);
        json_string(r->which == CTRL_LEFT ? "left" : "right");
        fputs(",\"status\":", stdout);
        json_string(r->status);
        printf(",\"pose_flag\":%u,\"key_flag\":%u,\"pose_ok\":%s,\"keys_ok\":%s,"
               "\"data\":%s,\"hash\":\"%016" PRIx64 "\",",
               r->pose_flag, r->key_flag,
               r->state.pose_ok ? "true" : "false",
               r->state.keys_ok ? "true" : "false",
               r->data ? "true" : "false", r->hash);
        fputs("\"fixed\":", stdout);
        print_pose_json(&r->state.fixed);
        fputs(",\"fused\":", stdout);
        print_pose_json(&r->state.fuse);
        fputs(",\"head_y\":", stdout);
        json_float(r->state.head_y);
        fputs(",\"keys\":{\"touch\":[", stdout);
        printf("%" PRId32 ",%" PRId32 "],\"home\":%" PRId32
               ",\"app\":%" PRId32 ",\"rocker\":%" PRId32
               ",\"trigger\":%" PRId32 ",\"battery\":%" PRId32
               ",\"a\":%" PRId32 ",\"b\":%" PRId32
               ",\"grip_l\":%" PRId32 ",\"grip_r\":%" PRId32 "}",
               k->touch_x, k->touch_y, k->home, k->app, k->rocker,
               k->trigger, k->battery, k->a, k->b, k->grip_l, k->grip_r);
        if (opt->raw) {
            fputs(",\"raw_hex\":\"", stdout);
            print_raw_hex(buf, r->which);
            putchar('"');
        }
        putchar('}');
    }
    fputs("]}\n", stdout);
}

static void print_text_sample(const struct diag_options *opt,
                              const uint8_t buf[CTRL_SHARE_SIZE],
                              const struct slot_report *reports, int count,
                              int probe_edge, unsigned long sequence) {
    if (opt->observe) printf("sample %lu\n", sequence);
    if (opt->probe) printf("probe: %s\n", probe_edge ? "edge" : "quiet");
    for (int i = 0; i < count; i++) {
        const struct slot_report *r = &reports[i];
        const struct ctrl_pose *fuse = &r->state.fuse;
        const struct ctrl_pose *fixed = &r->state.fixed;
        const struct ctrl_keys *k = &r->state.keys;
        printf("%s: %s flags=%u/%u data=%s hash=%016" PRIx64 "\n",
               r->which == CTRL_LEFT ? "left" : "right", r->status,
               r->pose_flag, r->key_flag, r->data ? "yes" : "no", r->hash);
        printf("  fused pos=%.3f %.3f %.3f quat=%.3f %.3f %.3f %.3f status=%" PRId32
               " ts=%" PRId64 "\n",
               fuse->x, fuse->y, fuse->z, fuse->q0, fuse->qx, fuse->qy,
               fuse->qz, fuse->status, fuse->timestamp);
        printf("  fixed pos=%.3f %.3f %.3f quat=%.3f %.3f %.3f %.3f status=%" PRId32
               " ts=%" PRId64 "\n",
               fixed->x, fixed->y, fixed->z, fixed->q0, fixed->qx, fixed->qy,
               fixed->qz, fixed->status, fixed->timestamp);
        printf("  keys touch=%" PRId32 ",%" PRId32 " home=%" PRId32
               " app=%" PRId32 " rocker=%" PRId32 " trigger=%" PRId32
               " battery=%" PRId32 " a=%" PRId32 " b=%" PRId32
               " grip=%" PRId32 ",%" PRId32 "\n",
               k->touch_x, k->touch_y, k->home, k->app, k->rocker,
               k->trigger, k->battery, k->a, k->b, k->grip_l, k->grip_r);
        if (opt->raw) {
            fputs("  raw ", stdout);
            print_raw_hex(buf, r->which);
            putchar('\n');
        }
    }
}

static int sample_exit_status(const struct slot_report *reports, int count) {
    bool all_no_data = true;
    bool incomplete = false;
    for (int i = 0; i < count; i++) {
        if (strcmp(reports[i].status, "no-data") != 0) all_no_data = false;
        if (!strcmp(reports[i].status, "incomplete")) incomplete = true;
    }
    if (all_no_data) return 2;
    if (incomplete) return 3;
    return 0;
}

static void sleep_observe_period(void) {
    struct timespec ts = {0, OBSERVE_PERIOD_NS};
    nanosleep(&ts, NULL);
}

int main(int argc, char **argv) {
    struct diag_options opt;
    if (parse_args(argc, argv, &opt) != 0) {
        usage(stderr);
        return 1;
    }

    int indexes[2];
    int count;
    selected_slots(opt.slot, indexes, &count);
    uint8_t buf[CTRL_SHARE_SIZE];
    struct ctrl_share share;
    bool share_open = false;
    if (opt.observe && !opt.file) {
        if (ctrl_share_open(&share, opt.path) != 0) {
            fprintf(stderr, "open %s: %s\n", opt.path, strerror(errno));
            return 1;
        }
        share_open = true;
    }

    unsigned long sequence = 0;
    int exit_status = 0;
    for (;;) {
        if (opt.file) {
            if (read_capture(opt.file, buf) != 0) {
                exit_status = 1;
                break;
            }
        } else if (share_open) {
            if (ctrl_share_snapshot(&share, buf) != 0) {
                fprintf(stderr, "snapshot %s failed\n", opt.path);
                exit_status = 1;
                break;
            }
        } else {
            struct ctrl_share once;
            if (ctrl_share_open(&once, opt.path) != 0) {
                fprintf(stderr, "open %s: %s\n", opt.path, strerror(errno));
                exit_status = 1;
                break;
            }
            int rc = ctrl_share_snapshot(&once, buf);
            ctrl_share_close(&once);
            if (rc != 0) {
                fprintf(stderr, "snapshot %s failed\n", opt.path);
                exit_status = 1;
                break;
            }
        }

        struct slot_report reports[2];
        for (int i = 0; i < count; i++) fill_report(buf, indexes[i], &reports[i]);
        int probe_edge = opt.probe ? probe_wire(opt.file ? opt.file : opt.path, opt.slot) : 0;
        if (opt.json) {
            print_json_sample(&opt, buf, reports, count, probe_edge, sequence);
        } else {
            print_text_sample(&opt, buf, reports, count, probe_edge, sequence);
        }
        fflush(stdout);
        exit_status = sample_exit_status(reports, count);
        sequence++;
        if (!opt.observe) break;
        sleep_observe_period();
    }

    if (share_open) ctrl_share_close(&share);
    return exit_status;
}
