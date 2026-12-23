// Copyright 2025, Hibiscus
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Pico Neo 2 hand tracker device.
 *
 * pn2_handsvc owns the cameras and runs Mercury; this device only decodes
 * the HandShareMem channel through the shared hand_state.c - the same file
 * the dash compiles. Joints arrive in the left camera's space; the prober
 * attaches this device to the hmd via a tracking override, so downstream
 * consumers see joints in the head-locked frame for free.
 * @ingroup drv_pn2
 */

#include "pn2_hand.h"
#include "pn2_calib.h"

#include "hand_state.h"

#include "util/u_debug.h"
#include "util/u_device.h"
#include "util/u_logging.h"
#include "util/u_var.h"

#include "math/m_api.h"

#include "os/os_time.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>


DEBUG_GET_ONCE_LOG_OPTION(pn2_hand_log, "PN2_HAND_LOG", U_LOGGING_WARN)

// snapshots older than this are treated as a dead service
#define PN2_HAND_LIVE_NS 300000000ull

#define PN2_HAND_RETRY_NS 2000000000ull

#define PN2_CALIB_PATH "/persist/pvr/camera/device_calibration.xml"

/*!
 * @implements xrt_device
 */
struct pn2_hand
{
	struct xrt_device base;

	struct hand_share share;
	bool share_open;
	uint64_t share_retry_ns;

	struct hand_snapshot cur;
	enum u_logging_level log_level;
};

static inline struct pn2_hand *
pn2_hand(struct xrt_device *xdev)
{
	return (struct pn2_hand *)xdev;
}

#define PN2_HAND_INFO(d, ...) U_LOG_XDEV_IFL_I(&d->base, d->log_level, __VA_ARGS__)

static xrt_result_t
pn2_hand_update_inputs(struct xrt_device *xdev)
{
	struct pn2_hand *d = pn2_hand(xdev);
	uint64_t now = os_monotonic_get_ns();

	if (!d->share_open) {
		if (now < d->share_retry_ns) {
			return XRT_SUCCESS;
		}
		d->share_retry_ns = now + PN2_HAND_RETRY_NS;
		if (hand_share_open(&d->share, HAND_SHARE_PATH) != 0) {
			return XRT_SUCCESS;
		}
		d->share_open = true;
		PN2_HAND_INFO(d, "hand sharemem mapped");
	}

	if (hand_share_read(&d->share, &d->cur) != 0) {
		hand_share_close(&d->share);
		d->share_open = false;
	}
	return XRT_SUCCESS;
}

static xrt_result_t
pn2_hand_get_hand_tracking(struct xrt_device *xdev,
                           enum xrt_input_name name,
                           int64_t at_timestamp_ns,
                           struct xrt_hand_joint_set *out_value,
                           int64_t *out_timestamp_ns)
{
	struct pn2_hand *d = pn2_hand(xdev);
	memset(out_value, 0, sizeof(*out_value));
	*out_timestamp_ns = (int64_t)d->cur.timestamp_ns;

	int which;
	if (name == XRT_INPUT_HT_UNOBSTRUCTED_LEFT) {
		which = HAND_LEFT;
	} else if (name == XRT_INPUT_HT_UNOBSTRUCTED_RIGHT) {
		which = HAND_RIGHT;
	} else {
		U_LOG_XDEV_UNSUPPORTED_INPUT(&d->base, d->log_level, name);
		return XRT_ERROR_INPUT_UNSUPPORTED;
	}

	const struct hand_state *h = &d->cur.hands[which];
	bool live = (d->cur.timestamp_ns > 0) &&
	            (os_monotonic_get_ns() - (uint64_t)d->cur.timestamp_ns <
	             PN2_HAND_LIVE_NS);
	if (!(h->flags & HAND_FLAG_TRACKED) || !live) {
		return XRT_SUCCESS; // is_active stays false
	}

	const enum xrt_space_relation_flags flags =
	    (enum xrt_space_relation_flags)(
	        XRT_SPACE_RELATION_ORIENTATION_VALID_BIT |
	        XRT_SPACE_RELATION_ORIENTATION_TRACKED_BIT |
	        XRT_SPACE_RELATION_POSITION_VALID_BIT |
	        XRT_SPACE_RELATION_POSITION_TRACKED_BIT);

	out_value->is_active = true;
	out_value->hand_pose.pose.position.x = h->palm[0];
	out_value->hand_pose.pose.position.y = h->palm[1];
	out_value->hand_pose.pose.position.z = h->palm[2];
	out_value->hand_pose.pose.orientation.x = h->palm[3];
	out_value->hand_pose.pose.orientation.y = h->palm[4];
	out_value->hand_pose.pose.orientation.z = h->palm[5];
	out_value->hand_pose.pose.orientation.w = h->palm[6];
	out_value->hand_pose.relation_flags = flags;

	for (int j = 0; j < XRT_HAND_JOINT_COUNT; j++) {
		struct xrt_hand_joint_value *v =
		    &out_value->values.hand_joint_set_default[j];
		v->relation.pose.position.x = h->joints[j].px;
		v->relation.pose.position.y = h->joints[j].py;
		v->relation.pose.position.z = h->joints[j].pz;
		v->relation.pose.orientation.x = h->joints[j].qx;
		v->relation.pose.orientation.y = h->joints[j].qy;
		v->relation.pose.orientation.z = h->joints[j].qz;
		v->relation.pose.orientation.w = h->joints[j].qw;
		v->relation.relation_flags = flags;
		v->radius = h->joints[j].radius;
	}
	return XRT_SUCCESS;
}

