#pragma once

#include "../math/mat4.h"

struct HudEngine;

// tracked-hand skeletons: bones + joint points in world space
void drawHands(HudEngine* e, const Mat4& viewProj);
