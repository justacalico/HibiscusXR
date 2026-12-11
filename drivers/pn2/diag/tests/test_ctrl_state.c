#include "ctrl_state.h"

#include <stdio.h>
#include <string.h>

static int checks;
static int failures;

#define CHECK(expr) do { \
    checks++; \
    if (!(expr)) { \
        failures++; \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #expr); \
    } \
} while (0)

static void put_be32(uint8_t *p, int32_t value) {
    uint32_t v = (uint32_t)value;
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void put_be64(uint8_t *p, int64_t value) {
    uint64_t v = (uint64_t)value;
    for (int i = 0; i < 8; i++) p[i] = (uint8_t)(v >> (56 - i * 8));
}

static void put_bef32(uint8_t *p, float value) {
    uint32_t v;
    memcpy(&v, &value, 4);
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static void write_pose(uint8_t *p, float base) {
    put_bef32(p + 0, base);
    put_bef32(p + 4, base + 1.0f);
    put_bef32(p + 8, base + 2.0f);
    put_bef32(p + 12, base + 3.0f);
    put_bef32(p + 16, base + 4.0f);
    put_bef32(p + 20, base + 5.0f);
    put_bef32(p + 24, base + 6.0f);
    put_be32(p + 28, (int32_t)(base + 7.0f));
    put_be64(p + 32, (int64_t)(base + 8.0f));
}

static void write_complete_block(uint8_t buf[CTRL_SHARE_SIZE], int which,
                                 float base) {
    buf[CTRL_POSE_FLAG(which)] = CTRL_FLAG_DONE;
    buf[CTRL_KEY_FLAG(which)] = CTRL_FLAG_DONE;
    uint8_t *pose = buf + CTRL_POSE_DATA(which);
    write_pose(pose, base);
    write_pose(pose + 40, base + 10.0f);
    put_bef32(pose + 80, base + 19.0f);
    uint8_t *keys = buf + CTRL_KEY_DATA(which);
    for (int i = 0; i < 11; i++) put_be32(keys + i * 4, 100 + i);
}

static uint64_t fnv_block(const uint8_t *p) {
    uint64_t h = 1469598103934665603ull;
    for (int i = 0; i < 512; i++) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

static void test_decode_empty(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    struct ctrl_state st;
    ctrl_state_decode(buf, CTRL_LEFT, &st);
    CHECK(!st.pose_ok);
    CHECK(!st.keys_ok);
    CHECK(st.fixed.x == 0.0f);
    CHECK(st.fuse.status == 0);
    CHECK(st.keys.battery == 0);
    CHECK(st.head_y == 0.0f);
}

static void test_decode_complete_left(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    write_complete_block(buf, CTRL_LEFT, 1.0f);
    struct ctrl_state st;
    ctrl_state_decode(buf, CTRL_LEFT, &st);
    CHECK(st.pose_ok);
    CHECK(st.keys_ok);
    CHECK(st.head_y == 20.0f);
    CHECK(st.fixed.x == 1.0f);
    CHECK(st.fixed.y == 2.0f);
    CHECK(st.fixed.z == 3.0f);
    CHECK(st.fixed.q0 == 4.0f);
    CHECK(st.fixed.qx == 5.0f);
    CHECK(st.fixed.qy == 6.0f);
    CHECK(st.fixed.qz == 7.0f);
    CHECK(st.fixed.status == 8);
    CHECK(st.fixed.timestamp == 9);
    CHECK(st.fuse.x == 11.0f);
    CHECK(st.fuse.y == 12.0f);
    CHECK(st.fuse.z == 13.0f);
    CHECK(st.fuse.q0 == 14.0f);
    CHECK(st.fuse.qx == 15.0f);
    CHECK(st.fuse.qy == 16.0f);
    CHECK(st.fuse.qz == 17.0f);
    CHECK(st.fuse.status == 18);
    CHECK(st.fuse.timestamp == 19);
    CHECK(st.keys.touch_x == 100);
    CHECK(st.keys.touch_y == 101);
    CHECK(st.keys.home == 102);
    CHECK(st.keys.app == 103);
    CHECK(st.keys.rocker == 104);
    CHECK(st.keys.trigger == 105);
    CHECK(st.keys.battery == 106);
    CHECK(st.keys.a == 107);
    CHECK(st.keys.b == 108);
    CHECK(st.keys.grip_l == 109);
    CHECK(st.keys.grip_r == 110);
}

static void test_decode_right(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    write_complete_block(buf, CTRL_RIGHT, 21.0f);
    struct ctrl_state st;
    ctrl_state_decode(buf, CTRL_RIGHT, &st);
    CHECK(st.pose_ok);
    CHECK(st.keys_ok);
    CHECK(st.fixed.x == 21.0f);
    CHECK(st.fuse.z == 33.0f);
    CHECK(st.keys.trigger == 105);
    CHECK(st.keys.battery == 106);
    CHECK(st.head_y == 40.0f);
}

static void test_decode_flags(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    write_complete_block(buf, CTRL_LEFT, 1.0f);
    buf[CTRL_POSE_FLAG(CTRL_LEFT)] = 0;
    struct ctrl_state st;
    ctrl_state_decode(buf, CTRL_LEFT, &st);
    CHECK(!st.pose_ok);
    CHECK(st.keys_ok);
    CHECK(st.fixed.x == 0.0f);
    CHECK(st.keys.battery == 106);

    write_complete_block(buf, CTRL_LEFT, 1.0f);
    buf[CTRL_KEY_FLAG(CTRL_LEFT)] = 0;
    ctrl_state_decode(buf, CTRL_LEFT, &st);
    CHECK(st.pose_ok);
    CHECK(!st.keys_ok);
    CHECK(st.fuse.status == 18);
    CHECK(st.keys.touch_x == 0);
}

static void test_hash(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    uint64_t zero = ctrl_state_hash(buf, CTRL_LEFT);
    CHECK(zero == fnv_block(buf));
    CHECK(zero != 0);
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) == zero);
    buf[1] = 1;
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) != zero);
    buf[1] = 0;
    buf[511] = 1;
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) != zero);
    buf[511] = 0;
    buf[600] = 1;
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) == zero);
    buf[23] = 77;
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) == fnv_block(buf));
    CHECK(ctrl_state_hash(buf, CTRL_LEFT) != ctrl_state_hash(buf, CTRL_RIGHT));
}