static void
pn2_hand_destroy(struct xrt_device *xdev)
{
	struct pn2_hand *d = pn2_hand(xdev);
	if (d->share_open) {
		hand_share_close(&d->share);
	}
	u_var_remove_root(d);
	free(d);
}

int
pn2_hand_cam_in_imu(struct xrt_pose *out)
{
	struct pn2_rig rig;
	if (pn2_calib_load(&rig, PN2_CALIB_PATH) != 0) {
		return -1;
	}
	// ombc is the axis-angle of the cam-in-IMU rotation
	struct xrt_vec3 rotvec = {(float)rig.cam_in_imu_rotvec[0],
	                          (float)rig.cam_in_imu_rotvec[1],
	                          (float)rig.cam_in_imu_rotvec[2]};
	struct xrt_pose cam_in_imu;
	cam_in_imu.position.x = (float)rig.cam_in_imu_pos[0];
	cam_in_imu.position.y = (float)rig.cam_in_imu_pos[1];
	cam_in_imu.position.z = (float)rig.cam_in_imu_pos[2];
	math_quat_exp(&rotvec, &cam_in_imu.orientation);
	// the override wants the head expressed in camera space
	math_pose_invert(&cam_in_imu, out);
	return 0;
}

struct xrt_device *
pn2_hand_create(void)
{
	struct pn2_hand *d = U_DEVICE_ALLOCATE(
	    struct pn2_hand, U_DEVICE_ALLOC_TRACKING_NONE, 2, 0);
	if (d == NULL) {
		return NULL;
	}

	d->base.tracking_origin->type = XRT_TRACKING_TYPE_RGB;
	d->base.update_inputs = pn2_hand_update_inputs;
	d->base.get_hand_tracking = pn2_hand_get_hand_tracking;
	d->base.destroy = pn2_hand_destroy;

	d->base.name = XRT_DEVICE_HAND_TRACKER;
	d->base.device_type = XRT_DEVICE_TYPE_HAND_TRACKER;
	d->base.supported.orientation_tracking = true;
	d->base.supported.position_tracking = true;
	d->base.supported.hand_tracking = true;

	d->base.inputs[0].name = XRT_INPUT_HT_UNOBSTRUCTED_LEFT;
	d->base.inputs[1].name = XRT_INPUT_HT_UNOBSTRUCTED_RIGHT;

	snprintf(d->base.str, XRT_DEVICE_NAME_LEN, "Pico Neo 2 Hand Tracker");
	snprintf(d->base.serial, XRT_DEVICE_NAME_LEN, "PN2HT");

	d->log_level = debug_get_log_option_pn2_hand_log();

	u_var_add_root(d, d->base.str, true);
	u_var_add_log_level(d, &d->log_level, "log_level");

	return &d->base;
}
