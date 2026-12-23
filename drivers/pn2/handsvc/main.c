// pn2_handsvc: the only process that owns the tracking cameras for hand
// tracking. Streams fused 1280x400 OV9282 frames, splits the two views, runs
// the pretrained Mercury pipeline and publishes both hands to
// /sdcard/HandShareMem. The monado driver and the vrhome dash are pure
// readers, so they never contend for the camera or duplicate the inference.
//
// Models are the stock pretrained ONNX files; set PN2_HT_MODELS to override
// the default /system/share/monado/hand-tracking-models directory.
// pn2_calib.h and hand_state.h are copied into the pn2 driver dir by
// build.sh, which puts that dir on this target's include path
#include "pn2_cam.h"
#include "pn2_calib.h"
#include "hand_state.h"

#include "tracking/t_tracking.h"
#include "tracking/t_hand_tracking.h"
#include "hg_interface.h"
#include "xrt/xrt_frame.h"

#include <math.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#define CALIB_PATH "/persist/pvr/camera/device_calibration.xml"
#define MODELS_DEFAULT "/system/share/monado/hand-tracking-models"

// a killed client leaves qvrd waiting on unreleased ring buffers, so exit
// cleanly through the flag and let the loop drop the camera properly
static volatile sig_atomic_t g_stop = 0;
static void
on_sig(int sig)
{
	(void)sig;
	g_stop = 1;
}

static int64_t
now_mono(void)
{
	struct timespec ts;
	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000000000ll + ts.tv_nsec;
}

static void
fill_calib(const struct pn2_rig *rig, struct t_stereo_camera_calibration *c)
{
	for (int i = 0; i < 2; i++) {
		c->view[i].image_size_pixels.w = rig->cam[i].width;
		c->view[i].image_size_pixels.h = rig->cam[i].height;
		memset(c->view[i].intrinsics, 0, sizeof(c->view[i].intrinsics));
		c->view[i].intrinsics[0][0] = rig->cam[i].fx;
		c->view[i].intrinsics[1][1] = rig->cam[i].fy;
		c->view[i].intrinsics[0][2] = rig->cam[i].cx;
		c->view[i].intrinsics[1][2] = rig->cam[i].cy;
		c->view[i].intrinsics[2][2] = 1.0;
		c->view[i].distortion_model = T_DISTORTION_FISHEYE_KB4;
		c->view[i].kb4.k1 = rig->cam[i].k[0];
		c->view[i].kb4.k2 = rig->cam[i].k[1];
		c->view[i].kb4.k3 = rig->cam[i].k[2];
		c->view[i].kb4.k4 = rig->cam[i].k[3];
	}
	// the xml stores the right camera's pose in the left camera's frame,
	// but mercury wants opencv stereoCalibrate output: P_right = R*p + T,
	// i.e. the left camera's pose in the right camera's frame - invert it
	for (int r = 0; r < 3; r++) {
		for (int col = 0; col < 3; col++) {
			c->camera_rotation[r][col] = rig->rotation[col][r];
		}
	}
	for (int r = 0; r < 3; r++) {
		double t = 0;
		for (int col = 0; col < 3; col++) {
			t += c->camera_rotation[r][col] * rig->translation[col];
		}
		c->camera_translation[r] = -t;
	}
	// fisheye rigs skip essential/fundamental upstream; mercury ignores them
}

static void
joints_to_wire(const struct xrt_hand_joint_set *set, struct hand_state *out)
{
	memset(out, 0, sizeof(*out));
	if (set == NULL || !set->is_active) {
		return;
	}
	out->flags = HAND_FLAG_TRACKED;
	out->palm[0] = set->hand_pose.pose.position.x;
	out->palm[1] = set->hand_pose.pose.position.y;
	out->palm[2] = set->hand_pose.pose.position.z;
	out->palm[3] = set->hand_pose.pose.orientation.x;
	out->palm[4] = set->hand_pose.pose.orientation.y;
	out->palm[5] = set->hand_pose.pose.orientation.z;
	out->palm[6] = set->hand_pose.pose.orientation.w;
	for (int j = 0; j < HAND_JOINT_COUNT && j < XRT_HAND_JOINT_COUNT; j++) {
		const struct xrt_hand_joint_value *v =
		    &set->values.hand_joint_set_default[j];
		out->joints[j].px = v->relation.pose.position.x;
		out->joints[j].py = v->relation.pose.position.y;
		out->joints[j].pz = v->relation.pose.position.z;
		out->joints[j].qx = v->relation.pose.orientation.x;
		out->joints[j].qy = v->relation.pose.orientation.y;
		out->joints[j].qz = v->relation.pose.orientation.z;
		out->joints[j].qw = v->relation.pose.orientation.w;
		out->joints[j].radius = v->radius;
	}
}

