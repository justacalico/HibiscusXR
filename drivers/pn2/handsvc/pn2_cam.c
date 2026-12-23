// pn2_cam: fused tracking-camera reader for the Pico Neo 2.
//
// The stock libqvrcamera_client.so exports two static objects through
// getQvrCameraClientInstance/getQvrCameraDeviceInstance. Each is a
// {impl, ops} pair where ops is a table of plain-C entry points taking the
// impl pointer as the first argument. The table order and the qvrcamera_frame
// layout below were recovered from libairservice.so (attachQvrCamera /
// get6DofImage) and verified live on device.
#include "pn2_cam.h"

#include <dlfcn.h>
#include <string.h>
#include <stdlib.h>

struct qvr_obj {
	void *impl;
	void *ops;
};

// ops indices inside camera_client_ops
#define COP_CREATE 0
#define COP_ATTACH 3

// ops indices inside camera_device_ops
#define DOP_STATE 1
#define DOP_START 7
#define DOP_STOP 8
#define DOP_FRAMENUM 9
#define DOP_GETFRAME 11
#define DOP_RELEASE 12

struct qvrcamera_frame {
	int32_t id;
	int32_t pad0;
	uint64_t timestamp;
	uint32_t f16;
	uint32_t pad1;
	uint64_t data;
	uint32_t size;
	uint32_t width;
	uint32_t height;
	uint32_t f44;
	uint32_t f48;
	uint32_t f52;
};

struct pn2_cam {
	void *lib;
	void *client;
	void *device;
	void **dops;
	int last_id;
};

struct pn2_cam *
pn2_cam_open(void)
{
	void *lib = dlopen("/system/lib64/libqvrcamera_client.so",
	                   RTLD_NOW | RTLD_LOCAL);
	if (lib == NULL) {
		lib = dlopen("/vendor/lib64/libqvrcamera_client.so",
		             RTLD_NOW | RTLD_LOCAL);
	}
	if (lib == NULL) {
		return NULL;
	}

	struct qvr_obj *(*get_client)(void) =
	    (struct qvr_obj *(*)(void))dlsym(lib, "getQvrCameraClientInstance");
	struct qvr_obj *(*get_device)(void) =
	    (struct qvr_obj *(*)(void))dlsym(lib, "getQvrCameraDeviceInstance");
	if (get_client == NULL || get_device == NULL) {
		dlclose(lib);
		return NULL;
	}

	struct qvr_obj *client = get_client();
	void **cops = (void **)client->ops;
	void *cimpl = ((void *(*)(void *))cops[COP_CREATE])(client);
	if (cimpl == NULL) {
		dlclose(lib);
		return NULL;
	}
	void *dimpl =
	    ((void *(*)(void *, const char *))cops[COP_ATTACH])(cimpl, "tracking");
	if (dimpl == NULL) {
		dlclose(lib);
		return NULL;
	}

	struct pn2_cam *c = calloc(1, sizeof(*c));
	c->lib = lib;
	c->client = cimpl;
	c->device = dimpl;
	c->dops = (void **)get_device()->ops;
	c->last_id = -1;
	return c;
}

int
pn2_cam_start(struct pn2_cam *c)
{
	int state = -1;
	((int (*)(void *, int *))c->dops[DOP_STATE])(c->device, &state);
	return ((int (*)(void *))c->dops[DOP_START])(c->device);
}

int
pn2_cam_get_frame(struct pn2_cam *c, struct pn2_cam_frame *out)
{
	int fnum = c->last_id;
	((int (*)(void *, int *))c->dops[DOP_FRAMENUM])(c->device, &fnum);

	struct qvrcamera_frame f;
	memset(&f, 0, sizeof(f));
	int ret = ((int (*)(void *, int *, int, int, void *))c->dops[DOP_GETFRAME])(
	    c->device, &fnum, 0, 0, &f);
	if (ret != 0 || f.data == 0) {
		return ret;
	}
	out->data = (const uint8_t *)(uintptr_t)f.data;
	out->width = f.width;
	out->height = f.height;
	out->timestamp = f.timestamp;
	out->id = fnum;
	c->last_id = fnum;
	return 0;
}

void
pn2_cam_release(struct pn2_cam *c, int32_t id)
{
	((int (*)(void *, int))c->dops[DOP_RELEASE])(c->device, id);
}

void
pn2_cam_close(struct pn2_cam *c)
{
	if (c == NULL) {
		return;
	}
	((int (*)(void *))c->dops[DOP_STOP])(c->device);
	dlclose(c->lib);
	free(c);
}
