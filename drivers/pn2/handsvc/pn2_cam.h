// pn2_cam: fused tracking-camera reader for the Pico Neo 2.
//
// Wraps the stock libqvrcamera_client.so C ops tables: creates a camera
// client, attaches the "tracking" device (the two OV9282s fused into one
// 1280x400 grayscale image, left camera in the left half), starts streaming
// and hands out one frame at a time. The service side of this lives in
// pn2_handsvc; nothing else should open the cameras.
#ifndef PN2_CAM_H
#define PN2_CAM_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct pn2_cam_frame {
	const uint8_t *data; // 1280x400 grayscale, tightly packed
	uint32_t width;
	uint32_t height;
	uint64_t timestamp;  // device clock domain, not CLOCK_MONOTONIC
	int32_t id;          // token for pn2_cam_release
};

struct pn2_cam;

struct pn2_cam *pn2_cam_open(void);
int pn2_cam_start(struct pn2_cam *c);
int pn2_cam_get_frame(struct pn2_cam *c, struct pn2_cam_frame *out);
void pn2_cam_release(struct pn2_cam *c, int32_t id);
void pn2_cam_close(struct pn2_cam *c);

#ifdef __cplusplus
}
#endif

#endif