static void test_liveness(void) {
    struct ctrl_live live = {0};
    CHECK(ctrl_live_feed(&live, 10, 0, 1000) == 0);
    CHECK(ctrl_live_feed(&live, 10, 0, 2000) == 0);
    CHECK(ctrl_live_feed(&live, 11, 0, 3000) == 1);
    CHECK(ctrl_live_feed(&live, 11, 0, 3001) == 1);
    CHECK(ctrl_live_feed(&live, 11, 0, 2999 + CTRL_LIVE_NS) == 1);
    CHECK(ctrl_live_feed(&live, 11, 0, 3000 + CTRL_LIVE_NS) == 0);
    CHECK(ctrl_live_feed(&live, 12, 0, 4000 + CTRL_LIVE_NS) == 1);

    memset(&live, 0, sizeof(live));
    CHECK(ctrl_live_feed(&live, 10, 0, 1000) == 0);
    CHECK(ctrl_live_feed(&live, 10, 1, 2000) == 1);
    CHECK(ctrl_live_feed(&live, 10, 0, 1999 + CTRL_LIVE_NS) == 1);
    CHECK(ctrl_live_feed(&live, 10, 0, 2000 + CTRL_LIVE_NS) == 0);

    memset(&live, 0, sizeof(live));
    CHECK(ctrl_live_feed(&live, 0, 0, 1000) == 0);
    CHECK(ctrl_live_feed(&live, 0, 0, 2000) == 0);
    CHECK(ctrl_live_feed(&live, 1, 0, 3000) == 0);
    CHECK(ctrl_live_feed(&live, 2, 0, 4000) == 1);

    memset(&live, 0, sizeof(live));
    CHECK(ctrl_live_feed(&live, 0, 1, 1000) == 1);
}

static void test_block_data(void) {
    uint8_t buf[CTRL_SHARE_SIZE] = {0};
    CHECK(!ctrl_block_has_data(buf, CTRL_LEFT));
    CHECK(!ctrl_block_has_data(buf, CTRL_RIGHT));
    buf[CTRL_POSE_FLAG(CTRL_LEFT)] = CTRL_FLAG_DONE;
    CHECK(!ctrl_block_has_data(buf, CTRL_LEFT));
    buf[CTRL_KEY_FLAG(CTRL_LEFT)] = CTRL_FLAG_DONE;
    CHECK(!ctrl_block_has_data(buf, CTRL_LEFT));

    memset(buf, 0, sizeof(buf));
    buf[1] = 1;
    CHECK(ctrl_block_has_data(buf, CTRL_LEFT));
    memset(buf, 0, sizeof(buf));
    buf[99] = 1;
    CHECK(ctrl_block_has_data(buf, CTRL_LEFT));
    memset(buf, 0, sizeof(buf));
    buf[101] = 1;
    CHECK(ctrl_block_has_data(buf, CTRL_LEFT));
    memset(buf, 0, sizeof(buf));
    buf[511] = 1;
    CHECK(ctrl_block_has_data(buf, CTRL_LEFT));

    memset(buf, 0, sizeof(buf));
    buf[513] = 1;
    CHECK(ctrl_block_has_data(buf, CTRL_RIGHT));
    CHECK(!ctrl_block_has_data(buf, CTRL_LEFT));
    memset(buf, 0, sizeof(buf));
    buf[CTRL_KEY_FLAG(CTRL_RIGHT)] = CTRL_FLAG_DONE;
    CHECK(!ctrl_block_has_data(buf, CTRL_RIGHT));
    memset(buf, 0, sizeof(buf));
    buf[CTRL_POSE_FLAG(CTRL_RIGHT)] = CTRL_FLAG_DONE;
    CHECK(!ctrl_block_has_data(buf, CTRL_RIGHT));
}

static void test_layout(void) {
    CHECK(CTRL_SHARE_SIZE == 1024);
    CHECK(CTRL_POSE_FLAG(CTRL_LEFT) == 0);
    CHECK(CTRL_KEY_FLAG(CTRL_LEFT) == 100);
    CHECK(CTRL_POSE_FLAG(CTRL_RIGHT) == 512);
    CHECK(CTRL_KEY_FLAG(CTRL_RIGHT) == 612);
    CHECK(CTRL_POSE_DATA(CTRL_RIGHT) == 516);
}

int main(void) {
    test_decode_empty();
    test_decode_complete_left();
    test_decode_right();
    test_decode_flags();
    test_hash();
    test_liveness();
    test_block_data();
    test_layout();
    printf("test_ctrl_state: %d checks, %d failure(s)\n", checks, failures);
    return failures == 0 ? 0 : 1;
}
