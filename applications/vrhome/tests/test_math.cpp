#include "test.h"

#include "math/mat4.h"
#include "math/head.h"
#include "common/config.h"

#include <cstring>

static void checkIdentity(const Mat4& m) {
    for (int i = 0; i < 16; ++i)
        CHECK_F(m.m[i], (i % 5 == 0) ? 1.0f : 0.0f, 1e-5f);
}

static void checkEqual(const Mat4& a, const Mat4& b, float eps = 1e-5f) {
    for (int i = 0; i < 16; ++i) CHECK_F(a.m[i], b.m[i], eps);
}

// quaternion for a given 3x3 rotation, row-major r[9]
static void matToQuat(const float* r, float q[4]) {
    const float tr = r[0] + r[4] + r[8];
    q[3] = sqrtf(1.0f + tr) / 2.0f;
    q[0] = (r[7] - r[5]) / (4.0f * q[3]);
    q[1] = (r[2] - r[6]) / (4.0f * q[3]);
    q[2] = (r[3] - r[1]) / (4.0f * q[3]);
}

void testMat4() {
    Mat4 I = identity();
    checkIdentity(I);

    // multiply by identity is a no-op, both sides
    Mat4 rz = rotZ(37.0f);
    checkEqual(multiply(I, rz), rz);
    checkEqual(multiply(rz, I), rz);

    // inverse rotations cancel
    checkEqual(multiply(rotZ(30.0f), rotZ(-30.0f)), I);
    checkEqual(multiply(rotX(25.0f), rotX(-25.0f)), I);

    {
        Mat4 pose = multiply(rotY(37.0f), rotX(-18.0f));
        pose.m[12] = 0.4f; pose.m[13] = -0.2f; pose.m[14] = 1.7f;
        Mat4 inv = invertRigid(pose);
        checkEqual(multiply(inv, pose), I, 1e-4f);
        checkEqual(multiply(pose, inv), I, 1e-4f);
    }

    // rotZ 90: +x -> +y (column 0 holds the transformed basis vector)
    Mat4 z90 = rotZ(90.0f);
    CHECK_F(z90.m[0], 0.0f, 1e-5f);
    CHECK_F(z90.m[1], 1.0f, 1e-5f);
    // rotX 90: +y -> +z (column 1)
    Mat4 x90 = rotX(90.0f);
    CHECK_F(x90.m[5], 0.0f, 1e-5f);
    CHECK_F(x90.m[6], 1.0f, 1e-5f);

    // perspective: straight ahead maps to clip origin, top of fov to y=w
    Mat4 p = perspective(90.0f, 1.0f, 0.1f, 100.0f);
    CHECK_F(p.m[5], 1.0f, 1e-4f);   // f = 1/tan(45)
    CHECK_F(p.m[11], -1.0f, 1e-6f);

    // quatToMat: identity quat -> identity
    const float qi[4] = {0, 0, 0, 1};
    checkIdentity(quatToMat(qi, false));
    checkIdentity(quatToMat(qi, true));

    // +90 deg about Y maps +x -> -z
    const float s = 0.70710678f;
    const float qy[4] = {0, s, 0, s};
    Mat4 r = quatToMat(qy, false);
    CHECK_F(r.m[0], 0.0f, 1e-5f);
    CHECK_F(r.m[2], -1.0f, 1e-5f);

    // inv=true is the transpose (the head-tracking bug lived here)
    Mat4 rt = quatToMat(qy, true);
    for (int c = 0; c < 4; ++c)
        for (int i = 0; i < 4; ++i)
            CHECK_F(rt.m[c*4+i], r.m[i*4+c], 1e-6f);

    // non-identity axis: transpose still holds, matrix stays orthonormal
    float qn[4] = {0.2f, -0.4f, 0.6f, 0.7f};
    const float ql = sqrtf(qn[0]*qn[0] + qn[1]*qn[1] + qn[2]*qn[2] +
                           qn[3]*qn[3]);
    for (int i = 0; i < 4; ++i) qn[i] /= ql;
    Mat4 rn = quatToMat(qn, false), rnt = quatToMat(qn, true);
    checkEqual(multiply(rn, rnt), I, 1e-4f);

    // viewDirToWorld on a view matrix V returns V^T * in (rotation only)
    float out[3];
    viewDirToWorld(rt, (const float[]){1, 0, 0}, out);
    CHECK_F(out[0], rt.m[0], 1e-6f);
    CHECK_F(out[1], rt.m[4], 1e-6f);
    CHECK_F(out[2], rt.m[8], 1e-6f);

    CHECK_F(wrapPi(3.5f), 3.5f - 2.0f * (float)M_PI, 1e-5f);
    CHECK_F(wrapPi(-3.5f), -3.5f + 2.0f * (float)M_PI, 1e-5f);
    CHECK_F(wrapPi(1.0f), 1.0f, 1e-6f);
}

