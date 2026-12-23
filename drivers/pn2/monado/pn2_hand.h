// Copyright 2025, PN2Lineage
// SPDX-License-Identifier: BSL-1.0
/*!
 * @file
 * @brief  Pico Neo 2 hand tracker: sharemem-fed xrt_device.
 * @ingroup drv_pn2
 */
#pragma once

#include "xrt/xrt_device.h"

#ifdef __cplusplus
extern "C" {
#endif

struct xrt_device *
pn2_hand_create(void);

/*!
 * Camera-rig-in-IMU offset for the tracking override, parsed from the
 * factory calibration. Returns 0 on success.
 * @ingroup drv_pn2
 */
int
pn2_hand_cam_in_imu(struct xrt_pose *out);

#ifdef __cplusplus
}
#endif