int
main(void)
{
	signal(SIGTERM, on_sig);
	signal(SIGINT, on_sig);

	struct pn2_rig rig;
	if (pn2_calib_load(&rig, CALIB_PATH) != 0) {
		fprintf(stderr, "handsvc: no calibration at %s\n", CALIB_PATH);
		return 1;
	}

	// /sdcard mounts late on boot; retry instead of letting init's restart
	// backoff decide when we get another shot
	struct hand_share share;
	while (hand_share_create(&share, HAND_SHARE_PATH) != 0) {
		if (g_stop) {
			return 1;
		}
		fprintf(stderr, "handsvc: cannot create %s, retrying\n",
		        HAND_SHARE_PATH);
		sleep(2);
	}

	// consumers need the camera rig's pose in IMU space; ombc is axis-angle
	{
		float rv[3] = {(float)rig.cam_in_imu_rotvec[0],
		               (float)rig.cam_in_imu_rotvec[1],
		               (float)rig.cam_in_imu_rotvec[2]};
		float ang = sqrtf(rv[0] * rv[0] + rv[1] * rv[1] + rv[2] * rv[2]);
		float pose[7] = {(float)rig.cam_in_imu_pos[0],
		                 (float)rig.cam_in_imu_pos[1],
		                 (float)rig.cam_in_imu_pos[2],
		                 0, 0, 0, 1};
		if (ang > 1e-6f) {
			float s = sinf(ang * 0.5f) / ang;
			pose[3] = rv[0] * s;
			pose[4] = rv[1] * s;
			pose[5] = rv[2] * s;
			pose[6] = cosf(ang * 0.5f);
		}
		hand_share_set_rig(&share, pose);
	}

	// qvrd takes a moment to open the camera ring buffer at boot - keep
	// retrying instead of dying and relying on init's restart backoff
	struct pn2_cam *cam = NULL;
	while (!g_stop) {
		cam = pn2_cam_open();
		if (cam != NULL && pn2_cam_start(cam) == 0) {
			break;
		}
		if (cam != NULL) {
			pn2_cam_close(cam);
			cam = NULL;
		}
		fprintf(stderr, "handsvc: camera not ready, retrying\n");
		sleep(2);
	}
	if (cam == NULL) {
		return 1;
	}

	struct t_stereo_camera_calibration *calib = NULL;
	t_stereo_camera_calibration_alloc(&calib, T_DISTORTION_FISHEYE_KB4);
	fill_calib(&rig, calib);

	struct t_hand_tracking_create_info info = {0};
	for (int i = 0; i < 2; i++) {
		info.cams_info.views[i].boundary_type = HT_IMAGE_BOUNDARY_CIRCLE;
		info.cams_info.views[i].boundary.circle.normalized_center.x = 0.5f;
		info.cams_info.views[i].boundary.circle.normalized_center.y = 0.5f;
		const char *b = getenv("PN2_BOUNDARY");
		info.cams_info.views[i].boundary.circle.normalized_radius =
		    b != NULL ? (float)atof(b) : 0.72f;
		info.cams_info.views[i].camera_orientation = CAMERA_ORIENTATION_0;
	}

	const char *models = getenv("PN2_HT_MODELS");
	if (models == NULL) {
		models = MODELS_DEFAULT;
	}
	struct t_hand_tracking_sync *sync =
	    t_hand_tracking_sync_mercury_create(calib, info, models);
	if (sync == NULL) {
		fprintf(stderr, "handsvc: mercury init failed (models at %s?)\n",
		        models);
		return 1;
	}

	// camera timestamps are device-clock ns well ahead of CLOCK_MONOTONIC;
	// anchor the first frame and keep the delta so consumers see monotonic
	int64_t ts_off = 0;
	int swap_views = getenv("PN2_CAM_SWAP") != NULL;
	const char *dump_env = getenv("PN2_DUMP_EVERY");
	int dump_every = dump_env != NULL ? atoi(dump_env) : 0;
	struct xrt_hand_joint_set lset = {0}, rset = {0};

	for (; !g_stop;) {
		struct pn2_cam_frame f;
		if (pn2_cam_get_frame(cam, &f) != 0) {
			usleep(2000);
			continue;
		}
		int64_t mono = now_mono();
		if (ts_off == 0) {
			ts_off = (int64_t)f.timestamp - mono;
		}
		int64_t ts = (int64_t)f.timestamp - ts_off;

		uint32_t hw = f.width / 2;
		struct xrt_frame views[2] = {0};
		for (int i = 0; i < 2; i++) {
			int src = swap_views ? 1 - i : i;
			views[i].width = hw;
			views[i].height = f.height;
			views[i].stride = f.width;
			views[i].size = (size_t)f.width * f.height;
			views[i].data = (uint8_t *)(uintptr_t)f.data + src * hw;
			views[i].format = XRT_FORMAT_R8;
			views[i].timestamp = ts;
			views[i].source_timestamp = ts;
		}

		int64_t out_ts = 0;
		t_ht_sync_process(sync, &views[0], &views[1], &lset, &rset, &out_ts);

		struct hand_state hands[HAND_COUNT];
		joints_to_wire(&lset, &hands[HAND_LEFT]);
		joints_to_wire(&rset, &hands[HAND_RIGHT]);
		hand_share_write(&share, ts, hands);

		static int diag = 0;
		if (dump_every > 0 && diag % dump_every == dump_every - 1) {
			char path[64];
			snprintf(path, sizeof(path),
			         "/data/local/tmp/hs_frame_%d.raw", diag);
			FILE *fp = fopen(path, "wb");
			if (fp != NULL) {
				fwrite(f.data, 1, (size_t)f.width * f.height,
				       fp);
				fclose(fp);
			}
		}
		pn2_cam_release(cam, f.id);

		if (++diag % 90 == 0) {
			uint64_t sum = 0;
			for (int i = 0; i < 640 * 400; i += 64) {
				sum += f.data[i];
			}
			fprintf(stderr,
			        "handsvc: frame mean=%llu L=%d R=%d "
			        "palm=(%.3f %.3f %.3f)\n",
			        (unsigned long long)(sum / 6250),
			        lset.is_active, rset.is_active,
			        lset.hand_pose.pose.position.x,
			        lset.hand_pose.pose.position.y,
			        lset.hand_pose.pose.position.z);
		}
	}
	pn2_cam_close(cam);
	return 0;
}
