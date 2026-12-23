#ifndef HAND_STATE_H
#define HAND_STATE_H

// Shared reader/writer for the hand tracking channel at /sdcard/HandShareMem.
// the hand tracking service owns the tracking cameras, runs the joint
// estimator and rewrites this file per camera frame; the monado driver and
// the vrhome dash both
// compile this file and read the same layout - one definition, no duplicated
// wire formats. Same model as ctrl_state.c.
//
// Joints are reported in the left camera's rig space (x right, y down, z into
// the scene). The header carries the camera-rig-in-IMU pose the service
// parsed out of the factory calibration, so consumers apply camera->head and
// the current head pose themselves without re-parsing any XML; the service
// stays head-pose-free on purpose.
//
// Locking is a seqlock on the whole file: the writer bumps the sequence to an
// odd value, copies, bumps again to even. A reader retries while the sequence
// is odd or changed across its copy.
//
// Kept C99 so the driver, the service and the host tests all compile it.

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HAND_LEFT 0
#define HAND_RIGHT 1
#define HAND_COUNT 2

#define HAND_JOINT_COUNT 26

#define HAND_SHARE_PATH "/sdcard/HandShareMem"
#define HAND_SHARE_VERSION 2
#define HAND_SHARE_SIZE 4096

// hand flag bits
#define HAND_FLAG_TRACKED 1

// per-joint wire record, little-endian
struct hand_joint_wire {
	float px, py, pz;
	float qx, qy, qz, qw;
	float radius;
};

// decoded state of one hand
struct hand_state {
	uint32_t flags;
	float palm[7];                        // px py pz qx qy qz qw
	struct hand_joint_wire joints[HAND_JOINT_COUNT];
};

// file layout: 64-byte header then one block per hand
#define HAND_HDR_SEQ 0
#define HAND_HDR_VERSION 4
#define HAND_HDR_TS 8
#define HAND_HDR_RIG 16   // camera rig in IMU space: px py pz qx qy qz qw
#define HAND_HDR_SIZE 64
#define HAND_BLOCK_SIZE 1024
#define HAND_BLOCK(which) (HAND_HDR_SIZE + (which) * HAND_BLOCK_SIZE)

// block offsets
#define HAND_BLK_FLAGS 0
#define HAND_BLK_PALM 8
#define HAND_BLK_JOINTS 40

// decoded snapshot of both hands
struct hand_snapshot {
	int64_t timestamp_ns;
	float rig[7];          // cam rig pose in IMU space, 0 if never set
	int rig_ok;
	struct hand_state hands[HAND_COUNT];
};

// ---- reader side ----

struct hand_share {
	int fd;
	volatile uint8_t *map;
	size_t size;
};

int hand_share_open(struct hand_share *s, const char *path);
void hand_share_close(struct hand_share *s);
int hand_share_read(struct hand_share *s, struct hand_snapshot *out);

// ---- writer side ----

int hand_share_create(struct hand_share *s, const char *path);
int hand_share_write(struct hand_share *s, int64_t timestamp_ns,
                     const struct hand_state hands[HAND_COUNT]);
// writer fills the rig pose once, before the first frame write
void hand_share_set_rig(struct hand_share *s, const float pose[7]);

#ifdef __cplusplus
}
#endif

#endif
