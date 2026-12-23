// pn2_calib: parse the factory stereo calibration at
// /persist/pvr/camera/device_calibration.xml into the pieces hand tracking
// needs: per-camera fisheye intrinsics, the cam1-in-cam0 rig transform, and
// the camera-from-IMU pose (SFConfig ombc/tbc) used to attach the hand
// tracking space to the head.
#ifndef PN2_CALIB_H
#define PN2_CALIB_H

#ifdef __cplusplus
extern "C" {
#endif

struct pn2_cam_calib {
	int width, height;
	double fx, fy, cx, cy;
	double k[4]; // FISHEYE_4_PARAMETERS
};

struct pn2_rig {
	struct pn2_cam_calib cam[2];
	// cam1's pose in cam0's frame (the "Rig" block of camera id 1)
	double translation[3];
	double rotation[3][3]; // row-major
	// camera rig origin in IMU/body space (SFConfig tbc + ombc axis-angle)
	double cam_in_imu_pos[3];
	double cam_in_imu_rotvec[3];
};

int pn2_calib_load(struct pn2_rig *out, const char *path);

#ifdef __cplusplus
}
#endif

#endif
