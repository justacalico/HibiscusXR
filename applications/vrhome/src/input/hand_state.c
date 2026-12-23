#define _POSIX_C_SOURCE 200809L

#include "hand_state.h"

#include <fcntl.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

static uint32_t
rd_u32(const volatile uint8_t *p)
{
	uint32_t v;
	memcpy(&v, (const void *)p, sizeof(v));
	return v;
}

static uint64_t
rd_u64(const volatile uint8_t *p)
{
	uint64_t v;
	memcpy(&v, (const void *)p, sizeof(v));
	return v;
}

static void
wr_u32(volatile uint8_t *p, uint32_t v)
{
	memcpy((void *)p, &v, sizeof(v));
}

static void
wr_u64(volatile uint8_t *p, uint64_t v)
{
	memcpy((void *)p, &v, sizeof(v));
}

static void
decode_hand(const volatile uint8_t *blk, struct hand_state *out)
{
	out->flags = rd_u32(blk + HAND_BLK_FLAGS);
	memcpy(out->palm, (const void *)(blk + HAND_BLK_PALM), sizeof(out->palm));
	memcpy(out->joints, (const void *)(blk + HAND_BLK_JOINTS),
	       sizeof(out->joints));
}

int
hand_share_open(struct hand_share *s, const char *path)
{
	int fd = open(path ? path : HAND_SHARE_PATH, O_RDONLY | O_CLOEXEC);
	if (fd < 0) {
		return -1;
	}
	void *map = mmap(NULL, HAND_SHARE_SIZE, PROT_READ, MAP_SHARED, fd, 0);
	if (map == MAP_FAILED) {
		close(fd);
		return -1;
	}
	s->fd = fd;
	s->map = (volatile uint8_t *)map;
	s->size = HAND_SHARE_SIZE;
	return 0;
}

void
hand_share_close(struct hand_share *s)
{
	if (s->map != NULL) {
		munmap((void *)s->map, s->size);
		s->map = NULL;
	}
	if (s->fd >= 0) {
		close(s->fd);
		s->fd = -1;
	}
}

int
hand_share_read(struct hand_share *s, struct hand_snapshot *out)
{
	if (s->map == NULL) {
		return -1;
	}
	for (int tries = 0; tries < 8; tries++) {
		uint32_t seq0 = rd_u32(s->map + HAND_HDR_SEQ);
		if (seq0 & 1) {
			continue;
		}
		uint8_t buf[HAND_SHARE_SIZE];
		memcpy(buf, (const void *)s->map, sizeof(buf));
		uint32_t seq1 = rd_u32(buf + HAND_HDR_SEQ);
		if (seq1 != seq0) {
			continue;
		}
		uint32_t version = rd_u32(buf + HAND_HDR_VERSION);
		if (version != HAND_SHARE_VERSION) {
			return -1;
		}
		out->timestamp_ns = (int64_t)rd_u64(buf + HAND_HDR_TS);
		memcpy(out->rig, buf + HAND_HDR_RIG, sizeof(out->rig));
		out->rig_ok = out->rig[6] != 0.0f; // quat w nonzero means written
		decode_hand(buf + HAND_BLOCK(HAND_LEFT), &out->hands[HAND_LEFT]);
		decode_hand(buf + HAND_BLOCK(HAND_RIGHT), &out->hands[HAND_RIGHT]);
		return 0;
	}
	return -1;
}

int
hand_share_create(struct hand_share *s, const char *path)
{
	int fd = open(path ? path : HAND_SHARE_PATH, O_RDWR | O_CREAT | O_CLOEXEC,
	              0666);
	if (fd < 0) {
		return -1;
	}
	if (ftruncate(fd, HAND_SHARE_SIZE) != 0) {
		close(fd);
		return -1;
	}
	void *map = mmap(NULL, HAND_SHARE_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED,
	                 fd, 0);
	if (map == MAP_FAILED) {
		close(fd);
		return -1;
	}
	s->fd = fd;
	s->map = (volatile uint8_t *)map;
	s->size = HAND_SHARE_SIZE;
	memset((void *)s->map, 0, HAND_SHARE_SIZE);
	wr_u32(s->map + HAND_HDR_VERSION, HAND_SHARE_VERSION);
	return 0;
}

int
hand_share_write(struct hand_share *s, int64_t timestamp_ns,
                 const struct hand_state hands[HAND_COUNT])
{
	if (s->map == NULL) {
		return -1;
	}
	uint32_t seq = rd_u32(s->map + HAND_HDR_SEQ);
	wr_u32(s->map + HAND_HDR_SEQ, seq + 1); // odd: writing
	__sync_synchronize();
	wr_u64(s->map + HAND_HDR_TS, (uint64_t)timestamp_ns);
	for (int i = 0; i < HAND_COUNT; i++) {
		volatile uint8_t *blk = s->map + HAND_BLOCK(i);
		wr_u32(blk + HAND_BLK_FLAGS, hands[i].flags);
		memcpy((void *)(blk + HAND_BLK_PALM), hands[i].palm,
		       sizeof(hands[i].palm));
		memcpy((void *)(blk + HAND_BLK_JOINTS), hands[i].joints,
		       sizeof(hands[i].joints));
	}
	__sync_synchronize();
	wr_u32(s->map + HAND_HDR_SEQ, seq + 2); // even: done
	return 0;
}

void
hand_share_set_rig(struct hand_share *s, const float pose[7])
{
	if (s->map == NULL) {
		return;
	}
	uint32_t seq = rd_u32(s->map + HAND_HDR_SEQ);
	wr_u32(s->map + HAND_HDR_SEQ, seq + 1);
	__sync_synchronize();
	memcpy((void *)(s->map + HAND_HDR_RIG), pose, 7 * sizeof(float));
	__sync_synchronize();
	wr_u32(s->map + HAND_HDR_SEQ, seq + 2);
}
