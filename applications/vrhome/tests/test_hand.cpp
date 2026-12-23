#include "test.h"

#include "input/hand_state.h"
#include "input/hand_pose.h"
#include "math/mat4.h"

#include <cstdio>
#include <cstring>
#include <unistd.h>

void testHand() {
    char path[] = "/tmp/handshare_testXXXXXX";
    int fd = mkstemp(path);
    CHECK(fd >= 0);
    if (fd >= 0) close(fd);

    hand_share w{};
    CHECK(hand_share_create(&w, path) == 0);

    hand_state hs[HAND_COUNT]{};
    hs[HAND_LEFT].flags = HAND_FLAG_TRACKED;
    hs[HAND_LEFT].palm[0] = 0.1f;
    hs[HAND_LEFT].palm[3] = 1.0f;
    hs[HAND_LEFT].joints[10].px = 0.25f;
    hs[HAND_LEFT].joints[10].qw = 1.0f;
    hs[HAND_LEFT].joints[10].radius = 0.011f;
    hs[HAND_RIGHT].joints[5].px = -9.0f;

    const float rig[7] = {0.01f, 0.02f, 0.03f, 0.0f, 0.0f, 0.0f, 1.0f};
    hand_share_set_rig(&w, rig);
    CHECK(hand_share_write(&w, 424242, hs) == 0);

    hand_share r{};
    CHECK(hand_share_open(&r, path) == 0);
    hand_snapshot snap{};
    CHECK(hand_share_read(&r, &snap) == 0);
    CHECK(snap.timestamp_ns == 424242);
    CHECK(snap.rig_ok);
    CHECK_F(snap.rig[1], 0.02f, 1e-6f);
    CHECK_F(snap.rig[6], 1.0f, 1e-6f);
    CHECK(snap.hands[HAND_LEFT].flags & HAND_FLAG_TRACKED);
    CHECK_F(snap.hands[HAND_LEFT].palm[0], 0.1f, 1e-6f);
    CHECK_F(snap.hands[HAND_LEFT].joints[10].px, 0.25f, 1e-6f);
    CHECK_F(snap.hands[HAND_LEFT].joints[10].qw, 1.0f, 1e-6f);
    CHECK_F(snap.hands[HAND_LEFT].joints[10].radius, 0.011f, 1e-6f);
    CHECK(!(snap.hands[HAND_RIGHT].flags & HAND_FLAG_TRACKED));
    CHECK_F(snap.hands[HAND_RIGHT].joints[5].px, -9.0f, 1e-6f);

    hs[HAND_LEFT].joints[10].px = 0.5f;
    CHECK(hand_share_write(&w, 424243, hs) == 0);
    CHECK(hand_share_read(&r, &snap) == 0);
    CHECK(snap.timestamp_ns == 424243);
    CHECK_F(snap.hands[HAND_LEFT].joints[10].px, 0.5f, 1e-6f);

    const uint32_t bad = 0xdead;
    memcpy((void*)(w.map + HAND_HDR_VERSION), &bad, 4);
    CHECK(hand_share_read(&r, &snap) != 0);

    hand_share_close(&r);
    hand_share_close(&w);
    remove(path);
}

