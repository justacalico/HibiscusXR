#pragma once

#include "../math/mat4.h"
#include "hand_state.h"

// Pure hand-tracking logic for the dash: joint indices, the camera->world
// transform and the pinch state machine. No android, no GL - host tests
// drive all of it. The wire decode stays in hand_state.c; this only sees
// decoded floats.

// wire order is the XR_HAND_JOINT_* order the runtime reports
enum HandJointId {
    kJPalm = 0,
    kJWrist = 1,
    kJThumbMetacarpal = 2,  kJThumbProximal = 3,  kJThumbDistal = 4,  kJThumbTip = 5,
    kJIndexMetacarpal = 6,  kJIndexProximal = 7,  kJIndexDistal = 8,  kJIndexTip = 10,
    kJMiddleMetacarpal = 11,                                     kJMiddleTip = 15,
    kJRingMetacarpal = 16,                                       kJRingTip = 20,
    kJLittleMetacarpal = 21,                                     kJLittleTip = 25,
};

// skeleton edges as joint index pairs, for rendering and reach checks
extern const int kHandBones[][2];
constexpr int kHandBoneCount = 25;

// rig = camera-rig pose in head space as {px py pz qx qy qz qw}
Mat4 rigToMat(const float rig[7]);

// one joint in camera space -> world: world = head * rig * cam
void handJointWorld(const Mat4& head, const Mat4& rig,
                    const float cam[3], float out[3]);

// pinch = thumb tip within a few cm of the index tip. Hysteresis keeps the
// edge stable at the threshold; the press only counts while the hand is
// tracked, and a tracking drop releases any held pinch so a stale press
// can't latch.
struct Pinch {
    bool down = false;
    long long lastEdgeMs = -1000000; // far past so the first press isn't debounced
};

// returns 1 on a new press, 0 on a release, -1 no edge
int pinchEdge(Pinch& p, float tipDistM, bool tracked, long long nowMs);

// tip distance for the state machine
float jointDist(const float a[3], const float b[3]);

struct HandFrame {
    bool tracked[HAND_COUNT] = {false, false};
    float joints[HAND_COUNT][HAND_JOINT_COUNT][3] = {{{0}}};
    Pinch pinch[HAND_COUNT];
    int pinchEvent[HAND_COUNT] = {-1, -1};
};

void handFrameTick(const hand_snapshot& snap, const Mat4& head,
                   bool inputEnabled, long long nowMs, HandFrame* frame);