void testHead() {
    // w reconstruction: present, omitted but recoverable, degenerate
    CHECK_F(quatW((const float[]){0.1f, 0.2f, 0.3f, 0.9f}), 0.9f, 1e-6f);
    CHECK_F(quatW((const float[]){0.5f, 0.0f, 0.0f, 0.0f}),
            sqrtf(0.75f), 1e-6f);
    CHECK_F(quatW((const float[]){0.9f, 0.9f, 0.0f, 0.0f}), 0.0f, 1e-6f);

    // sensor off -> static roll only
    const float qi[4] = {0, 0, 0, 1};
    checkEqual(headMatrix(qi, true, 0, kWorldX, 33.0f, false, nullptr),
               rotZ(33.0f));

    // chain order: roll * quatMat * sensRoll * worldX
    const float q[4] = {0.1f, -0.3f, 0.2f, 0.9f};
    Mat4 expect = multiply(rotZ(90.0f),
                  multiply(quatToMat(q, true),
                  multiply(rotZ(5.0f), rotX(90.0f))));
    checkEqual(headMatrix(q, true, 5.0f, 90.0f, 90.0f, true, nullptr), expect, 1e-4f);

    // REGRESSION for the yaw-into-roll bug. Physical mount pose is
    // Rmount = X90 * Z90; with the transpose path the corrected chain
    // (Z90 * R^T * X90) must collapse to identity at neutral.
    const float rm[9] = {0,-1,0,  0,0,-1,  1,0,0};
    float qMount[4];
    matToQuat(rm, qMount);
    Mat4 neutral = headMatrix(qMount, true, 0.0f, 90.0f, 90.0f, true, nullptr);
    checkIdentity(neutral);

    // same pose through the old broken path must NOT be identity
    Mat4 broken = headMatrix(qMount, false, 0.0f, 90.0f, 90.0f, true, nullptr);
    bool isIdent = true;
    for (int i = 0; i < 16; ++i)
        if (fabsf(broken.m[i] - ((i % 5 == 0) ? 1.0f : 0.0f)) > 1e-4f)
            isIdent = false;
    CHECK(!isIdent);

    // head yaw is a rotation about the sensor world's Z (up) axis.
    // Through the fixed chain it must come out as a view-space yaw:
    // V' = Ryaw(-d) exactly.
    const float d = 0.3f;
    const float qz[4] = {0, 0, sinf(d / 2), cosf(d / 2)};
    float qYawed[4];
    quatMul(qz, qMount, qYawed);
    Mat4 v = headMatrix(qYawed, true, 0.0f, 90.0f, 90.0f, true, nullptr);
    const float qry[] = {0, -sinf(d / 2), 0, cosf(d / 2)};
    Mat4 ry = quatToMat(qry, false);
    checkEqual(v, ry, 1e-4f);

    // eye shift: left eye at -ipd/2 on view x, right at +ipd/2
    Mat4 I = identity();
    Mat4 el = eyeMatrix(I, 0.064f, 0), er = eyeMatrix(I, 0.064f, 1);
    CHECK_F(el.m[12], -0.032f, 1e-6f);
    CHECK_F(er.m[12], 0.032f, 1e-6f);

    // quaternion helpers: 90 degrees about z maps +x onto +y
    const float qz90[4] = {0, 0, 0.7071f, 0.7071f};
    float vr[3];
    quatRotate(qz90, (const float[]){1, 0, 0}, vr);
    CHECK_F(vr[0], 0.0f, 1e-4f); CHECK_F(vr[1], 1.0f, 1e-4f);
    // conj inverts: q * conj(q) is identity
    float qc[4], qi2[4];
    quatConj(qz90, qc);
    quatMul(qz90, qc, qi2);
    CHECK_F(qi2[3], 1.0f, 1e-4f);
    CHECK_F(qi2[0], 0.0f, 1e-4f); CHECK_F(qi2[2], 0.0f, 1e-4f);
    // product order: mul(a,b) applies b first
    float rot[3];
    quatRotate(qz90, vr, rot); // +y under the same rotation -> -x
    CHECK_F(rot[0], -1.0f, 1e-4f); CHECK_F(rot[1], 0.0f, 1e-4f);

    // 6DoF: position translates the view by -R*pos
    const float pos[3] = {0.5f, -0.2f, 1.0f};
    Mat4 hp = headMatrix(qi, true, 0, 0, 0, true, pos);
    CHECK_F(hp.m[12], -0.5f, 1e-5f);
    CHECK_F(hp.m[13], 0.2f, 1e-5f);
    CHECK_F(hp.m[14], -1.0f, 1e-5f);
    // under a 90-degree yaw about +y the world x offset lands on view z
    const float qy90[4] = {0, 0.7071f, 0, 0.7071f};
    Mat4 hy = headMatrix(qy90, false, 0, 0, 0, true, pos);
    CHECK_F(hy.m[12], -1.0f, 1e-4f);  // R*(0.5,-0.2,1.0) = (1.0,-0.2,-0.5)
    CHECK_F(hy.m[13], 0.2f, 1e-4f);
    CHECK_F(hy.m[14], 0.5f, 1e-4f);

    // eye offset stays in view space under rotation: translation column is
    // the head translation plus the flat +-ipd/2 on x
    Mat4 elr = eyeMatrix(hy, 0.064f, 0);
    CHECK_F(elr.m[12], -1.0f - 0.032f, 1e-4f);
    CHECK_F(elr.m[13], 0.2f, 1e-4f);
    CHECK_F(elr.m[14], 0.5f, 1e-4f);

    // a valid QVR pose always wins outright: quat and pos copy raw since
    // they share one tracking frame, rot-vec is fallback only
    {
        float fq[4] = {0, 0, 0, 1}, fp[3] = {9, 9, 9};
        bool fqvr = false;
        float fa[3] = {0, 0, 0};
        qvrFoldPose(fq, fp, fa, &fqvr,
                    (const float[]){0.1f, 0.2f, 0.3f, 0.9f},
                    (const float[]){0.4f, 0.5f, 0.6f},
                    (const float[]){0.7f, 0.8f, 0.9f});
        CHECK(fqvr);
        CHECK_F(fq[0], 0.1f, 1e-5f); CHECK_F(fq[1], 0.2f, 1e-5f);
        CHECK_F(fq[3], 0.9f, 1e-5f);
        CHECK_F(fp[0], 0.4f, 1e-5f); CHECK_F(fp[1], 0.5f, 1e-5f);
        CHECK_F(fp[2], 0.6f, 1e-5f);
        CHECK_F(fa[0], 0.7f, 1e-5f); CHECK_F(fa[2], 0.9f, 1e-5f);
        // every later frame keeps refreshing, never latches
        qvrFoldPose(fq, fp, fa, &fqvr,
                    (const float[]){0.0f, 0.0f, 0.0f, 1.0f},
                    (const float[]){0.0f, 0.0f, 0.0f},
                    (const float[]){0.0f, 0.0f, 0.0f});
        CHECK(fqvr); CHECK_F(fq[0], 0.0f, 1e-5f); CHECK_F(fq[3], 1.0f, 1e-5f);
    }

    // sensor-world position returns to GL through the inverse mount
    // correction: zero corrections pass it through, 90s swap axes
    {
        float pw[3];
        sensorPosToWorld((const float[]){1, 2, 3}, 0, 0, pw);
        CHECK_F(pw[0], 1.0f, 1e-5f); CHECK_F(pw[1], 2.0f, 1e-5f);
        CHECK_F(pw[2], 3.0f, 1e-5f);
        sensorPosToWorld((const float[]){1, 0, 0}, 90, 0, pw);
        CHECK_F(pw[0], 0.0f, 1e-4f); CHECK_F(pw[1], -1.0f, 1e-4f);
        sensorPosToWorld((const float[]){0, 1, 0}, 0, 90, pw);
        CHECK_F(pw[1], 0.0f, 1e-4f); CHECK_F(pw[2], -1.0f, 1e-4f);
        sensorPosToWorld((const float[]){1, 2, 3}, 90, 90, pw);
        CHECK_F(pw[0], 2.0f, 1e-4f); CHECK_F(pw[1], 3.0f, 1e-4f);
        CHECK_F(pw[2], 1.0f, 1e-4f);
    }

    // state classify: only 3 is real tracking; 1/65537 are degraded,
    // 0 is dead
    CHECK(qvrClassify(3) == QVR_TRACKED);
    CHECK(qvrClassify(0) == QVR_DEAD);
    CHECK(qvrClassify(1) == QVR_DEGRADED);
    CHECK(qvrClassify(2) == QVR_DEGRADED);
    CHECK(qvrClassify(65537) == QVR_DEGRADED);

    // device-mode gate: only an explicit "6dof" opens the client; "3dof"
    // and junk are closed, unset stays permissive for ports with no bridge
    CHECK(qvrDofAllowed("6dof"));
    CHECK(!qvrDofAllowed("3dof"));
    CHECK(!qvrDofAllowed("banana"));
    CHECK(qvrDofAllowed(""));

    // stall tick: identical nonzero timestamps count up, fresh or zero
    // warm-up samples reset
    int st = 0;
    st = qvrStallTick(st, 100, 100); CHECK(st == 1);
    st = qvrStallTick(st, 100, 100); CHECK(st == 2);
    st = qvrStallTick(st, 100, 103); CHECK(st == 0);
    st = qvrStallTick(st, 103, 103); CHECK(st == 1);
    st = qvrStallTick(st, 0, 0); CHECK(st == 0);

    // track-state text: raw state for the HUD, "-" when the client is gone
    char trk[16];
    fmtTrackState(3, trk, sizeof(trk)); CHECK(strcmp(trk, "3") == 0);
    fmtTrackState(1, trk, sizeof(trk)); CHECK(strcmp(trk, "1") == 0);
    fmtTrackState(0, trk, sizeof(trk)); CHECK(strcmp(trk, "0") == 0);
    fmtTrackState(65537, trk, sizeof(trk)); CHECK(strcmp(trk, "65537") == 0);
    fmtTrackState(-1, trk, sizeof(trk)); CHECK(strcmp(trk, "-") == 0);

    // position arrows: right/up/forward get the positive-direction glyphs,
    // a small deadband keeps them steady at rest
    char arr[32];
    fmtPosArrows((const float[]){0.42f, -0.10f, -0.05f}, arr, sizeof(arr));
    CHECK(strcmp(arr, " \xE2\x86\x92" "0.42 \xE2\x86\x93" "0.10 \xE2\x86\x97" "0.05") == 0);
    fmtPosArrows((const float[]){0.0f, 0.0f, 0.0f}, arr, sizeof(arr));
    CHECK(strcmp(arr, " \xC2\xB7" "0.00 \xC2\xB7" "0.00 \xC2\xB7" "0.00") == 0);
    fmtPosArrows((const float[]){-1.0f, 0.5f, 0.25f}, arr, sizeof(arr));
    CHECK(strcmp(arr, " \xE2\x86\x90" "1.00 \xE2\x86\x91" "0.50 \xE2\x86\x99" "0.25") == 0);

    // gaze dir of identity head is -z, yaw 0
    float g[3];
    gazeDir(I, g);
    CHECK_F(g[0], 0.0f, 1e-6f);
    CHECK_F(g[1], 0.0f, 1e-6f);
    CHECK_F(g[2], -1.0f, 1e-6f);
    float gy = 99.0f;
    CHECK(gazeYaw(I, &gy));
    CHECK_F(gy, 0.0f, 1e-6f);

    // head pitched fully over: no horizontal yaw to report, pitch maxes out
    Mat4 up = quatToMat((const float[]){0.7071f, 0, 0, 0.7071f}, false);
    CHECK(!gazeYaw(up, &gy));
    CHECK_F(gazePitch(I), 0.0f, 1e-6f);
    // the fixture quat isn't exactly normalized, so allow slack
    CHECK_F(fabsf(gazePitch(up)), (float)M_PI / 2, 0.01f);

    // recenterAngles: level gaze reports its yaw/pitch; a head pitched
    // near-vertical - headset flat on a desk - recovers the heading from
    // the head's right axis and resets the pitch level
    {
        float y = 9.0f, p = 9.0f;
        CHECK(recenterAngles(I, &y, &p));
        CHECK_F(y, 0.0f, 1e-6f);
        CHECK_F(p, 0.0f, 1e-6f);

        // face-down on the desk: gaze vertical, right axis still points
        // the way the head was facing when it was laid down, and the pitch
        // resets level so the ring sits on the horizon for pickup
        y = 9.0f; p = 9.0f;
        CHECK(!recenterAngles(up, &y, &p));
        CHECK_F(y, 0.0f, 0.01f);     // heading recovered, not noise
        CHECK_F(p, 0.0f, 1e-6f);     // pitch resets level

        // face-up on the desk recovers the same heading
        const Mat4 down = quatToMat((const float[]){-0.7071f, 0, 0, 0.7071f},
                                    false);
        CHECK(!recenterAngles(down, &y, &p));
        CHECK_F(y, 0.0f, 0.01f);
        CHECK_F(p, 0.0f, 1e-6f);

        // face-down after turning 90 deg east: the recovered heading turns
        // with it - flat on the desk does not lose the facing direction
        const Mat4 east = multiply(up,
            quatToMat((const float[]){0, 0.7071f, 0, 0.7071f}, false));
        CHECK(!recenterAngles(east, &y, &p));
        CHECK_F(y, (float)M_PI / 2, 0.02f);

        // yawed head reports its yaw
        const Mat4 yw = quatToMat((const float[]){0, 0.7071f, 0, 0.7071f},
                                  false);
        CHECK(recenterAngles(yw, &y, &p));
        CHECK_F(fabsf(y), (float)M_PI / 2, 0.01f);

        // 60 deg of pitch still has a usable horizontal projection;
        // ~80 deg takes the desk-flat path
        const Mat4 tilt = quatToMat((const float[]){0.5f, 0, 0, 0.86603f},
                                    false);
        CHECK(recenterAngles(tilt, &y, &p));
        CHECK_F(fabsf(p), (float)M_PI / 3, 0.02f);
        const Mat4 steep = quatToMat((const float[]){0.6428f, 0, 0, 0.7660f},
                                     false);
        CHECK(!recenterAngles(steep, &y, &p));
        CHECK_F(y, 0.0f, 0.01f);
        CHECK_F(p, 0.0f, 1e-6f);
    }

    // euler extraction: identity quat -> all zero
    float yaw, pitch, roll;
    quatToYpr(qi, &yaw, &pitch, &roll);
    CHECK_F(yaw, 0.0f, 1e-4f);
    CHECK_F(pitch, 0.0f, 1e-4f);
    CHECK_F(roll, 0.0f, 1e-4f);
}

