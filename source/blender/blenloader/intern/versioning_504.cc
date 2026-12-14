/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup blenloader
 */

#define DNA_DEPRECATED_ALLOW

#include "DNA_ID.h"
#include "DNA_brush_types.h"
#include "DNA_mesh_types.h"
#include "DNA_modifier_types.h"
#include "DNA_screen_types.h"
#include "DNA_workspace_types.h"

#include "BLI_listbase.hh"
#include "BLI_sys_types.hh"

#include "BKE_brush.hh"
#include "BKE_idtype.hh"
#include "BKE_main.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_paint.hh"
#include "BKE_screen.hh"

#include "readfile.hh"

#include "versioning_common.hh"

// #include "CLG_log.h"

namespace blender {

// static CLG_LogRef LOG = {"blend.doversion"};

void do_versions_after_linking_504(FileData * /*fd*/, Main * /*bmain*/)
{
  /**
   * Always bump subversion in BKE_blender_version.h when adding versioning
   * code here, and wrap it inside a MAIN_VERSION_FILE_ATLEAST check.
   *
   * \note Keep this message at the bottom of the function.
   */
}

static void version_float_socket_value_precision(bNodeSocketValueFloat &value)
{
  /* Zero is an invalid value. This makes the versioning idempotent. */
  if (value.step == 0.0f) {
    value.step = 0.1f;
    value.precision = 3;
  }
}

static void version_float_socket_precision(Main &bmain)
{
  FOREACH_NODETREE_BEGIN (&bmain, ntree, id) {
    for (bNode &node : ntree->nodes) {
      for (bNodeSocket &socket : node.inputs) {
        if (socket.type == SOCK_FLOAT && socket.default_value) {
          version_float_socket_value_precision(
              *static_cast<bNodeSocketValueFloat *>(socket.default_value));
        }
      }
      for (bNodeSocket &socket : node.outputs) {
        if (socket.type == SOCK_FLOAT && socket.default_value) {
          version_float_socket_value_precision(
              *static_cast<bNodeSocketValueFloat *>(socket.default_value));
        }
      }
    }
    ntree->tree_interface.foreach_item([&](bNodeTreeInterfaceItem &item) {
      if (item.item_type == NodeTreeInterfaceItemType::Socket) {
        if (bNodeTreeInterfaceSocket *socket =
                bke::node_interface::get_item_as<bNodeTreeInterfaceSocket>(&item))
        {
          if (socket->socket_typeinfo().type == SOCK_FLOAT && socket->socket_data) {
            version_float_socket_value_precision(
                *static_cast<bNodeSocketValueFloat *>(socket->socket_data));
          }
        }
      }
      return true;
    });
  }
  FOREACH_NODETREE_END;
}

void blo_do_versions_504(FileData * /*fd*/, Library * /*lib*/, Main *bmain)
{
  /* Disable "Set Background Value" input to keep old behavior of Deactivate Voxels node. */
  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 1)) {
    for (bNodeTree &tree : bmain->nodetrees) {
      if (tree.type != NTREE_GEOMETRY) {
        continue;
      }
      for (bNode &node : tree.nodes) {
        if (STREQ(node.idname, "GeometryNodeGridDeactivateVoxels")) {
          if (!bke::node_find_socket(node, SOCK_IN, "Set Background Value"_ustr)) {
            bNodeSocket &input = version_node_add_socket(
                tree, node, SOCK_IN, "NodeSocketBool", "Set Background Value");
            input.default_value_typed<bNodeSocketValueBoolean>()->value = false;
          }
        }
      }
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 2)) {
    for (Mesh &mesh : bmain->meshes) {
      if (mesh.radial_symmetry[0] > 1 || mesh.radial_symmetry[1] > 1 ||
          mesh.radial_symmetry[2] > 1)
      {
        mesh.symmetry |= ME_SYMMETRY_RADIAL;
      }
    }
  }

  /* Tip roundness was added to many brush types in 5.4. Some brushes of these types
   * saved before this change stored a meaningless tip_roundness.*/
  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 3)) {
    for (Brush &brush : bmain->brushes) {
      if (!(brush.ob_mode & OB_MODE_SCULPT)) {
        continue;
      }
      if (ELEM(brush.sculpt_brush_type,
               SCULPT_BRUSH_TYPE_BLOB,
               SCULPT_BRUSH_TYPE_CLAY,
               SCULPT_BRUSH_TYPE_CREASE,
               SCULPT_BRUSH_TYPE_DRAW,
               SCULPT_BRUSH_TYPE_DRAW_SHARP,
               SCULPT_BRUSH_TYPE_GRAB,
               SCULPT_BRUSH_TYPE_INFLATE,
               SCULPT_BRUSH_TYPE_LAYER,
               SCULPT_BRUSH_TYPE_NUDGE,
               SCULPT_BRUSH_TYPE_PINCH,
               SCULPT_BRUSH_TYPE_PLANE,
               SCULPT_BRUSH_TYPE_SCENE_PROJECT,
               SCULPT_BRUSH_TYPE_SLIDE_RELAX,
               SCULPT_BRUSH_TYPE_SMOOTH,
               SCULPT_BRUSH_TYPE_THUMB))
      {
        brush.tip_roundness = 1.0f;
        brush.tip_scale_x = 1.0f;
      }
    }
  }

  /* Default initialize proxy options.*/
  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 4)) {
    for (Scene &scene : bmain->scenes) {
      scene.r.compositor_proxy_preview_scale = 50;
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 7)) {
    version_float_socket_precision(*bmain);
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 8)) {
    for (bScreen &screen : bmain->screens) {
      for (ScrArea &area : screen.areabase) {
        for (SpaceLink &sl : area.spacedata) {
          if (sl.spacetype != SPACE_SEQ) {
            continue;
          }
          ListBaseT<ARegion> *regionbase = (area.spacedata.first() == &sl) ? &area.regionbase :
                                                                             &sl.regionbase;
          if (ARegion *timeline_region = BKE_region_find_in_listbase_by_type(regionbase,
                                                                             RGN_TYPE_WINDOW))
          {
            timeline_region->v2d.align &= ~V2D_ALIGN_NO_NEG_Y;
          }
        }
      }
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 9)) {
    for (Brush &brush : bmain->brushes) {
      if (brush.ob_mode & OB_MODE_TEXTURE_PAINT) {
        BKE_brush_init_mesh_automasking_settings(&brush);
      }
    }
    for (Scene &scene : bmain->scenes) {
      BKE_paint_mesh_automasking_settings_ensure(scene.toolsettings->imapaint.paint);
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 10)) {
    for (Object &object : bmain->objects) {
      for (ModifierData &md : object.modifiers) {
        if (md.type == eModifierType_DataTransfer) {
          auto &dtmd = reinterpret_cast<DataTransferModifierData &>(md);
          /* Update when DT_TYPE_VCOL was saved (prior to eae36be372a6).
           * Nowadays, (1 << 16) is DT_TYPE_MPROPCOL_VERT so that can be checked for (but in
           * _isolation_, if this is set together with DT_TYPE_MLOOPCOL_VERT it could mean a user
           * chose to transfer "Colors" in the modifier "Vertex Data" and that should not
           * be overridden). */
          if (((dtmd.data_types & DT_TYPE_MPROPCOL_VERT) != 0) &&
              ((dtmd.data_types & DT_TYPE_MLOOPCOL_VERT) == 0))
          {
            dtmd.data_types |= DT_TYPE_MPROPCOL_LOOP | DT_TYPE_MLOOPCOL_LOOP;
          }
        }
      }
    }
  }

  /* Enable scene strip range for playback by default. */
  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 11)) {
    for (WorkSpace &workspace : bmain->workspaces) {
      workspace.flags |= WORKSPACE_USE_STRIP_SCENE_RANGE_FOR_PLAYBACK;
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 12)) {
    for (Brush &brush : bmain->brushes) {
      bke::brush::curves_ensure(brush);
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 13)) {
    for (Brush &brush : bmain->brushes) {
      if (!brush.curve_plane_offset) {
        brush.curve_plane_offset = BKE_paint_default_curve();
      }
      if (!brush.curve_area_radius) {
        brush.curve_area_radius = BKE_paint_default_curve();
      }
      if (!brush.curve_flow) {
        brush.curve_flow = brush.paint_flags & BRUSH_PAINT_UNUSED_3 ?
                               BKE_paint_default_curve_inverted() :
                               BKE_paint_default_curve();
      }
      if (!brush.curve_wet_mix) {
        brush.curve_wet_mix = brush.paint_flags & BRUSH_PAINT_UNUSED_4 ?
                                  BKE_paint_default_curve_inverted() :
                                  BKE_paint_default_curve();
      }
      if (!brush.curve_wet_persistence) {
        brush.curve_wet_persistence = brush.paint_flags & BRUSH_PAINT_UNUSED_5 ?
                                          BKE_paint_default_curve_inverted() :
                                          BKE_paint_default_curve();
      }
      if (!brush.curve_density) {
        brush.curve_density = brush.paint_flags & BRUSH_PAINT_UNUSED_6 ?
                                  BKE_paint_default_curve_inverted() :
                                  BKE_paint_default_curve();
      }

      /* Pressure inversion is now handled by the pressure curves. */
      brush.paint_flags &= ~(BRUSH_PAINT_UNUSED_3 | BRUSH_PAINT_UNUSED_4 | BRUSH_PAINT_UNUSED_5 |
                             BRUSH_PAINT_UNUSED_6);
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 14)) {
    /* The brush tip angle is now stored on the brush instead of the texture slots. */
    for (Brush &brush : bmain->brushes) {
      brush.tip_settings.flags |= BRUSH_TIP_RAKE;
      brush.tip_settings.random_angle = 2.0f * float(M_PI);

      float tip_angle = 0.0f;
      if (brush.mtex.brush_map_mode != MTEX_MAP_MODE_STENCIL) {
        tip_angle = brush.mtex.rot_legacy;
      }
      /* Only texture paint used the texture mask slot. */
      if (tip_angle == 0.0f && brush.mask_mtex.brush_map_mode != MTEX_MAP_MODE_STENCIL &&
          brush.ob_mode & OB_MODE_TEXTURE_PAINT)
      {
        tip_angle = brush.mask_mtex.rot_legacy;
      }
      brush.tip_settings.angle = tip_angle;

      if (brush.mtex.brush_map_mode == MTEX_MAP_MODE_STENCIL) {
        brush.mtex.stencil_angle = brush.mtex.rot_legacy;
      }
      if (brush.mask_mtex.brush_map_mode == MTEX_MAP_MODE_STENCIL) {
        brush.mask_mtex.stencil_angle = brush.mask_mtex.rot_legacy;
      }
    }
  }

  if (!MAIN_VERSION_FILE_ATLEAST(bmain, 504, 15)) {
    FOREACH_NODETREE_BEGIN (bmain, tree, id) {
      for (bNode &node : tree->nodes) {
        for (ListBaseT<bNodeSocket> *sockets : {&node.inputs, &node.outputs}) {
          for (bNodeSocket &socket : *sockets) {
            if (socket.type != SOCK_CLOSURE) {
              continue;
            }
            if (socket.default_value) {
              continue;
            }
            socket.default_value = bke::socket_value_new(SOCK_CLOSURE, PROP_NONE);
          }
        }
      }
    }
    FOREACH_NODETREE_END;
  }

  /**
   * Always bump subversion in BKE_blender_version.h when adding versioning
   * code here, and wrap it inside a MAIN_VERSION_FILE_ATLEAST check.
   *
   * \note Keep this message at the bottom of the function.
   */
}

}  // namespace blender
