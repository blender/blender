/* SPDX-FileCopyrightText: 2011-2022 Blender Foundation
 *
 * SPDX-License-Identifier: Apache-2.0 */

#pragma once

#ifdef WITH_OSL

#  include <OSL/oslexec.h>

#  include "util/map.h"
#  include "util/param.h"
#  include "util/vector.h"

#  include "kernel/types.h"

#  include "kernel/osl/compat.h"
#  include "kernel/osl/thread_data.h"
#  include "kernel/osl/types.h"

#  ifndef WIN32
using std::isfinite;
#  endif

CCL_NAMESPACE_BEGIN

class OSLRenderServices;
class ColorSpaceProcessor;
struct ThreadKernelGlobalsCPU;

/* OSL Globals
 *
 * Data needed by OSL render services, that is global to a rendering session.
 * This includes all OSL shaders, name to attribute mapping and texture handles.
 */

struct OSLGlobals {
  OSLGlobals()
  {
    ss = nullptr;
    services = nullptr;
    use_shading = false;
    use_camera = false;
  }

  bool use_shading;
  bool use_camera;

  /* shading system */
  OSL::ShadingSystem *ss;
  OSLRenderServices *services;

  /* shader states */
  vector<OSL::ShaderGroupRef> surface_state;
  vector<OSL::ShaderGroupRef> volume_state;
  vector<OSL::ShaderGroupRef> displacement_state;
  vector<OSL::ShaderGroupRef> bump_state;
  OSL::ShaderGroupRef background_state;
  OSL::ShaderGroupRef camera_state;

  /* attributes */
  using ObjectNameMap = unordered_map<OSLUStringHash, int>;

  ObjectNameMap object_name_map;
  vector<ustring> object_names;
};

CCL_NAMESPACE_END

#endif
