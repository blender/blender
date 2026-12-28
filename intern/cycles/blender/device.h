/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

namespace blender {
struct Scene;
struct UserDef;
}  // namespace blender

#include "device/device.h"

CCL_NAMESPACE_BEGIN

/* Get number of threads to use for rendering. */
int blender_device_threads(blender::Scene &b_scene);

/* Convert Blender settings to device specification. In addition, denoise_device
 * contains the device to use for denoising. */
DeviceInfo blender_device_info(blender::UserDef &b_preferences,
                               blender::Scene &b_scene,
                               bool background,
                               bool preview,
                               DeviceInfo &denoise_device);

CCL_NAMESPACE_END