void testPoseFilt() {
    const float qi[4] = {0, 0, 0, 1};
    const float dt = 1.0f / 72.0f;

    // quatAngle: identity vs a 90 deg yaw reads pi/2, and a quat against
    // its own negation is the same rotation so the angle is 0
    CHECK_F(quatAngle(qi, (const float[]){0, 0.7071f, 0, 0.7071f}),
            (float)M_PI / 2, 1e-4f);
    CHECK_F(quatAngle(qi, (const float[]){0, 0, 0, -1}), 0.0f, 1e-4f);

    // first tick snaps straight onto the sample - no ease-in from zero
    PoseFilt f;
    const float p0[3] = {0.1f, 1.6f, -0.2f};
    poseFiltTick(&f, qi, p0, dt);
    for (int i = 0; i < 4; ++i) CHECK_F(f.quat[i], qi[i], 1e-6f);
    for (int i = 0; i < 3; ++i) CHECK_F(f.pos[i], p0[i], 1e-6f);

    // the bug this fixes: a still head's raw samples jitter a fraction of
    // a degree either way per frame. Alternating +-0.3 deg yaws at frame
    // rate must converge near the mean and stay, not track the noise
    const float jit = 0.3f * (float)M_PI / 180.0f;
    for (int i = 0; i < 300; ++i) {
        const float a = (i & 1) ? jit : -jit;
        const float q[4] = {0, sinf(a * 0.5f), 0, cosf(a * 0.5f)};
        poseFiltTick(&f, q, p0, dt);
    }
    CHECK(quatAngle(f.quat, qi) < jit * 0.1f);

    // a real turn opens the gain: a 20 deg yaw step is tracked within a
    // few frames, not the seconds the still rate alone would need
    const float big = 20.0f * (float)M_PI / 180.0f;
    const float qb[4] = {0, sinf(big * 0.5f), 0, cosf(big * 0.5f)};
    for (int i = 0; i < 12; ++i) poseFiltTick(&f, qb, p0, dt);
    CHECK(quatAngle(f.quat, qb) < 0.05f);
    // and once it has arrived the world holds still again
    for (int i = 0; i < 72; ++i) poseFiltTick(&f, qb, p0, dt);
    CHECK(quatAngle(f.quat, qb) < 0.01f);

    // the filtered quat stays unit length through all that easing
    {
        float n = 0.0f;
        for (int i = 0; i < 4; ++i) n += f.quat[i] * f.quat[i];
        CHECK_F(sqrtf(n), 1.0f, 1e-5f);
    }

    // position gets the same treatment: mm-scale noise settles on the
    // mean, a 30 cm move tracks through instead of lagging behind
    poseFiltReset(&f);
    poseFiltTick(&f, qi, p0, dt);
    const float pn[3] = {p0[0] + 0.002f, p0[1], p0[2] - 0.002f};
    for (int i = 0; i < 300; ++i)
        poseFiltTick(&f, qi, (i & 1) ? pn : p0, dt);
    CHECK_F(f.pos[0], p0[0] + 0.001f, 0.0008f);
    const float moved[3] = {p0[0] + 0.3f, p0[1], p0[2]};
    for (int i = 0; i < 12; ++i) poseFiltTick(&f, qi, moved, dt);
    CHECK_F(f.pos[0], moved[0], 0.02f);

    // a stale stream snaps instead of easing in from the old pose: after
    // a 500 ms gap the new sample wins outright
    poseFiltReset(&f);
    poseFiltTick(&f, qi, p0, dt);
    poseFiltTick(&f, qb, p0, 0.5f);
    CHECK_F(quatAngle(f.quat, qb), 0.0f, 1e-3f);

    // dt<=0 snaps the same way
    poseFiltTick(&f, qi, p0, 0.0f);
    CHECK_F(quatAngle(f.quat, qi), 0.0f, 1e-4f);

    // pos==NULL is 3DoF: the stored position is left alone
    poseFiltReset(&f);
    poseFiltTick(&f, qi, p0, dt);
    poseFiltTick(&f, qi, nullptr, dt);
    CHECK_F(f.pos[0], p0[0], 1e-6f);
}

