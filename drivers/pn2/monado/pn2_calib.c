// pn2_calib: parse the factory stereo calibration at
// /persist/pvr/camera/device_calibration.xml into the pieces hand tracking
// needs: per-camera fisheye intrinsics, the cam1-in-cam0 rig transform, and
// the camera-from-IMU pose (SFConfig ombc/tbc) used to attach the hand
// tracking space to the head.
//
// Written per unit by Pico's factory tooling with a fixed attribute order,
// so plain scans keep this dependency-free. Shared by drv_pn2 and
// pn2_handsvc - one parser, no copies.
#include "pn2_calib.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int
scan_doubles(const char *s, double *out, int n)
{
	for (int i = 0; i < n; i++) {
		char *end;
		out[i] = strtod(s, &end);
		if (end == s) {
			return -1;
		}
		s = end;
	}
	return 0;
}

// value of `attr` inside the first `tag` element at or after `from`
static const char *
find_attr(const char *from, const char *tag, const char *attr)
{
	const char *p = strstr(from, tag);
	if (p == NULL) {
		return NULL;
	}
	const char *close = strchr(p, '>');
	char needle[64];
	snprintf(needle, sizeof(needle), "%s=\"", attr);
	const char *a = strstr(p, needle);
	if (a == NULL || close == NULL || a > close) {
		return NULL;
	}
	return a + strlen(needle);
}

// isolate one <Camera>..</Camera> block, returns end of block
static const char *
camera_block(const char *xml, int index, char *buf, size_t bufsz)
{
	const char *p = xml;
	for (int i = 0; i <= index; i++) {
		p = strstr(p, "<Camera ");
		if (p == NULL) {
			return NULL;
		}
		if (i < index) {
			p++;
		}
	}
	const char *end = strstr(p, "</Camera>");
	if (end == NULL) {
		return NULL;
	}
	size_t n = (size_t)(end - p);
	if (n >= bufsz) {
		return NULL;
	}
	memcpy(buf, p, n);
	buf[n] = '\0';
	return end;
}

int
pn2_calib_load(struct pn2_rig *out, const char *path)
{
	FILE *f = fopen(path, "rb");
	if (f == NULL) {
		return -1;
	}
	static char xml[8192];
	size_t n = fread(xml, 1, sizeof(xml) - 1, f);
	fclose(f);
	xml[n] = '\0';

	memset(out, 0, sizeof(*out));

	for (int i = 0; i < 2; i++) {
		static char blk[2048];
		if (camera_block(xml, i, blk, sizeof(blk)) == NULL) {
			return -1;
		}
		const char *a;
		a = find_attr(blk, "<Calibration", "size");
		if (a == NULL ||
		    sscanf(a, "%d %d", &out->cam[i].width, &out->cam[i].height) != 2) {
			return -1;
		}
		a = find_attr(blk, "<Calibration", "principal_point");
		if (a == NULL ||
		    sscanf(a, "%lf %lf", &out->cam[i].cx, &out->cam[i].cy) != 2) {
			return -1;
		}
		a = find_attr(blk, "<Calibration", "focal_length");
		if (a == NULL ||
		    sscanf(a, "%lf %lf", &out->cam[i].fx, &out->cam[i].fy) != 2) {
			return -1;
		}
		// radial_distortion carries 6 numbers, the fisheye kb4 set is first
		a = find_attr(blk, "<Calibration", "radial_distortion");
		if (a == NULL || scan_doubles(a, out->cam[i].k, 4) != 0) {
			return -1;
		}
		if (i == 1) {
			a = find_attr(blk, "<Rig", "translation");
			if (a == NULL || scan_doubles(a, out->translation, 3) != 0) {
				return -1;
			}
			a = find_attr(blk, "<Rig", "rowMajorRotationMat");
			if (a == NULL || scan_doubles(a, &out->rotation[0][0], 9) != 0) {
				return -1;
			}
		}
	}

	// camera rig in IMU space: ombc is the axis-angle of R, tbc the offset
	const char *a = find_attr(xml, "<Stateinit", "tbc");
	if (a == NULL || scan_doubles(a, out->cam_in_imu_pos, 3) != 0) {
		return -1;
	}
	a = find_attr(xml, "<Stateinit", "ombc");
	if (a == NULL || scan_doubles(a, out->cam_in_imu_rotvec, 3) != 0) {
		return -1;
	}
	return 0;
}
