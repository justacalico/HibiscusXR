#include "hand_pose.h"

#include <cmath>
#include <cstring>

const int kHandBones[][2] = {
    {kJPalm, kJWrist},
    // thumb
    {kJWrist, 2}, {2, 3}, {3, 4}, {4, 5},
    // index
    {kJWrist, 6}, {6, 7}, {7, 8}, {8, 9}, {9, 10},
    // middle
    {kJWrist, 11}, {11, 12}, {12, 13}, {13, 14}, {14, 15},
    // ring
    {kJWrist, 16}, {16, 17}, {17, 18}, {18, 19}, {19, 20},
    // little
    {kJWrist, 21}, {21, 22}, {22, 23}, {23, 24}, {24, 25},
};
static_assert(sizeof(kHandBones) / sizeof(kHandBones[0]) == kHandBoneCount);

Mat4 rigToMat(const float rig[7]) {
    const float q[4] = {rig[3], rig[4], rig[5], rig[6]};
    Mat4 m = quatToMat(q, false);
    m.m[12] = rig[0];
    m.m[13] = rig[1];
    m.m[14] = rig[2];
    return m;
}

void handJointWorld(const Mat4& head, const Mat4& rig,
                    const float cam[3], float out[3]) {
    // head * rig * p: column-vector convention, translation in m[12..14]
    const Mat4 t = multiply(head, rig);
    out[0] = t.m[0] * cam[0] + t.m[4] * cam[1] + t.m[8] * cam[2] + t.m[12];
    out[1] = t.m[1] * cam[0] + t.m[5] * cam[1] + t.m[9] * cam[2] + t.m[13];
    out[2] = t.m[2] * cam[0] + t.m[6] * cam[1] + t.m[10] * cam[2] + t.m[14];
}

float jointDist(const float a[3], const float b[3]) {
    const float dx = a[0] - b[0], dy = a[1] - b[1], dz = a[2] - b[2];
    return sqrtf(dx * dx + dy * dy + dz * dz);
}

// hysteresis band + edge debounce; both in meters/ms so tests can scale
constexpr float kPinchOn = 0.024f;
constexpr float kPinchOff = 0.034f;
constexpr long long kPinchDebounceMs = 60;

int pinchEdge(Pinch& p, float tipDistM, bool tracked, long long nowMs) {
    const bool want = tracked &&
                      (p.down ? tipDistM < kPinchOff : tipDistM < kPinchOn);
    if (want == p.down) return -1;
    if (nowMs - p.lastEdgeMs < kPinchDebounceMs) return -1;
    p.down = want;
    p.lastEdgeMs = nowMs;
    return want ? 1 : 0;
}

constexpr long long kHandLiveMs = 400;

void handFrameTick(const hand_snapshot& snap, const Mat4& head,
                   bool inputEnabled, long long nowMs, HandFrame* frame) {
    const bool live = snap.timestamp_ns > 0 &&
                      nowMs - snap.timestamp_ns / 1000000 < kHandLiveMs;
    const Mat4 pose = invertRigid(head);
    const Mat4 rig = snap.rig_ok ? rigToMat(snap.rig) : identity();

    for (int w = 0; w < HAND_COUNT; ++w) {
        const hand_state& h = snap.hands[w];
        const bool tracked =
            live && snap.rig_ok && (h.flags & HAND_FLAG_TRACKED) != 0;
        frame->tracked[w] = tracked;

        if (tracked) {
            for (int j = 0; j < HAND_JOINT_COUNT; ++j) {
                const float cam[3] = {h.joints[j].px, h.joints[j].py,
                                      h.joints[j].pz};
                handJointWorld(pose, rig, cam, frame->joints[w][j]);
            }
        }

        const float tips = tracked
            ? jointDist(frame->joints[w][kJThumbTip],
                        frame->joints[w][kJIndexTip])
            : 1.0f;
        frame->pinchEvent[w] = pinchEdge(frame->pinch[w], tips,
                                         tracked && inputEnabled, nowMs);
    }
}
