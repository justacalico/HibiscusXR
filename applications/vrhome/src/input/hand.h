#pragma once

#include "../math/mat4.h"

struct HudEngine;

// read the hand sharemem snapshot, refresh world-space joints and push
// pinch edges into the confirm path. Called once per frame after ctrlTick.
void handTick(HudEngine* e, const Mat4& head, long long nowMs);