void testPredict() {
    const float qi[4] = {0, 0, 0, 1};
    const float zero[3] = {0, 0, 0};
    float out[4];

    // zero velocity leaves the pose alone
    predictQuat(qi, zero, 0.021f, out);
    CHECK_F(out[3], 1.0f, 1e-6f);

    // a yaw-rate of 1 rad/s for 21 ms turns by ~0.021 rad about y:
    // quat y = sin(a/2) = ~0.0105
    const float yaw1[3] = {0, 1.0f, 0};
    predictQuat(qi, yaw1, 0.021f, out);
    CHECK_F(out[1], 0.0105f, 1e-4f);
    CHECK_F(out[3], 0.9999f, 1e-3f);

    // result stays unit length under large velocity
    const float fast[3] = {3.0f, -4.0f, 12.0f};
    predictQuat(qi, fast, 0.021f, out);
    float n = 0.0f;
    for (int i = 0; i < 4; ++i) n += out[i] * out[i];
    CHECK_F(sqrtf(n), 1.0f, 1e-5f);

    // predicting a rotated pose composes on top of it
    float q90[4] = {0, (float)(0.7071068f), 0, (float)(0.7071068f)};
    predictQuat(q90, yaw1, 0.021f, out);
    // ~90 deg + ~1.2 deg yaw -> angle vs q90 is ~0.021 rad
    CHECK_F(quatAngle(out, q90), 0.021f, 2e-3f);
}