void testHandPose() {
    const float rig[7] = {0.1f, 0.2f, 0.3f, 0.0f, 0.0f, 0.0f, 1.0f};
    Mat4 m = rigToMat(rig);
    CHECK_F(m.m[12], 0.1f, 1e-6f);
    CHECK_F(m.m[13], 0.2f, 1e-6f);
    CHECK_F(m.m[14], 0.3f, 1e-6f);
    CHECK_F(m.m[0], 1.0f, 1e-6f);

    float out[3];
    const float cam[3] = {0.01f, -0.02f, 0.5f};
    handJointWorld(identity(), m, cam, out);
    CHECK_F(out[0], 0.11f, 1e-6f);
    CHECK_F(out[1], 0.18f, 1e-6f);
    CHECK_F(out[2], 0.8f, 1e-6f);

    const float rigFlip[7] = {0, 0, 0, 0.0f, 1.0f, 0.0f, 0.0f};
    handJointWorld(identity(), rigToMat(rigFlip), cam, out);
    CHECK_F(out[0], -0.01f, 1e-5f);
    CHECK_F(out[1], -0.02f, 1e-5f);
    CHECK_F(out[2], -0.5f, 1e-5f);

    Pinch p;
    CHECK(pinchEdge(p, 0.05f, true, 0) == -1);
    CHECK(pinchEdge(p, 0.02f, true, 10) == 1);
    CHECK(pinchEdge(p, 0.02f, true, 20) == -1);
    CHECK(pinchEdge(p, 0.028f, true, 30) == -1);
    CHECK(pinchEdge(p, 0.05f, true, 40) == -1);
    CHECK(pinchEdge(p, 0.05f, true, 200) == 0);
    CHECK(pinchEdge(p, 0.01f, true, 300) == 1);
    CHECK(pinchEdge(p, 0.01f, false, 400) == 0);
    CHECK(!p.down);
}

void testHandFrame() {
    hand_snapshot snap{};
    HandFrame frame;
    const long long now = 1000;
    snap.timestamp_ns = now * 1000000ll;
    snap.rig_ok = 1;
    snap.rig[6] = 1.0f;
    snap.hands[HAND_LEFT].flags = HAND_FLAG_TRACKED;
    snap.hands[HAND_LEFT].joints[kJThumbTip].px = 0.0f;
    snap.hands[HAND_LEFT].joints[kJThumbTip].py = 0.0f;
    snap.hands[HAND_LEFT].joints[kJThumbTip].pz = -0.4f;
    snap.hands[HAND_LEFT].joints[kJIndexTip].px = 0.01f;
    snap.hands[HAND_LEFT].joints[kJIndexTip].py = 0.0f;
    snap.hands[HAND_LEFT].joints[kJIndexTip].pz = -0.4f;

    handFrameTick(snap, identity(), true, now, &frame);
    CHECK(frame.tracked[HAND_LEFT]);
    CHECK(!frame.tracked[HAND_RIGHT]);
    CHECK(frame.pinchEvent[HAND_LEFT] == 1);
    CHECK_F(frame.joints[HAND_LEFT][kJThumbTip][2], -0.4f, 1e-6f);

    {
        Mat4 pose = rotY(90.0f);
        pose.m[12] = 1.0f; pose.m[13] = 2.0f; pose.m[14] = 3.0f;
        handFrameTick(snap, invertRigid(pose), true, now, &frame);
        CHECK_F(frame.joints[HAND_LEFT][kJThumbTip][0], 0.6f, 1e-4f);
        CHECK_F(frame.joints[HAND_LEFT][kJThumbTip][1], 2.0f, 1e-4f);
        CHECK_F(frame.joints[HAND_LEFT][kJThumbTip][2], 3.0f, 1e-4f);
    }

    handFrameTick(snap, identity(), true, now + 10, &frame);
    CHECK(frame.pinchEvent[HAND_LEFT] == -1);
    CHECK(frame.pinch[HAND_LEFT].down);

    handFrameTick(snap, identity(), false, now + 100, &frame);
    CHECK(frame.tracked[HAND_LEFT]);
    CHECK(frame.pinchEvent[HAND_LEFT] == 0);
    CHECK(!frame.pinch[HAND_LEFT].down);

    snap.timestamp_ns = 1;
    handFrameTick(snap, identity(), true, now + 100, &frame);
    CHECK(!frame.tracked[HAND_LEFT]);

    snap.timestamp_ns = now * 1000000ll;
    snap.rig_ok = 0;
    handFrameTick(snap, identity(), true, now + 200, &frame);
    CHECK(!frame.tracked[HAND_LEFT]);
}
