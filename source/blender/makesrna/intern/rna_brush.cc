/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_brush_types.h"
#include "DNA_gpencil_legacy_types.h"
#include "DNA_scene_types.h"
#include "DNA_texture_types.h"

#include "BLI_math_base_c.hh"
#include "BLI_string_utf8_symbols.hh"

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "IMB_imbuf.hh"

#include "WM_types.hh"

namespace blender {

static const EnumPropertyItem prop_direction_items[] = {
    {0, "ADD", ICON_ADD, "Add", "Add effect of brush"},
    {BRUSH_DIR_IN, "SUBTRACT", ICON_REMOVE, "Subtract", "Subtract effect of brush"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem sculpt_stroke_method_items[] = {
    {BRUSH_STROKE_DOTS, "DOTS", 0, "Dots", "Apply paint on each mouse move step"},
    {BRUSH_STROKE_DRAG_DOT,
     "DRAG_DOT",
     0,
     "Drag Dot",
     "Allows a single dot to be carefully positioned"},
    {BRUSH_STROKE_SPACE,
     "SPACE",
     0,
     "Space",
     "Limit brush application to the distance specified by spacing"},
    {BRUSH_STROKE_AIRBRUSH,
     "AIRBRUSH",
     0,
     "Airbrush",
     "Keep applying paint effect while holding mouse (spray)"},
    {BRUSH_STROKE_ANCHORED,
     "ANCHORED",
     0,
     "Anchored",
     "Keep the brush anchored to the initial location"},
    {BRUSH_STROKE_LINE, "LINE", 0, "Line", "Draw a line with dabs separated according to spacing"},
    {BRUSH_STROKE_CURVE,
     "CURVE",
     0,
     "Curve",
     "Define the stroke curve with a Bézier curve (dabs are separated according to spacing)"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_brush_texture_slot_map_all_mode_items[] = {
    {MTEX_MAP_MODE_VIEW, "VIEW_PLANE", 0, "View Plane", ""},
    {MTEX_MAP_MODE_AREA, "AREA_PLANE", 0, "Area Plane", ""},
    {MTEX_MAP_MODE_TILED, "TILED", 0, "Tiled", ""},
    {MTEX_MAP_MODE_3D, "3D", 0, "3D", ""},
    {MTEX_MAP_MODE_RANDOM, "RANDOM", 0, "Random", ""},
    {MTEX_MAP_MODE_STENCIL, "STENCIL", 0, "Stencil", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_curve_preset_items[] = {
    {BRUSH_CURVE_CUSTOM, "CUSTOM", ICON_RNDCURVE, "Custom", ""},
    {BRUSH_CURVE_SMOOTH, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", ""},
    {BRUSH_CURVE_SMOOTHER, "SMOOTHER", ICON_SMOOTHCURVE, "Smoother", ""},
    {BRUSH_CURVE_SPHERE, "SPHERE", ICON_SPHERECURVE, "Sphere", ""},
    {BRUSH_CURVE_ROOT, "ROOT", ICON_ROOTCURVE, "Root", ""},
    {BRUSH_CURVE_SHARP, "SHARP", ICON_SHARPCURVE, "Sharp", ""},
    {BRUSH_CURVE_LIN, "LIN", ICON_LINCURVE, "Linear", ""},
    {BRUSH_CURVE_POW4, "POW4", ICON_SHARPCURVE, "Sharper", ""},
    {BRUSH_CURVE_INVSQUARE, "INVSQUARE", ICON_INVERSESQUARECURVE, "Inverse Square", ""},
    {BRUSH_CURVE_CONSTANT, "CONSTANT", ICON_NOCURVE, "Constant", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

/* NOTE: we don't actually turn these into a single enum bit-mask property,
 * instead we construct individual boolean properties. */
const EnumPropertyItem rna_enum_shared_automasking_flag_items[] = {
    {BRUSH_AUTOMASKING_TOPOLOGY,
     "use_automasking_topology",
     0,
     "Topology",
     "Affect only vertices connected to the active vertex under the brush"},
    {BRUSH_AUTOMASKING_FACE_SETS,
     "use_automasking_face_sets",
     0,
     "Face Sets",
     "Affect only vertices that share face sets with the active vertex"},
    {BRUSH_AUTOMASKING_BOUNDARY_EDGES,
     "use_automasking_boundary_edges",
     0,
     "Mesh Boundary Auto-Masking",
     "Do not affect non manifold boundary edges"},
    {BRUSH_AUTOMASKING_BOUNDARY_FACE_SETS,
     "use_automasking_boundary_face_sets",
     0,
     "Face Sets Boundary Automasking",
     "Do not affect vertices that belong to a face set boundary"},
    {BRUSH_AUTOMASKING_CAVITY_NORMAL,
     "use_automasking_cavity",
     0,
     "Cavity Mask",
     "Do not affect vertices on peaks, based on the surface curvature"},
    {BRUSH_AUTOMASKING_CAVITY_INVERTED,
     "use_automasking_cavity_inverted",
     0,
     "Inverted Cavity Mask",
     "Do not affect vertices within crevices, based on the surface curvature"},
    {BRUSH_AUTOMASKING_CAVITY_USE_CURVE,
     "use_automasking_custom_cavity_curve",
     0,
     "Custom Cavity Curve",
     "Use custom curve"},
    {BRUSH_AUTOMASKING_BRUSH_NORMAL,
     "use_automasking_start_normal",
     0,
     "Area Normal",
     "Affect only vertices with a similar normal to where the stroke starts"},
    {BRUSH_AUTOMASKING_VIEW_NORMAL,
     "use_automasking_view_normal",
     0,
     "View Normal",
     "Affect only vertices with a normal that faces the viewer"},
    {BRUSH_AUTOMASKING_VIEW_OCCLUSION,
     "use_automasking_view_occlusion",
     0,
     "Occlusion",
     "Only affect vertices that are not occluded by other faces (slower performance)"},
    {0, nullptr, 0, nullptr, nullptr}};

const EnumPropertyItem rna_enum_brush_sculpt_brush_type_items[] = {
    {SCULPT_BRUSH_TYPE_DRAW, "DRAW", 0, "Draw", ""},
    {SCULPT_BRUSH_TYPE_DRAW_SHARP, "DRAW_SHARP", 0, "Draw Sharp", ""},
    {SCULPT_BRUSH_TYPE_CLAY, "CLAY", 0, "Clay", ""},
    {SCULPT_BRUSH_TYPE_CLAY_STRIPS, "CLAY_STRIPS", 0, "Clay Strips", ""},
    {SCULPT_BRUSH_TYPE_CLAY_THUMB, "CLAY_THUMB", 0, "Clay Thumb", ""},
    {SCULPT_BRUSH_TYPE_LAYER, "LAYER", 0, "Layer", ""},
    {SCULPT_BRUSH_TYPE_INFLATE, "INFLATE", 0, "Inflate", ""},
    {SCULPT_BRUSH_TYPE_BLOB, "BLOB", 0, "Blob", ""},
    {SCULPT_BRUSH_TYPE_CREASE, "CREASE", 0, "Crease", ""},
    RNA_ENUM_ITEM_SEPR,
    {SCULPT_BRUSH_TYPE_SMOOTH, "SMOOTH", 0, "Smooth", ""},
    {SCULPT_BRUSH_TYPE_PLANE, "PLANE", 0, "Plane", ""},
    {SCULPT_BRUSH_TYPE_MULTIPLANE_SCRAPE, "MULTIPLANE_SCRAPE", 0, "Multi-plane Scrape", ""},
    {SCULPT_BRUSH_TYPE_PINCH, "PINCH", 0, "Pinch", ""},
    RNA_ENUM_ITEM_SEPR,
    {SCULPT_BRUSH_TYPE_GRAB, "GRAB", 0, "Grab", ""},
    {SCULPT_BRUSH_TYPE_ELASTIC_DEFORM, "ELASTIC_DEFORM", 0, "Elastic Deform", ""},
    {SCULPT_BRUSH_TYPE_SNAKE_HOOK, "SNAKE_HOOK", 0, "Snake Hook", ""},
    {SCULPT_BRUSH_TYPE_THUMB, "THUMB", 0, "Thumb", ""},
    {SCULPT_BRUSH_TYPE_POSE, "POSE", 0, "Pose", ""},
    {SCULPT_BRUSH_TYPE_NUDGE, "NUDGE", 0, "Nudge", ""},
    {SCULPT_BRUSH_TYPE_ROTATE, "ROTATE", 0, "Rotate", ""},
    {SCULPT_BRUSH_TYPE_SLIDE_RELAX, "TOPOLOGY", 0, "Slide Relax", ""},
    {SCULPT_BRUSH_TYPE_BOUNDARY, "BOUNDARY", 0, "Boundary", ""},
    {SCULPT_BRUSH_TYPE_SCENE_PROJECT, "SCENE_PROJECT", 0, "Scene Project", ""},
    RNA_ENUM_ITEM_SEPR,
    {SCULPT_BRUSH_TYPE_CLOTH, "CLOTH", 0, "Cloth", ""},
    {SCULPT_BRUSH_TYPE_SIMPLIFY, "SIMPLIFY", 0, "Simplify", ""},
    {SCULPT_BRUSH_TYPE_MASK, "MASK", 0, "Mask", ""},
    {SCULPT_BRUSH_TYPE_DRAW_FACE_SETS, "DRAW_FACE_SETS", 0, "Draw Face Sets", ""},
    {SCULPT_BRUSH_TYPE_DISPLACEMENT_ERASER,
     "DISPLACEMENT_ERASER",
     0,
     "Multires Displacement Eraser",
     ""},
    {SCULPT_BRUSH_TYPE_DISPLACEMENT_SMEAR,
     "DISPLACEMENT_SMEAR",
     0,
     "Multires Displacement Smear",
     ""},
    {SCULPT_BRUSH_TYPE_PAINT, "PAINT", 0, "Paint", ""},
    {SCULPT_BRUSH_TYPE_SMEAR, "SMEAR", 0, "Smear", ""},
    {SCULPT_BRUSH_TYPE_BLUR, "BLUR", 0, "Blur", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_vertex_brush_type_items[] = {
    {VPAINT_BRUSH_TYPE_DRAW, "DRAW", 0, "Draw", ""},
    {VPAINT_BRUSH_TYPE_BLUR, "BLUR", 0, "Blur", ""},
    {VPAINT_BRUSH_TYPE_AVERAGE, "AVERAGE", 0, "Average", ""},
    {VPAINT_BRUSH_TYPE_SMEAR, "SMEAR", 0, "Smear", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_weight_brush_type_items[] = {
    {WPAINT_BRUSH_TYPE_DRAW, "DRAW", 0, "Draw", ""},
    {WPAINT_BRUSH_TYPE_BLUR, "BLUR", 0, "Blur", ""},
    {WPAINT_BRUSH_TYPE_AVERAGE, "AVERAGE", 0, "Average", ""},
    {WPAINT_BRUSH_TYPE_SMEAR, "SMEAR", 0, "Smear", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_image_brush_type_items[] = {
    {IMAGE_PAINT_BRUSH_TYPE_DRAW, "DRAW", 0, "Draw", ""},
    {IMAGE_PAINT_BRUSH_TYPE_SOFTEN, "SOFTEN", 0, "Soften", ""},
    {IMAGE_PAINT_BRUSH_TYPE_SMEAR, "SMEAR", 0, "Smear", ""},
    {IMAGE_PAINT_BRUSH_TYPE_CLONE, "CLONE", 0, "Clone", ""},
    {IMAGE_PAINT_BRUSH_TYPE_FILL, "FILL", 0, "Fill", ""},
    {IMAGE_PAINT_BRUSH_TYPE_MASK, "MASK", 0, "Mask", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_gpencil_types_items[] = {
    {GPAINT_BRUSH_TYPE_DRAW,
     "DRAW",
     ICON_STROKE,
     "Draw",
     "The brush is of type used for drawing strokes"},
    {GPAINT_BRUSH_TYPE_FILL,
     "FILL",
     ICON_COLOR,
     "Fill",
     "The brush is of type used for filling areas"},
    {GPAINT_BRUSH_TYPE_ERASE,
     "ERASE",
     ICON_PANEL_CLOSE,
     "Erase",
     "The brush is used for erasing strokes"},
    {GPAINT_BRUSH_TYPE_TINT, "TINT", 0, "Tint", "The brush is of type used for tinting strokes"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_gpencil_vertex_types_items[] = {
    {GPVERTEX_BRUSH_TYPE_DRAW, "DRAW", 0, "Draw", "Paint a color on stroke points"},
    {GPVERTEX_BRUSH_TYPE_BLUR,
     "BLUR",
     0,
     "Blur",
     "Smooth out the colors of adjacent stroke points"},
    {GPVERTEX_BRUSH_TYPE_AVERAGE,
     "AVERAGE",
     0,
     "Average",
     "Smooth out colors with the average color under the brush"},
    {GPVERTEX_BRUSH_TYPE_SMEAR,
     "SMEAR",
     0,
     "Smear",
     "Smudge colors by grabbing and dragging them"},
    {GPVERTEX_BRUSH_TYPE_REPLACE,
     "REPLACE",
     0,
     "Replace",
     "Replace the color of stroke points that already have a color applied"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_gpencil_sculpt_types_items[] = {
    {GPSCULPT_BRUSH_TYPE_SMOOTH, "SMOOTH", 0, "Smooth", "Smooth stroke points"},
    {GPSCULPT_BRUSH_TYPE_THICKNESS, "THICKNESS", 0, "Thickness", "Adjust thickness of strokes"},
    {GPSCULPT_BRUSH_TYPE_STRENGTH, "STRENGTH", 0, "Strength", "Adjust color strength of strokes"},
    {GPSCULPT_BRUSH_TYPE_RANDOMIZE,
     "RANDOMIZE",
     0,
     "Randomize",
     "Introduce jitter/randomness into strokes"},
    {GPSCULPT_BRUSH_TYPE_GRAB,
     "GRAB",
     0,
     "Grab",
     "Translate the set of points initially within the brush circle"},
    {GPSCULPT_BRUSH_TYPE_PUSH,
     "PUSH",
     0,
     "Push",
     "Move points out of the way, as if combing them"},
    {GPSCULPT_BRUSH_TYPE_TWIST,
     "TWIST",
     0,
     "Twist",
     "Rotate points around the midpoint of the brush"},
    {GPSCULPT_BRUSH_TYPE_PINCH,
     "PINCH",
     0,
     "Pinch",
     "Pull points towards the midpoint of the brush"},
    {GPSCULPT_BRUSH_TYPE_CLONE,
     "CLONE",
     0,
     "Clone",
     "Paste copies of the strokes stored on the internal clipboard"},
    {0, nullptr, 0, nullptr, nullptr}};

const EnumPropertyItem rna_enum_brush_gpencil_weight_types_items[] = {
    {GPWEIGHT_BRUSH_TYPE_DRAW, "WEIGHT", 0, "Weight", "Paint weight in active vertex group"},
    {GPWEIGHT_BRUSH_TYPE_BLUR, "BLUR", 0, "Blur", "Blur weight in active vertex group"},
    {GPWEIGHT_BRUSH_TYPE_AVERAGE,
     "AVERAGE",
     0,
     "Average",
     "Average weight in active vertex group"},
    {GPWEIGHT_BRUSH_TYPE_SMEAR, "SMEAR", 0, "Smear", "Smear weight in active vertex group"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_brush_curves_sculpt_brush_type_items[] = {
    {CURVES_SCULPT_BRUSH_TYPE_SELECTION_PAINT, "SELECTION_PAINT", 0, "Paint Selection", ""},
    RNA_ENUM_ITEM_SEPR,
    {CURVES_SCULPT_BRUSH_TYPE_ADD, "ADD", 0, "Add", ""},
    {CURVES_SCULPT_BRUSH_TYPE_DELETE, "DELETE", 0, "Delete", ""},
    {CURVES_SCULPT_BRUSH_TYPE_DENSITY, "DENSITY", 0, "Density", ""},
    RNA_ENUM_ITEM_SEPR,
    {CURVES_SCULPT_BRUSH_TYPE_COMB, "COMB", 0, "Comb", ""},
    {CURVES_SCULPT_BRUSH_TYPE_SNAKE_HOOK, "SNAKE_HOOK", 0, "Snake Hook", ""},
    {CURVES_SCULPT_BRUSH_TYPE_GROW_SHRINK, "GROW_SHRINK", 0, "Grow / Shrink", ""},
    {CURVES_SCULPT_BRUSH_TYPE_CUT, "CUT", 0, "Cut", ""},
    {CURVES_SCULPT_BRUSH_TYPE_PINCH, "PINCH", 0, "Pinch", ""},
    {CURVES_SCULPT_BRUSH_TYPE_PUFF, "PUFF", 0, "Puff", ""},
    {CURVES_SCULPT_BRUSH_TYPE_SMOOTH, "SMOOTH", 0, "Smooth", ""},
    {CURVES_SCULPT_BRUSH_TYPE_SLIDE, "SLIDE", 0, "Slide", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifndef RNA_RUNTIME
static EnumPropertyItem rna_enum_gpencil_brush_eraser_modes_items[] = {
    {GP_BRUSH_ERASER_SOFT,
     "SOFT",
     0,
     "Dissolve",
     "Erase strokes, fading their points strength and thickness"},
    {GP_BRUSH_ERASER_HARD, "HARD", 0, "Point", "Erase stroke points"},
    {GP_BRUSH_ERASER_STROKE, "STROKE", 0, "Stroke", "Erase entire strokes"},
    {0, nullptr, 0, nullptr, nullptr},
};

static EnumPropertyItem rna_enum_gpencil_fill_draw_modes_items[] = {
    {GP_FILL_DMODE_BOTH,
     "BOTH",
     0,
     "All",
     "Use both visible strokes and edit lines as fill boundary limits"},
    {GP_FILL_DMODE_STROKE, "STROKE", 0, "Strokes", "Use visible strokes as fill boundary limits"},
    {GP_FILL_DMODE_CONTROL, "CONTROL", 0, "Edit Lines", "Use edit lines as fill boundary limits"},
    {0, nullptr, 0, nullptr, nullptr}};

static EnumPropertyItem rna_enum_gpencil_fill_extend_modes_items[] = {
    {GP_FILL_EMODE_EXTEND, "EXTEND", 0, "Extend", "Extend strokes in straight lines"},
    {GP_FILL_EMODE_RADIUS, "RADIUS", 0, "Radius", "Connect endpoints that are close together"},
    {0, nullptr, 0, nullptr, nullptr}};

static EnumPropertyItem rna_enum_gpencil_fill_layers_modes_items[] = {
    {GP_FILL_GPLMODE_VISIBLE, "VISIBLE", 0, "Visible", "Visible layers"},
    {GP_FILL_GPLMODE_ACTIVE, "ACTIVE", 0, "Active", "Only active layer"},
    {GP_FILL_GPLMODE_ABOVE, "ABOVE", 0, "Layer Above", "Layer above active"},
    {GP_FILL_GPLMODE_BELOW, "BELOW", 0, "Layer Below", "Layer below active"},
    {GP_FILL_GPLMODE_ALL_ABOVE, "ALL_ABOVE", 0, "All Above", "All layers above active"},
    {GP_FILL_GPLMODE_ALL_BELOW, "ALL_BELOW", 0, "All Below", "All layers below active"},
    {0, nullptr, 0, nullptr, nullptr}};

static EnumPropertyItem rna_enum_gpencil_fill_direction_items[] = {
    {0, "NORMAL", ICON_ADD, "Normal", "Fill internal area"},
    {BRUSH_DIR_IN, "INVERT", ICON_REMOVE, "Inverted", "Fill inverted area"},
    {0, nullptr, 0, nullptr, nullptr},
};

static EnumPropertyItem rna_enum_gpencil_fill_solver_items[] = {
    {GP_FILL_SOLVER_DELAUNAY, "DELAUNAY", 0, "Delaunay", "Use the exact geometry to create fills"},
    {GP_FILL_SOLVER_PIXEL, "PIXEL", 0, "Pixel", "Use pixel based flooding to create fills"},
    {0, nullptr, 0, nullptr, nullptr}};

static EnumPropertyItem rna_enum_gpencil_brush_modes_items[] = {
    {GP_BRUSH_MODE_ACTIVE, "ACTIVE", 0, "Active", "Use current mode"},
    {GP_BRUSH_MODE_MATERIAL, "MATERIAL", 0, "Material", "Use always material mode"},
    {GP_BRUSH_MODE_VERTEXCOLOR, "VERTEXCOLOR", 0, "Vertex Color", "Use always Vertex Color mode"},
    {0, nullptr, 0, nullptr, nullptr}};

#endif

}  // namespace blender
#ifdef RNA_RUNTIME

#  include "DNA_material_types.h"

#  include "RNA_access.hh"

#  include "BKE_brush.hh"
#  include "BKE_colorband.hh"
#  include "BKE_context.hh"
#  include "BKE_grease_pencil.hh"
#  include "BKE_icons.hh"
#  include "BKE_layer.hh"
#  include "BKE_material.hh"
#  include "BKE_paint.hh"
#  include "BKE_paint_types.hh"
#  include "BKE_preview_image.hh"

#  include "WM_api.hh"

#  define GPENCIL_USE_VERTEX_COLOR(toolsettings) \
    (((toolsettings)->gp_paint->mode == GPPAINT_FLAG_USE_VERTEXCOLOR))

namespace blender {

static bool rna_TextureCapabilities_has_random_texture_angle_get(PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);
  return ELEM(mtex->brush_map_mode, MTEX_MAP_MODE_VIEW, MTEX_MAP_MODE_AREA, MTEX_MAP_MODE_RANDOM);
}

static bool rna_TextureCapabilities_has_texture_angle_get(PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);
  return mtex->brush_map_mode != MTEX_MAP_MODE_3D;
}

static bool rna_TextureCapabilities_has_texture_angle_source_get(PointerRNA *ptr)
{
  MTex *mtex = static_cast<MTex *>(ptr->data);
  return ELEM(mtex->brush_map_mode, MTEX_MAP_MODE_VIEW, MTEX_MAP_MODE_AREA, MTEX_MAP_MODE_RANDOM);
}

static bool rna_BrushCapabilities_has_overlay_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return ELEM(
      br->mtex.brush_map_mode, MTEX_MAP_MODE_VIEW, MTEX_MAP_MODE_TILED, MTEX_MAP_MODE_STENCIL);
}

static bool rna_BrushCapabilities_has_random_texture_angle_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return !(br->stroke_method == BRUSH_STROKE_ANCHORED);
}

static bool rna_BrushCapabilities_has_smooth_stroke_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return (!(ELEM(br->stroke_method,
                 BRUSH_STROKE_ANCHORED,
                 BRUSH_STROKE_DRAG_DOT,
                 BRUSH_STROKE_LINE,
                 BRUSH_STROKE_CURVE)));
}

static bool rna_BrushCapabilities_has_spacing_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return (!(br->stroke_method == BRUSH_STROKE_ANCHORED));
}

static bool rna_BrushCapabilitiesSculpt_has_accumulate_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_accumulate(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_topology_rake_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_topology_rake(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_auto_smooth_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_auto_smooth(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_tip_roundness_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_tip_roundness(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_hardness_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_hardness(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_height_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_height(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_plane_height_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_plane_height(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_plane_depth_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_plane_depth(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_jitter_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_jitter(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_normal_weight_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_normal_weight(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_rake_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_rake(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_rake_factor_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_rake_factor(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_persistence_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_persistence(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_pinch_factor_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_pinch_factor(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_plane_offset_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_plane_offset(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_random_texture_angle_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_random_texture_angle(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_sculpt_plane_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_sculpt_plane(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_color_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_color(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_secondary_color_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_secondary_cursor_color(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_smooth_stroke_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_smooth_stroke(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_space_attenuation_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_space_attenuation(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_strength_pressure_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_strength_pressure(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_size_pressure_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_size_pressure(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_auto_smooth_pressure_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_auto_smooth_pressure(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_normal_radius_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_normal_radius(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_hardness_pressure_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_hardness_pressure(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_direction_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_inverted_direction(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_gravity_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_gravity(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_tilt_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_tilt(*br);
}

static bool rna_BrushCapabilitiesSculpt_has_dyntopo_get(PointerRNA *ptr)
{
  const Brush *br = static_cast<const Brush *>(ptr->data);
  return bke::brush::supports_dyntopo(*br);
}

static bool rna_BrushCapabilitiesImagePaint_has_accumulate_get(PointerRNA *ptr)
{
  /* only support for draw brush */
  Brush *br = static_cast<Brush *>(ptr->data);

  return (ELEM(br->stroke_method,
               BRUSH_STROKE_AIRBRUSH,
               BRUSH_STROKE_DRAG_DOT,
               BRUSH_STROKE_ANCHORED) ||
          (br->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_SOFTEN) ||
          (br->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_SMEAR) ||
          (br->image_brush_type == IMAGE_PAINT_BRUSH_TYPE_FILL) ||
          (br->mtex.tex && !ELEM(br->mtex.brush_map_mode,
                                 MTEX_MAP_MODE_TILED,
                                 MTEX_MAP_MODE_STENCIL,
                                 MTEX_MAP_MODE_3D))) ?
             false :
             true;
}

static bool rna_BrushCapabilitiesImagePaint_has_radius_get(PointerRNA *ptr)
{
  /* only support for draw brush */
  Brush *br = static_cast<Brush *>(ptr->data);

  return (br->image_brush_type != IMAGE_PAINT_BRUSH_TYPE_FILL);
}

static bool rna_BrushCapabilitiesImagePaint_has_space_attenuation_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return (ELEM(br->stroke_method, BRUSH_STROKE_SPACE, BRUSH_STROKE_LINE, BRUSH_STROKE_CURVE)) &&
         br->image_brush_type != IMAGE_PAINT_BRUSH_TYPE_FILL;
}

static bool rna_BrushCapabilitiesImagePaint_has_color_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return ELEM(br->image_brush_type, IMAGE_PAINT_BRUSH_TYPE_DRAW, IMAGE_PAINT_BRUSH_TYPE_FILL);
}

static bool rna_BrushCapabilitiesVertexPaint_has_color_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return ELEM(br->vertex_brush_type, VPAINT_BRUSH_TYPE_DRAW);
}

static bool rna_BrushCapabilitiesWeightPaint_has_weight_get(PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  return ELEM(br->weight_brush_type, WPAINT_BRUSH_TYPE_DRAW);
}

static PointerRNA rna_Sculpt_brush_capabilities_get(PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id == ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BrushCapabilitiesSculpt, ptr->data);
}

static PointerRNA rna_Imapaint_brush_capabilities_get(PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id == ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BrushCapabilitiesImagePaint, ptr->data);
}

static PointerRNA rna_Vertexpaint_brush_capabilities_get(PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id == ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BrushCapabilitiesVertexPaint, ptr->data);
}

static PointerRNA rna_Weightpaint_brush_capabilities_get(PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id == ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BrushCapabilitiesWeightPaint, ptr->data);
}

static PointerRNA rna_Brush_capabilities_get(PointerRNA *ptr)
{
  BLI_assert(ptr->owner_id == ptr->data);
  return RNA_pointer_create_with_parent(*ptr, RNA_BrushCapabilities, ptr->data);
}

static void rna_Brush_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  BKE_brush_tag_unsaved_changes(br);
  WM_main_add_notifier(NC_BRUSH | NA_EDITED, br);
  // WM_main_add_notifier(NC_SPACE | ND_SPACE_VIEW3D, nullptr);
}

static void rna_Brush_curves_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bke::brush::curves_ensure(*static_cast<Brush *>(ptr->data));
  rna_Brush_update(bmain, scene, ptr);
}

static void rna_Brush_color_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  rna_Brush_update(bmain, scene, ptr);
  BKE_brush_color_sync_legacy(br);
}

static void rna_Brush_material_update(bContext * /*C*/, PointerRNA *ptr)
{
  Brush *br = static_cast<Brush *>(ptr->data);
  BKE_brush_tag_unsaved_changes(br);
  /* number of material users changed */
  WM_main_add_notifier(NC_SPACE | ND_SPACE_PROPERTIES, nullptr);
}

static void rna_Brush_main_tex_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  Brush *br = static_cast<Brush *>(ptr->data);
  bke::paint::invalidate_overlay_tex(*scene, br->mtex.tex);
  rna_Brush_update(bmain, scene, ptr);
}

static void rna_Brush_secondary_tex_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  Brush *br = static_cast<Brush *>(ptr->data);
  bke::paint::invalidate_overlay_tex(*scene, br->mask_mtex.tex);
  rna_Brush_update(bmain, scene, ptr);
}

static void rna_BrushTipSettings_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Brush *br = reinterpret_cast<Brush *>(ptr->owner_id);
  BKE_brush_tag_unsaved_changes(br);
  WM_main_add_notifier(NC_BRUSH | NA_EDITED, br);
}

static void rna_BrushTipSettings_angle_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Brush *br = reinterpret_cast<Brush *>(ptr->owner_id);
  if (br->mtex.tex && br->mtex.brush_map_mode != MTEX_MAP_MODE_STENCIL) {
    bke::paint::invalidate_overlay_tex(*scene, br->mtex.tex);
  }
  if (br->mask_mtex.tex && br->mask_mtex.brush_map_mode != MTEX_MAP_MODE_STENCIL) {
    bke::paint::invalidate_overlay_tex(*scene, br->mask_mtex.tex);
  }
  rna_BrushTipSettings_update(bmain, scene, ptr);
}

static void rna_Brush_size_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  bke::paint::invalidate_overlay_all(*scene);
  rna_Brush_update(bmain, scene, ptr);
}

static void rna_Brush_stroke_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  WM_main_add_notifier(NC_SCENE | ND_TOOLSETTINGS, scene);
  rna_Brush_update(bmain, scene, ptr);
}

static void rna_Brush_set_size(PointerRNA *ptr, int value)
{
  Brush *brush = static_cast<Brush *>(ptr->data);

  /* scale unprojected size so it stays consistent with brush size */
  BKE_brush_scale_unprojected_size(&brush->unprojected_size, value, brush->size);
  brush->size = value;
}

static void rna_Brush_use_gradient_set(PointerRNA *ptr, int value)
{
  Brush *br = static_cast<Brush *>(ptr->data);

  if (value & BRUSH_USE_GRADIENT) {
    br->flag |= BRUSH_USE_GRADIENT;
  }
  else {
    br->flag &= ~BRUSH_USE_GRADIENT;
  }

  if ((br->flag & BRUSH_USE_GRADIENT) && br->gradient == nullptr) {
    br->gradient = BKE_colorband_add(true);
  }
}

static void rna_Brush_set_unprojected_size(PointerRNA *ptr, float value)
{
  Brush *brush = static_cast<Brush *>(ptr->data);

  /* scale brush size so it stays consistent with unprojected_size */
  BKE_brush_scale_size(&brush->size, value, brush->unprojected_size);
  brush->unprojected_size = value;
}

static const EnumPropertyItem *rna_Brush_direction_itemf(bContext *C,
                                                         PointerRNA *ptr,
                                                         PropertyRNA * /*prop*/,
                                                         bool * /*r_free*/)
{
  if (C == nullptr) {
    return rna_enum_dummy_DEFAULT_items;
  }

  PaintMode mode = BKE_paintmode_get_active_from_context(C);

  /* sculpt mode */
  static const EnumPropertyItem prop_smooth_direction_items[] = {
      {0,
       "SMOOTH",
       ICON_ADD,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Smooth"),
       N_("Smooth the surface")},
      {BRUSH_DIR_IN,
       "ENHANCE_DETAILS",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Enhance Details"),
       N_("Enhance the surface detail")},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_pinch_magnify_items[] = {
      {BRUSH_DIR_IN,
       "MAGNIFY",
       ICON_ADD,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Magnify"),
       N_("Subtract effect of brush")},
      {0,
       "PINCH",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Pinch"),
       N_("Add effect of brush")},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_inflate_deflate_items[] = {
      {0,
       "INFLATE",
       ICON_ADD,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Inflate"),
       N_("Add effect of brush")},
      {BRUSH_DIR_IN,
       "DEFLATE",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Deflate"),
       N_("Subtract effect of brush")},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* texture paint mode */
  static const EnumPropertyItem prop_soften_sharpen_items[] = {
      {BRUSH_DIR_IN,
       "SHARPEN",
       ICON_ADD,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Sharpen"),
       N_("Sharpen effect of brush")},
      {0,
       "SOFTEN",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Soften"),
       N_("Blur effect of brush")},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* gpencil sculpt */
  static const EnumPropertyItem prop_pinch_items[] = {
      {0, "ADD", ICON_ADD, CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Pinch"), N_("Add effect of brush")},
      {BRUSH_DIR_IN,
       "SUBTRACT",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Inflate"),
       N_("Subtract effect of brush")},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem prop_twist_items[] = {
      {0,
       "ADD",
       ICON_ADD,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Counter-Clockwise"),
       N_("Add effect of brush")},
      {BRUSH_DIR_IN,
       "SUBTRACT",
       ICON_REMOVE,
       CTX_N_(BLT_I18NCONTEXT_ID_BRUSH, "Clockwise"),
       N_("Subtract effect of brush")},
      {0, nullptr, 0, nullptr, nullptr},
  };

  Brush *me = static_cast<Brush *>(ptr->data);

  switch (mode) {
    case PaintMode::Sculpt:
      switch (me->sculpt_brush_type) {
        case SCULPT_BRUSH_TYPE_DRAW:
        case SCULPT_BRUSH_TYPE_DRAW_SHARP:
        case SCULPT_BRUSH_TYPE_CREASE:
        case SCULPT_BRUSH_TYPE_BLOB:
        case SCULPT_BRUSH_TYPE_LAYER:
        case SCULPT_BRUSH_TYPE_CLAY:
        case SCULPT_BRUSH_TYPE_CLAY_STRIPS:
        case SCULPT_BRUSH_TYPE_CLAY_THUMB:
        case SCULPT_BRUSH_TYPE_PLANE:
        case SCULPT_BRUSH_TYPE_SCENE_PROJECT:
          return prop_direction_items;
        case SCULPT_BRUSH_TYPE_SMOOTH:
          return prop_smooth_direction_items;
        case SCULPT_BRUSH_TYPE_MASK:
          switch (BrushMaskTool(me->mask_tool)) {
            case BRUSH_MASK_DRAW:
              return prop_direction_items;

            case BRUSH_MASK_SMOOTH:
              return rna_enum_dummy_DEFAULT_items;

            default:
              return rna_enum_dummy_DEFAULT_items;
          }

        case SCULPT_BRUSH_TYPE_PINCH:
          return prop_pinch_magnify_items;

        case SCULPT_BRUSH_TYPE_INFLATE:
          return prop_inflate_deflate_items;

        default:
          return rna_enum_dummy_DEFAULT_items;
      }

    case PaintMode::Texture2D:
    case PaintMode::Texture3D:
      switch (me->image_brush_type) {
        case IMAGE_PAINT_BRUSH_TYPE_SOFTEN:
          return prop_soften_sharpen_items;

        default:
          return rna_enum_dummy_DEFAULT_items;
      }
    case PaintMode::SculptCurves:
      switch (me->curves_sculpt_brush_type) {
        case CURVES_SCULPT_BRUSH_TYPE_GROW_SHRINK:
        case CURVES_SCULPT_BRUSH_TYPE_SELECTION_PAINT:
        case CURVES_SCULPT_BRUSH_TYPE_PINCH:
          return prop_direction_items;
        default:
          return rna_enum_dummy_DEFAULT_items;
      }
    case PaintMode::SculptGPencil:
      switch (me->gpencil_sculpt_brush_type) {
        case GPSCULPT_BRUSH_TYPE_THICKNESS:
        case GPSCULPT_BRUSH_TYPE_STRENGTH:
          return prop_direction_items;
        case GPSCULPT_BRUSH_TYPE_TWIST:
          return prop_twist_items;
        case GPSCULPT_BRUSH_TYPE_PINCH:
          return prop_pinch_items;
        default:
          return rna_enum_dummy_DEFAULT_items;
      }
    case PaintMode::WeightGPencil:
      switch (me->gpencil_weight_brush_type) {
        case GPWEIGHT_BRUSH_TYPE_DRAW:
          return prop_direction_items;
        default:
          return rna_enum_dummy_DEFAULT_items;
      }
    default:
      return rna_enum_dummy_DEFAULT_items;
  }
}

static const EnumPropertyItem *rna_Brush_stroke_itemf(bContext *C,
                                                      PointerRNA * /*ptr*/,
                                                      PropertyRNA * /*prop*/,
                                                      bool * /*r_free*/)
{
  PaintMode mode = (C) ? BKE_paintmode_get_active_from_context(C) : PaintMode::Invalid;

  static const EnumPropertyItem brush_stroke_method_items[] = {
      {BRUSH_STROKE_DOTS, "DOTS", 0, "Dots", "Apply paint on each mouse move step"},
      {BRUSH_STROKE_SPACE,
       "SPACE",
       0,
       "Space",
       "Limit brush application to the distance specified by spacing"},
      {BRUSH_STROKE_AIRBRUSH,
       "AIRBRUSH",
       0,
       "Airbrush",
       "Keep applying paint effect while holding mouse (spray)"},
      {BRUSH_STROKE_LINE,
       "LINE",
       0,
       "Line",
       "Draw a line with dabs separated according to spacing"},
      {BRUSH_STROKE_CURVE,
       "CURVE",
       0,
       "Curve",
       "Define the stroke curve with a Bézier curve. Dabs are separated according to spacing."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  switch (mode) {
    case PaintMode::Sculpt:
    case PaintMode::Texture2D:
    case PaintMode::Texture3D:
      return sculpt_stroke_method_items;

    default:
      return brush_stroke_method_items;
  }
}

/* Grease Pencil Drawing Brushes Settings */
static std::optional<std::string> rna_BrushGpencilSettings_path(const PointerRNA * /*ptr*/)
{
  return "gpencil_settings";
}

static void rna_BrushGpencilSettings_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Brush *br = reinterpret_cast<Brush *>(ptr->owner_id);
  /* Synchronize the general randomization flag with the brush color jitter flag */
  if (br->gpencil_settings->flag & GP_BRUSH_GROUP_RANDOM) {
    br->flag2 |= BRUSH_JITTER_COLOR;
  }
  else {
    br->flag2 &= ~BRUSH_JITTER_COLOR;
  }
  BKE_brush_tag_unsaved_changes(br);
}

static void rna_BrushGpencilSettings_use_material_pin_update(bContext *C, PointerRNA *ptr)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);
  Brush *brush = reinterpret_cast<Brush *>(ptr->owner_id);

  if (brush->gpencil_settings->flag & GP_BRUSH_MATERIAL_PINNED) {
    Material *material = BKE_object_material_get(ob, ob->actcol);
    BKE_grease_pencil_brush_material_set(brush, material);
  }
  else {
    BKE_grease_pencil_brush_material_set(brush, nullptr);
  }

  rna_BrushGpencilSettings_update(CTX_data_main(C), CTX_data_scene(C), ptr);
  /* number of material users changed */
  WM_event_add_notifier(C, NC_SPACE | ND_SPACE_PROPERTIES, nullptr);
}

static bool rna_BrushGpencilSettings_material_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  Material *ma = static_cast<Material *>(value.data);

  /* GP materials only */
  return (ma->gp_style != nullptr);
}

static bool rna_GPencilBrush_pin_mode_get(PointerRNA *ptr)
{
  Brush *brush = reinterpret_cast<Brush *>(ptr->owner_id);
  if ((brush != nullptr) && (brush->gpencil_settings != nullptr)) {
    return (brush->gpencil_settings->brush_draw_mode != GP_BRUSH_MODE_ACTIVE);
  }
  return false;
}

static void rna_GPencilBrush_pin_mode_set(PointerRNA * /*ptr*/, bool /*value*/)
{
  /* All data is set in update. Keep this function only to avoid RNA compilation errors. */
}

static void rna_GPencilBrush_pin_mode_update(bContext *C, PointerRNA *ptr)
{
  Brush *brush = reinterpret_cast<Brush *>(ptr->owner_id);
  if ((brush != nullptr) && (brush->gpencil_settings != nullptr)) {
    if (brush->gpencil_settings->brush_draw_mode != GP_BRUSH_MODE_ACTIVE) {
      /* If not active, means that must be set to off. */
      brush->gpencil_settings->brush_draw_mode = GP_BRUSH_MODE_ACTIVE;
    }
    else {
      ToolSettings *ts = CTX_data_tool_settings(C);
      brush->gpencil_settings->brush_draw_mode = GPENCIL_USE_VERTEX_COLOR(ts) ?
                                                     GP_BRUSH_MODE_VERTEXCOLOR :
                                                     GP_BRUSH_MODE_MATERIAL;
    }
  }
  rna_BrushGpencilSettings_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

static void rna_BrushCurvesSculptSettings_update(Main * /*bmain*/,
                                                 Scene * /*scene*/,
                                                 PointerRNA *ptr)
{
  Brush *br = reinterpret_cast<Brush *>(ptr->owner_id);
  BKE_brush_tag_unsaved_changes(br);
}

static const EnumPropertyItem *rna_BrushTextureSlot_map_mode_itemf(bContext *C,
                                                                   PointerRNA * /*ptr*/,
                                                                   PropertyRNA * /*prop*/,
                                                                   bool * /*r_free*/)
{
  static const EnumPropertyItem rna_enum_brush_texture_slot_map_texture_mode_items[] = {
      {MTEX_MAP_MODE_VIEW, "VIEW_PLANE", 0, "View Plane", ""},
      {MTEX_MAP_MODE_TILED, "TILED", 0, "Tiled", ""},
      {MTEX_MAP_MODE_3D, "3D", 0, "3D", ""},
      {MTEX_MAP_MODE_RANDOM, "RANDOM", 0, "Random", ""},
      {MTEX_MAP_MODE_STENCIL, "STENCIL", 0, "Stencil", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  if (C == nullptr) {
    return rna_enum_brush_texture_slot_map_all_mode_items;
  }

#  define rna_enum_brush_texture_slot_map_sculpt_mode_items \
    rna_enum_brush_texture_slot_map_all_mode_items;

  const PaintMode mode = BKE_paintmode_get_active_from_context(C);
  if (mode == PaintMode::Sculpt) {
    return rna_enum_brush_texture_slot_map_sculpt_mode_items;
  }
  return rna_enum_brush_texture_slot_map_texture_mode_items;

#  undef rna_enum_brush_texture_slot_map_sculpt_mode_items
}

static std::optional<std::string> rna_BrushCurvesSculptSettings_path(const PointerRNA * /*ptr*/)
{
  return "curves_sculpt_settings";
}

}  // namespace blender

#else

namespace blender {

static void rna_def_brush_texture_slot(BlenderRNA *brna)
{
  rna::StructBuilder srna;

  static const EnumPropertyItem prop_mask_paint_map_mode_items[] = {
      {MTEX_MAP_MODE_VIEW, "VIEW_PLANE", 0, "View Plane", ""},
      {MTEX_MAP_MODE_TILED, "TILED", 0, "Tiled", ""},
      {MTEX_MAP_MODE_RANDOM, "RANDOM", 0, "Random", ""},
      {MTEX_MAP_MODE_STENCIL, "STENCIL", 0, "Stencil", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

#  define TEXTURE_CAPABILITY(prop_name_, ui_name_, deprecated_msg_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_TextureCapabilities_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr) \
        .deprecated(deprecated_msg_, 504, 600)

  srna = rna::add_struct(brna, "BrushTextureSlot", "TextureSlot");
  srna.sdna("MTex")
      .label("Brush Texture Slot")
      .description("Texture slot for textures in a Brush data-block");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("rot_legacy")
      .range(0, M_PI * 2)
      .label("Angle")
      .description("Brush texture rotation")
      .context_update()
      .update("rna_TextureSlot_update")
      .deprecated("Deprecated, use brush.tip_settings.angle", 504, 600);

  srna.add_float("stencil_angle", PROP_ANGLE)
      .sdna("stencil_angle")
      .range(0, M_PI * 2)
      .label("Stencil Rotation")
      .description("Rotation of the stencil texture")
      .context_update()
      .update("rna_TextureSlot_update");

  srna.add_enum("map_mode")
      .sdna("brush_map_mode")
      .items(rna_enum_brush_texture_slot_map_all_mode_items)
      .funcs(nullptr, nullptr, "rna_BrushTextureSlot_map_mode_itemf")
      .label("Mode")
      .context_update()
      .update("rna_TextureSlot_update");

  srna.add_enum("mask_map_mode")
      .sdna("brush_map_mode")
      .items(prop_mask_paint_map_mode_items)
      .label("Mode")
      .context_update()
      .update("rna_TextureSlot_update");

  srna.add_bool("use_rake")
      .sdna("brush_angle_mode_legacy", MTEX_ANGLE_RAKE)
      .label("Rake")
      .context_update()
      .update("rna_TextureSlot_update")
      .deprecated("Deprecated, use brush.tip_settings.use_rake", 504, 600);

  srna.add_bool("use_random")
      .sdna("brush_angle_mode_legacy", MTEX_ANGLE_RANDOM)
      .label("Random")
      .context_update()
      .update("rna_TextureSlot_update")
      .deprecated("Deprecated, use brush.tip_settings.use_random", 504, 600);

  srna.add_float("random_angle", PROP_ANGLE)
      .sdna("random_angle_legacy")
      .range(0, M_PI * 2)
      .label("Random Angle")
      .description("Brush texture random angle")
      .context_update()
      .update("rna_TextureSlot_update")
      .deprecated("Deprecated, use brush.tip_settings.random_angle", 504, 600);

  TEXTURE_CAPABILITY(has_texture_angle_source,
                     "Has Texture Angle Source",
                     "Deprecated, use brush.tip_settings.use_rake instead. For Sculpt mode, check "
                     "brush.sculpt_capabilities.has_rake");
  TEXTURE_CAPABILITY(
      has_random_texture_angle,
      "Has Random Texture Angle",
      "Deprecated, use brush.tip_settings.use_random instead. For Sculpt mode, check "
      "brush.sculpt_capabilities.has_rake");
  TEXTURE_CAPABILITY(has_texture_angle,
                     "Has Texture Angle Source",
                     "Deprecated, use brush.tip_settings.angle instead.");

#  undef TEXTURE_CAPABILITY
}

static void rna_def_brush_tip_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushTipSettings");
  srna.sdna("BrushTipSettings")
      .label("Brush Tip Settings")
      .description("Settings for the brush tip orientation");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .range(0, M_PI * 2)
      .label("Angle")
      .description("Base rotation of the brush tip around its center")
      .update("rna_BrushTipSettings_angle_update");

  srna.add_bool("use_rake")
      .sdna("flags", BRUSH_TIP_RAKE)
      .label("Rake")
      .description("Rotate the brush tip to follow the direction of the stroke")
      .update("rna_BrushTipSettings_update");

  srna.add_bool("use_random")
      .sdna("flags", BRUSH_TIP_RANDOM_ANGLE)
      .label("Random")
      .description("Randomly rotate the brush tip while painting")
      .update("rna_BrushTipSettings_update");

  srna.add_float("random_angle", PROP_ANGLE)
      .sdna("random_angle")
      .range(0, M_PI * 2)
      .label("Random Angle")
      .description("Range of the random rotation applied to the brush tip")
      .update("rna_BrushTipSettings_update");
}

static void rna_def_sculpt_capabilities(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushCapabilitiesSculpt");
  srna.sdna("Brush")
      .nested(brna, "Brush")
      .label("Sculpt Capabilities")
      .description(
          "Read-only indications of which brush operations "
          "are supported by the current sculpt tool");

#  define SCULPT_BRUSH_CAPABILITY(prop_name_, ui_name_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_BrushCapabilitiesSculpt_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr)

  SCULPT_BRUSH_CAPABILITY(has_accumulate, "Has Accumulate");
  SCULPT_BRUSH_CAPABILITY(has_auto_smooth, "Has Auto Smooth");
  SCULPT_BRUSH_CAPABILITY(has_normal_radius, "Has Normal Radius");
  SCULPT_BRUSH_CAPABILITY(has_hardness, "Has Hardness");
  SCULPT_BRUSH_CAPABILITY(has_tip_roundness, "Has Tip Roundness");
  SCULPT_BRUSH_CAPABILITY(has_topology_rake, "Has Topology Rake");
  SCULPT_BRUSH_CAPABILITY(has_height, "Has Height");
  SCULPT_BRUSH_CAPABILITY(has_plane_depth, "Has Plane Depth");
  SCULPT_BRUSH_CAPABILITY(has_plane_height, "Has Plane Height");
  SCULPT_BRUSH_CAPABILITY(has_jitter, "Has Jitter");
  SCULPT_BRUSH_CAPABILITY(has_normal_weight, "Has Crease/Pinch Factor");
  SCULPT_BRUSH_CAPABILITY(has_rake, "Has Rake");
  SCULPT_BRUSH_CAPABILITY(has_rake_factor, "Has Rake Factor");
  SCULPT_BRUSH_CAPABILITY(has_persistence, "Has Persistence");
  SCULPT_BRUSH_CAPABILITY(has_pinch_factor, "Has Pinch Factor");
  SCULPT_BRUSH_CAPABILITY(has_plane_offset, "Has Plane Offset");
  SCULPT_BRUSH_CAPABILITY(has_random_texture_angle, "Has Random Texture Angle");
  SCULPT_BRUSH_CAPABILITY(has_sculpt_plane, "Has Sculpt Plane");
  SCULPT_BRUSH_CAPABILITY(has_color, "Has Color");
  SCULPT_BRUSH_CAPABILITY(has_secondary_color, "Has Secondary Color");
  SCULPT_BRUSH_CAPABILITY(has_smooth_stroke, "Has Smooth Stroke");
  SCULPT_BRUSH_CAPABILITY(has_space_attenuation, "Has Space Attenuation");
  SCULPT_BRUSH_CAPABILITY(has_strength_pressure, "Has Strength Pressure");
  SCULPT_BRUSH_CAPABILITY(has_size_pressure, "Has Size Pressure");
  SCULPT_BRUSH_CAPABILITY(has_auto_smooth_pressure, "Has Auto-Smooth Pressure");
  SCULPT_BRUSH_CAPABILITY(has_hardness_pressure, "Has Hardness Pressure");
  SCULPT_BRUSH_CAPABILITY(has_direction, "Has Direction");
  SCULPT_BRUSH_CAPABILITY(has_gravity, "Has Gravity");
  SCULPT_BRUSH_CAPABILITY(has_tilt, "Has Tilt");
  SCULPT_BRUSH_CAPABILITY(has_dyntopo, "Has Dyntopo");

#  undef SCULPT_CAPABILITY
}

static void rna_def_brush_capabilities(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushCapabilities");
  srna.sdna("Brush")
      .nested(brna, "Brush")
      .label("Brush Capabilities")
      .description("Read-only indications of supported operations");

#  define BRUSH_CAPABILITY(prop_name_, ui_name_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_BrushCapabilities_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr)

  BRUSH_CAPABILITY(has_overlay, "Has Overlay");
  BRUSH_CAPABILITY(has_random_texture_angle, "Has Random Texture Angle");
  BRUSH_CAPABILITY(has_spacing, "Has Spacing");
  BRUSH_CAPABILITY(has_smooth_stroke, "Has Smooth Stroke");

#  undef BRUSH_CAPABILITY
}

static void rna_def_image_paint_capabilities(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushCapabilitiesImagePaint");
  srna.sdna("Brush")
      .nested(brna, "Brush")
      .label("Image Paint Capabilities")
      .description("Read-only indications of supported operations");

#  define IMAPAINT_BRUSH_CAPABILITY(prop_name_, ui_name_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_BrushCapabilitiesImagePaint_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr)

  IMAPAINT_BRUSH_CAPABILITY(has_accumulate, "Has Accumulate");
  IMAPAINT_BRUSH_CAPABILITY(has_space_attenuation, "Has Space Attenuation");
  IMAPAINT_BRUSH_CAPABILITY(has_radius, "Has Radius");
  IMAPAINT_BRUSH_CAPABILITY(has_color, "Has Color");

#  undef IMAPAINT_BRUSH_CAPABILITY
}

static void rna_def_vertex_paint_capabilities(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushCapabilitiesVertexPaint");
  srna.sdna("Brush")
      .nested(brna, "Brush")
      .label("Vertex Paint Capabilities")
      .description("Read-only indications of supported operations");

#  define VPAINT_BRUSH_CAPABILITY(prop_name_, ui_name_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_BrushCapabilitiesVertexPaint_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr)

  VPAINT_BRUSH_CAPABILITY(has_color, "Has Color");

#  undef VPAINT_BRUSH_CAPABILITY
}

static void rna_def_weight_paint_capabilities(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BrushCapabilitiesWeightPaint");
  srna.sdna("Brush")
      .nested(brna, "Brush")
      .label("Weight Paint Capabilities")
      .description("Read-only indications of supported operations");

#  define WPAINT_BRUSH_CAPABILITY(prop_name_, ui_name_) \
    srna.add_bool(#prop_name_) \
        .editable(false) \
        .funcs("rna_BrushCapabilitiesWeightPaint_" #prop_name_ "_get", nullptr) \
        .label(ui_name_) \
        .description(nullptr)

  WPAINT_BRUSH_CAPABILITY(has_weight, "Has Weight");

#  undef WPAINT_BRUSH_CAPABILITY
}

static void rna_def_gpencil_options(BlenderRNA *brna)
{
  /* modes */
  static const EnumPropertyItem gppaint_mode_types_items[] = {
      {GPPAINT_MODE_STROKE,
       "STROKE",
       ICON_GP_DRAW_STROKE,
       "Stroke",
       "Painting affects only strokes, not fills"},
      {GPPAINT_MODE_FILL,
       "FILL",
       ICON_GP_DRAW_FILL,
       "Fill",
       "Painting affects only fills, not strokes"},
      {GPPAINT_MODE_BOTH,
       "BOTH",
       ICON_GP_DRAW_BOTH,
       "Both",
       "Painting affects both strokes and fills"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rna_enum_gpencil_brush_caps_types_items[] = {
      {GP_STROKE_CAP_ROUND, "ROUND", ICON_GP_CAPS_ROUND, "Round", ""},
      {GP_STROKE_CAP_FLAT, "FLAT", ICON_GP_CAPS_FLAT, "Flat", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem rna_enum_gpencil_brush_stroke_type_items[] = {
      {GP_BRUSH_USE_STROKE, "STROKE", ICON_GP_DRAW_STROKE, "Stroke", ""},
      {GP_BRUSH_USE_FILL, "FILL", ICON_GP_DRAW_FILL, "Fill", ""},
      {GP_BRUSH_USE_FILL | GP_BRUSH_USE_STROKE, "BOTH", ICON_GP_DRAW_BOTH, "Both", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BrushGpencilSettings");
  srna.sdna("BrushGpencilSettings")
      .path_func("rna_BrushGpencilSettings_path")
      .label("Grease Pencil Brush Settings")
      .description("Settings for Grease Pencil brush");

  /* Strength factor for new strokes */
  srna.add_float("pen_strength", PROP_FACTOR)
      .sdna("draw_strength")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Strength")
      .description("Color strength for new strokes (affect alpha factor of color)")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Jitter factor for new strokes */
  srna.add_float("pen_jitter", PROP_FACTOR)
      .sdna("draw_jitter")
      .range(0.0f, 100.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .label("Jitter")
      .description("Jitter factor of brush radius for new strokes")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Randomness factor for pressure */
  srna.add_float("random_pressure", PROP_FACTOR)
      .sdna("draw_random_press")
      .range(0.0f, 1.0f)
      .label("Pressure Randomness")
      .description("Randomness factor for pressure in new strokes")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Randomness factor for strength */
  srna.add_float("random_strength", PROP_FACTOR)
      .sdna("draw_random_strength")
      .range(0.0f, 1.0f)
      .label("Strength Randomness")
      .description("Randomness factor strength in new strokes")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Angle when brush is full size */
  srna.add_float("angle", PROP_ANGLE)
      .sdna("draw_angle")
      .range(-M_PI_2, M_PI_2)
      .label("Angle")
      .description(
          "Direction of the stroke at which brush gives maximal thickness "
          "(0" BLI_STR_UTF8_DEGREE_SIGN " for horizontal)")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Factor to change brush size depending of angle */
  srna.add_float("angle_factor", PROP_FACTOR)
      .sdna("draw_angle_factor")
      .range(0.0f, 1.0f)
      .label("Angle Factor")
      .description(
          "Reduce brush thickness by this factor when stroke is perpendicular to 'Angle' "
          "direction")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Smoothing factor for new strokes */
  srna.add_float("pen_smooth_factor")
      .sdna("draw_smoothfac")
      .range(0.0, 2.0)
      .soft_range(0.0, 1.0)
      .label("Smooth")
      .description(
          "Amount of smoothing to apply after finish newly created strokes, to reduce "
          "jitter/noise")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Iterations of the Smoothing factor */
  srna.add_int("pen_smooth_steps")
      .sdna("draw_smoothlvl")
      .range(0, 100)
      .label("Iterations")
      .description("Number of times to smooth newly created strokes")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Subdivision level for new strokes */
  srna.add_int("pen_subdivision_steps")
      .sdna("draw_subdivide")
      .range(0, 3)
      .label("Subdivision Steps")
      .description("Number of times to subdivide newly created strokes, for less jagged strokes")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Simplify factor */
  srna.add_float("simplify_factor")
      .sdna("simplify_f")
      .range(0, 100.0)
      .step(1.0f)
      .label("Simplify")
      .description("Factor of Simplify using adaptive algorithm")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_float("simplify_pixel_threshold", PROP_PIXEL)
      .sdna("simplify_px")
      .range(0, 10.0)
      .step(1.0f)
      .precision(1)
      .label("Simplify")
      .description(
          "Threshold in screen space used for the simplify algorithm. Points within this "
          "threshold "
          "are treated as if they were in a straight line.")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Curves for pressure */
  srna.add_pointer("curve_sensitivity")
      .sdna("curve_sensitivity")
      .struct_type("CurveMapping")
      .label("Curve Sensitivity")
      .description("Curve used for the sensitivity")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_strength")
      .sdna("curve_strength")
      .struct_type("CurveMapping")
      .label("Curve Strength")
      .description("Curve used for the strength")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_jitter")
      .sdna("curve_jitter")
      .struct_type("CurveMapping")
      .label("Curve Jitter")
      .description("Curve used for the jitter effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_pressure")
      .sdna("curve_rand_pressure")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_strength")
      .sdna("curve_rand_strength")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_uv")
      .sdna("curve_rand_uv")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_hue")
      .sdna("curve_rand_hue")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_saturation")
      .sdna("curve_rand_saturation")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_pointer("curve_random_value")
      .sdna("curve_rand_value")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Fill threshold for transparency. */
  srna.add_float("fill_threshold", PROP_FACTOR)
      .sdna("fill_threshold")
      .range(0.0f, 1.0f)
      .label("Threshold")
      .description("Threshold to consider color transparent for filling")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* fill factor size */
  srna.add_float("fill_factor")
      .sdna("fill_factor")
      .range(GPENCIL_MIN_FILL_FAC, GPENCIL_MAX_FILL_FAC)
      .label("Precision")
      .description("Factor for fill boundary accuracy, higher values are more accurate but slower")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* fill simplify steps */
  srna.add_int("fill_simplify_level")
      .sdna("fill_simplylvl")
      .range(0, 10)
      .label("Simplify")
      .description("Number of simplify steps (large values reduce fill accuracy)")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_float("uv_random", PROP_FACTOR)
      .sdna("uv_random")
      .range(0.0, 1.0)
      .label("UV Random")
      .description("Random factor for auto-generated UV rotation")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* gradient control */
  srna.add_float("hardness", PROP_FACTOR)
      .sdna("hardness")
      .range(0.001f, 1.0f)
      .default_value(1.0f)
      .label("Hardness")
      .description("Gradient from the center of Dot and Box strokes (set to 1 for a solid stroke)")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* gradient shape ratio */
  srna.add_float_array("aspect", 2, PROP_XYZ)
      .sdna("aspect_ratio")
      .range(0.01f, 1.0f)
      .default_value(1.0f)
      .label("Aspect")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_int("input_samples")
      .sdna("input_samples")
      .range(0, GP_MAX_INPUT_SAMPLES)
      .label("Input Samples")
      .description(
          "Generated intermediate points for very fast mouse movements (Set to 0 to disable)")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* active smooth factor while drawing */
  srna.add_float("active_smooth_factor", PROP_FACTOR)
      .sdna("active_smooth")
      .range(0.0f, 1.0f)
      .label("Active Smooth")
      .description("Amount of smoothing while drawing")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_float("eraser_strength_factor", PROP_PERCENTAGE)
      .sdna("era_strength_f")
      .range(0.0, 100.0)
      .precision(1)
      .label("Affect Stroke Strength")
      .description("Amount of erasing for strength")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_float("eraser_thickness_factor", PROP_PERCENTAGE)
      .sdna("era_thickness_f")
      .range(0.0, 100.0)
      .precision(1)
      .label("Affect Stroke Thickness")
      .description("Amount of erasing for thickness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Mode type. */
  srna.add_enum("vertex_mode")
      .sdna_bitflag("vertex_mode")
      .items(gppaint_mode_types_items)
      .label("Mode Type")
      .description("Defines how vertex color affect to the strokes")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Vertex Color mix factor. */
  srna.add_float("vertex_color_factor", PROP_FACTOR)
      .sdna("vertex_factor")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Vertex Color Factor")
      .description("Factor used to mix vertex color to get final color")
      .update("rna_BrushGpencilSettings_update");

  /* Hue randomness. */
  srna.add_float("random_hue_factor", PROP_FACTOR)
      .sdna("random_hue")
      .range(0.0f, 1.0f)
      .default_value(0.0f)
      .label("Hue")
      .description("Random factor to modify original hue")
      .animatable(false);

  /* Saturation randomness. */
  srna.add_float("random_saturation_factor", PROP_FACTOR)
      .sdna("random_saturation")
      .range(0.0f, 1.0f)
      .default_value(0.0f)
      .label("Saturation")
      .description("Random factor to modify original saturation")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Value randomness. */
  srna.add_float("random_value_factor", PROP_FACTOR)
      .sdna("random_value")
      .range(0.0f, 1.0f)
      .default_value(0.0f)
      .label("Value")
      .description("Random factor to modify original value")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Factor to extend stroke extremes in Fill brush. */
  srna.add_float("extend_stroke_factor")
      .sdna("fill_extend_fac")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0, 10.0f)
      .step(0.1)
      .precision(2)
      .default_value(0.0f)
      .label("Closure Size")
      .description("Strokes end extension for closing gaps, use zero to disable")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("fill_extend_mode")
      .sdna("fill_extend_mode")
      .items(rna_enum_gpencil_fill_extend_modes_items)
      .label("Closure Mode")
      .description("Types of stroke extensions used for closing gaps")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Number of pixels to dilate fill area. Negative values contract the filled area. */
  srna.add_int("dilate", PROP_PIXEL)
      .sdna("dilate_pixels")
      .range(-40, 40)
      .default_value(1)
      .label("Dilate/Contract")
      .description("Number of pixels to expand or contract fill area")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  /* Factor to determine outline external perimeter thickness. */
  srna.add_float("outline_thickness_factor", PROP_FACTOR)
      .sdna("outline_fac")
      .range(0.0f, 1.0f)
      .default_value(0.0f)
      .label("Thickness")
      .description("Thickness of the outline stroke relative to current brush thickness")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Threshold distance for converting curve types. */
  srna.add_float("conversion_threshold", PROP_DISTANCE)
      .sdna("conversion_threshold")
      .range(0.0f, FLT_MAX)
      .default_value(0.001f)
      .label("Threshold")
      .description("Threshold distance between points for conversion")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  /* Flags */
  srna.add_bool("use_pressure")
      .sdna("flag", GP_BRUSH_USE_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use tablet pressure")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_strength_pressure")
      .sdna("flag", GP_BRUSH_USE_STRENGTH_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure Strength")
      .description("Use tablet pressure for color strength")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_jitter_pressure")
      .sdna("flag", GP_BRUSH_USE_JITTER_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure Jitter")
      .description("Use tablet pressure for jitter")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_hue")
      .deprecated("Deprecated, use brush.use_stroke_random_hue", 503, 600)
      .sdna("flag2", GP_BRUSH_UNUSED_2)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_sat")
      .deprecated("Deprecated, use brush.use_stroke_random_sat", 503, 600)
      .sdna("flag2", GP_BRUSH_UNUSED_3)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_val")
      .deprecated("Deprecated, use brush.use_stroke_random_val", 503, 600)
      .sdna("flag2", GP_BRUSH_UNUSED_4)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_radius")
      .sdna("flag2", GP_BRUSH_USE_PRESS_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_strength")
      .sdna("flag2", GP_BRUSH_USE_STRENGTH_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_stroke_random_uv")
      .sdna("flag2", GP_BRUSH_USE_UV_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_hue")
      .deprecated("Deprecated, use brush.use_random_press_hue", 503, 600)
      .sdna("flag2", GP_BRUSH_UNUSED_5)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_sat")
      .deprecated("Deprecated, use brush.use_random_press_sat", 503, 600)
      .sdna("flag2", GP_BRUSH_UNUSED_6)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_val")
      .sdna("flag2", GP_BRUSH_UNUSED_7)
      .deprecated("Deprecated, use brush.use_random_press_val", 503, 600)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_radius")
      .sdna("flag2", GP_BRUSH_USE_PRESSURE_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_strength")
      .sdna("flag2", GP_BRUSH_USE_STRENGTH_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_random_press_uv")
      .sdna("flag2", GP_BRUSH_USE_UV_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_enum("stroke_type")
      .sdna_bitflag("flag2")
      .items(rna_enum_gpencil_brush_stroke_type_items)
      .label("Stroke Mode")
      .description("Mode to use when creating strokes")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_settings_stabilizer")
      .sdna("flag", GP_BRUSH_STABILIZE_MOUSE)
      .default_value(true)
      .label("Use Stabilizer")
      .description(
          "Draw lines with a delay to allow smooth strokes (press Shift key to "
          "override while drawing)")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_cyclic_stroke")
      .sdna("flag", GP_BRUSH_USE_CYCLIC_STROKE)
      .default_value(false)
      .icon(ICON_GP_CYCLIC_STROKE)
      .label("Cyclic")
      .description("Create a cyclic stroke")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("eraser_mode")
      .sdna("eraser_mode")
      .items(rna_enum_gpencil_brush_eraser_modes_items)
      .label("Mode")
      .description("Eraser Mode")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_update");

  srna.add_enum("caps_type")
      .sdna("caps_type")
      .items(rna_enum_gpencil_brush_caps_types_items)
      .label("Caps Type")
      .description("The shape of the start and end of the stroke")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("fill_draw_mode")
      .sdna("fill_draw_mode")
      .items(rna_enum_gpencil_fill_draw_modes_items)
      .label("Mode")
      .description("Mode to draw boundary limits")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("fill_layer_mode")
      .sdna("fill_layer_mode")
      .items(rna_enum_gpencil_fill_layers_modes_items)
      .label("Layer Mode")
      .description("Layers used as boundaries")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("fill_direction")
      .sdna("fill_direction")
      .items(rna_enum_gpencil_fill_direction_items)
      .label("Direction")
      .description("Direction of the fill")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("fill_solver")
      .sdna("fill_solver")
      .items(rna_enum_gpencil_fill_solver_items)
      .label("Fill Solver")
      .description("Method used for when filling")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_float("fill_gap_factor", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Gap Detection Factor")
      .description(
          "The sensitivity of the gap detection. Higher values results in more "
          "gaps detected and as such can create smaller fills")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("pin_draw_mode")
      .funcs("rna_GPencilBrush_pin_mode_get", "rna_GPencilBrush_pin_mode_set")
      .icon(ICON_UNPINNED, 1)
      .context_update()
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_GPencilBrush_pin_mode_update")
      .label("Pin Mode")
      .description("Pin the mode to the brush");

  srna.add_enum("brush_draw_mode")
      .sdna("brush_draw_mode")
      .items(rna_enum_gpencil_brush_modes_items)
      .label("Mode")
      .description("Preselected mode when using this brush")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_trim")
      .sdna("flag", GP_BRUSH_TRIM_STROKE)
      .default_value(false)
      .label("Trim Stroke Ends")
      .description("Trim intersecting stroke ends")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_settings_outline")
      .sdna("flag", GP_BRUSH_OUTLINE_STROKE)
      .default_value(false)
      .label("Outline")
      .description("Convert stroke to outline")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_edit_position")
      .sdna("sculpt_mode_flag", GP_SCULPT_FLAGMODE_APPLY_POSITION)
      .label("Affect Position")
      .description("The brush affects the position of the point")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_edit_strength")
      .sdna("sculpt_mode_flag", GP_SCULPT_FLAGMODE_APPLY_STRENGTH)
      .label("Affect Strength")
      .description("The brush affects the color strength of the point")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_edit_thickness")
      .sdna("sculpt_mode_flag", GP_SCULPT_FLAGMODE_APPLY_THICKNESS)
      .label("Affect Thickness")
      .description("The brush affects the thickness of the point")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_BrushGpencilSettings_update");

  srna.add_bool("use_edit_uv")
      .sdna("sculpt_mode_flag", GP_SCULPT_FLAGMODE_APPLY_UV)
      .label("Affect UV")
      .description("The brush affects the UV rotation of the point")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_BrushGpencilSettings_update");

  /* Material */
  srna.add_pointer("material")
      .struct_type("Material")
      .funcs(nullptr, nullptr, nullptr, "rna_BrushGpencilSettings_material_poll")
      .editable()
      .id_self_check()
      .context_update()
      .label("Material")
      .description("Material used for strokes drawn using this brush")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_Brush_material_update");

  /* Secondary Material */
  srna.add_pointer("material_alt")
      .struct_type("Material")
      .funcs(nullptr, nullptr, nullptr, "rna_BrushGpencilSettings_material_poll")
      .editable()
      .id_self_check()
      .context_update()
      .label("Material")
      .description("Material used for secondary uses for this brush")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_Brush_material_update");

  srna.add_bool("show_fill_boundary")
      .sdna("flag", GP_BRUSH_FILL_SHOW_HELPLINES)
      .default_value(true)
      .label("Show Lines")
      .description("Show help lines for filling to see boundaries")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("show_fill_extend")
      .sdna("flag", GP_BRUSH_FILL_SHOW_EXTENDLINES)
      .default_value(true)
      .label("Visual Aids")
      .description("Show help lines for stroke extension")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_collide_strokes")
      .sdna("flag", GP_BRUSH_FILL_STROKE_COLLIDE)
      .default_value(false)
      .label("Strokes Collision")
      .description("Check if extend lines collide with strokes")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("show_fill")
      .sdna_negative("flag", GP_BRUSH_FILL_HIDE)
      .label("Show Fill")
      .description("Show transparent lines to use as boundary for filling")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_auto_remove_fill_guides")
      .sdna("flag", GP_BRUSH_FILL_AUTO_REMOVE_FILL_GUIDES)
      .default_value(true)
      .label("Auto-Remove Fill Guides")
      .description("Automatically remove fill guide strokes after fill operation")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("fill_internal_gaps")
      .sdna("flag", GP_BRUSH_FILL_INTERNAL_GAPS)
      .default_value(false)
      .label("Internal Gaps")
      .description("Stop at internal gaps")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_enum("curve_type")
      .items(rna_enum_curves_type_items)
      .label("Curve Type")
      .description("Type of curves")
      .animatable(false)
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_fill_limit")
      .sdna("flag", GP_BRUSH_FILL_FIT_DISABLE)
      .default_value(true)
      .label("Limit to Viewport")
      .description("Fill only visible areas in viewport")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_settings_postprocess")
      .sdna("flag", GP_BRUSH_GROUP_SETTINGS)
      .label("Use Post-Process Settings")
      .description("Additional post processing options for new strokes")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_settings_random")
      .sdna("flag", GP_BRUSH_GROUP_RANDOM)
      .label("Random Settings")
      .description("Random brush settings")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_material_pin")
      .sdna("flag", GP_BRUSH_MATERIAL_PINNED)
      .context_update()
      .icon(ICON_UNPINNED, 1)
      .label("Pin Material")
      .description("Keep material assigned to brush")
      .animatable(false)
      .update(NC_GPENCIL | ND_DATA, "rna_BrushGpencilSettings_use_material_pin_update");

  srna.add_bool("show_lasso")
      .sdna_negative("flag", GP_BRUSH_DISSABLE_LASSO)
      .label("Show Lasso")
      .description("Display fill color while drawing the stroke")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_occlude_eraser")
      .sdna("flag", GP_BRUSH_OCCLUDE_ERASER)
      .label("Occlude Eraser")
      .description("Erase only strokes visible and not occluded")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_keep_caps_eraser")
      .sdna("flag", GP_BRUSH_ERASER_KEEP_CAPS)
      .label("Keep Caps")
      .description("Keep the caps as they are and don't flatten them when erasing")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");

  srna.add_bool("use_active_layer_only")
      .sdna("flag", GP_BRUSH_ACTIVE_LAYER_ONLY)
      .label("Active Layer")
      .description("Only edit the active layer of the object")
      .animatable(false)
      .update("rna_BrushGpencilSettings_update");
}

static void rna_def_curves_sculpt_options(BlenderRNA *brna)
{
  static const EnumPropertyItem density_mode_items[] = {
      {BRUSH_CURVES_SCULPT_DENSITY_MODE_AUTO,
       "AUTO",
       ICON_AUTO,
       "Auto",
       "Either add or remove curves depending on the minimum distance of the curves under the "
       "cursor"},
      {BRUSH_CURVES_SCULPT_DENSITY_MODE_ADD,
       "ADD",
       ICON_ADD,
       "Add",
       "Add new curves between existing curves, taking the minimum distance into account"},
      {BRUSH_CURVES_SCULPT_DENSITY_MODE_REMOVE,
       "REMOVE",
       ICON_REMOVE,
       "Remove",
       "Remove curves whose root points are too close"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BrushCurvesSculptSettings");
  srna.path_func("rna_BrushCurvesSculptSettings_path")
      .sdna("BrushCurvesSculptSettings")
      .label("Curves Sculpt Brush Settings");

  srna.add_int("add_amount")
      .range(1, INT32_MAX)
      .label("Count")
      .description("Number of curves added by the Add brush")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_int("points_per_curve")
      .range(2, INT32_MAX)
      .label("Points per Curve")
      .description("Number of control points in a newly added curve")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_bool("use_uniform_scale")
      .sdna("flag", BRUSH_CURVES_SCULPT_FLAG_SCALE_UNIFORM)
      .label("Scale Uniform")
      .description(
          "Grow or shrink curves by changing their size uniformly instead of "
          "using trimming or extrapolation")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_float("minimum_length", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .label("Minimum Length")
      .description("Avoid shrinking curves shorter than this length");

  srna.add_bool("use_length_interpolate")
      .sdna("flag", BRUSH_CURVES_SCULPT_FLAG_INTERPOLATE_LENGTH)
      .label("Interpolate Length")
      .description("Use length of the curves in close proximity")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_bool("use_radius_interpolate")
      .sdna("flag", BRUSH_CURVES_SCULPT_FLAG_INTERPOLATE_RADIUS)
      .default_value(true)
      .label("Interpolate Radius")
      .description("Use radius of the curves in close proximity")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_bool("use_point_count_interpolate")
      .sdna("flag", BRUSH_CURVES_SCULPT_FLAG_INTERPOLATE_POINT_COUNT)
      .label("Interpolate Point Count")
      .description("Use the number of points from the curves in close proximity")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_bool("use_shape_interpolate")
      .sdna("flag", BRUSH_CURVES_SCULPT_FLAG_INTERPOLATE_SHAPE)
      .label("Interpolate Shape")
      .description("Use shape of the curves in close proximity")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_float("curve_length", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .label("Curve Length")
      .description("Length of newly added curves when it is not interpolated from other curves")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_float("minimum_distance", PROP_DISTANCE)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0, 1000.0f)
      .step(0.001)
      .precision(2)
      .label("Minimum Distance")
      .description("Goal distance between curve roots for the Density brush")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_float("curve_radius", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .default_value(0.01f)
      .soft_range(0.0, 1000.0f)
      .step(0.001)
      .precision(2)
      .label("Curve Radius")
      .description("Radius of newly added curves when it is not interpolated from other curves")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_int("density_add_attempts")
      .range(0, INT32_MAX)
      .label("Density Add Attempts")
      .description("How many times the Density brush tries to add a new curve")
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_enum("density_mode")
      .items(density_mode_items)
      .label("Density Mode")
      .description("Determines whether the brush adds or removes curves")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update("rna_BrushCurvesSculptSettings_update");

  srna.add_pointer("curve_parameter_falloff")
      .struct_type("CurveMapping")
      .label("Curve Parameter Falloff")
      .description("Falloff that is applied from the tip to the root of each curve")
      .update("rna_BrushCurvesSculptSettings_update");
}

static void rna_def_brush(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_blend_items[] = {
      {IMB_BLEND_MIX, "MIX", 0, "Mix", "Use Mix blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_DARKEN, "DARKEN", 0, "Darken", "Use Darken blending mode while painting"},
      {IMB_BLEND_MUL, "MUL", 0, "Multiply", "Use Multiply blending mode while painting"},
      {IMB_BLEND_COLORBURN,
       "COLORBURN",
       0,
       "Color Burn",
       "Use Color Burn blending mode while painting"},
      {IMB_BLEND_LINEARBURN,
       "LINEARBURN",
       0,
       "Linear Burn",
       "Use Linear Burn blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_LIGHTEN, "LIGHTEN", 0, "Lighten", "Use Lighten blending mode while painting"},
      {IMB_BLEND_SCREEN, "SCREEN", 0, "Screen", "Use Screen blending mode while painting"},
      {IMB_BLEND_COLORDODGE,
       "COLORDODGE",
       0,
       "Color Dodge",
       "Use Color Dodge blending mode while painting"},
      {IMB_BLEND_ADD, "ADD", 0, "Add", "Use Add blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_OVERLAY, "OVERLAY", 0, "Overlay", "Use Overlay blending mode while painting"},
      {IMB_BLEND_SOFTLIGHT,
       "SOFTLIGHT",
       0,
       "Soft Light",
       "Use Soft Light blending mode while painting"},
      {IMB_BLEND_HARDLIGHT,
       "HARDLIGHT",
       0,
       "Hard Light",
       "Use Hard Light blending mode while painting"},
      {IMB_BLEND_VIVIDLIGHT,
       "VIVIDLIGHT",
       0,
       "Vivid Light",
       "Use Vivid Light blending mode while painting"},
      {IMB_BLEND_LINEARLIGHT,
       "LINEARLIGHT",
       0,
       "Linear Light",
       "Use Linear Light blending mode while painting"},
      {IMB_BLEND_PINLIGHT,
       "PINLIGHT",
       0,
       "Pin Light",
       "Use Pin Light blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_DIFFERENCE,
       "DIFFERENCE",
       0,
       "Difference",
       "Use Difference blending mode while painting"},
      {IMB_BLEND_EXCLUSION,
       "EXCLUSION",
       0,
       "Exclusion",
       "Use Exclusion blending mode while painting"},
      {IMB_BLEND_SUB, "SUB", 0, "Subtract", "Use Subtract blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_HUE, "HUE", 0, "Hue", "Use Hue blending mode while painting"},
      {IMB_BLEND_SATURATION,
       "SATURATION",
       0,
       "Saturation",
       "Use Saturation blending mode while painting"},
      {IMB_BLEND_COLOR, "COLOR", 0, "Color", "Use Color blending mode while painting"},
      {IMB_BLEND_LUMINOSITY, "LUMINOSITY", 0, "Value", "Use Value blending mode while painting"},
      RNA_ENUM_ITEM_SEPR,
      {IMB_BLEND_ERASE_ALPHA, "ERASE_ALPHA", 0, "Erase Alpha", "Erase alpha while painting"},
      {IMB_BLEND_ADD_ALPHA, "ADD_ALPHA", 0, "Add Alpha", "Add alpha while painting"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_sculpt_plane_items[] = {
      {SCULPT_DISP_DIR_AREA, "AREA", 0, "Area Plane", ""},
      {SCULPT_DISP_DIR_VIEW, "VIEW", 0, "View Plane", ""},
      {SCULPT_DISP_DIR_X, "X", 0, "X Plane", ""},
      {SCULPT_DISP_DIR_Y, "Y", 0, "Y Plane", ""},
      {SCULPT_DISP_DIR_Z, "Z", 0, "Z Plane", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_mask_tool_items[] = {
      {BRUSH_MASK_DRAW, "DRAW", 0, "Draw", ""},
      {BRUSH_MASK_SMOOTH, "SMOOTH", 0, "Smooth", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_blur_mode_items[] = {
      {KERNEL_BOX, "BOX", 0, "Box", ""},
      {KERNEL_GAUSSIAN, "GAUSSIAN", 0, "Gaussian", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_gradient_items[] = {
      {BRUSH_GRADIENT_PRESSURE, "PRESSURE", 0, "Pressure", ""},
      {BRUSH_GRADIENT_SPACING_REPEAT, "SPACING_REPEAT", 0, "Repeat", ""},
      {BRUSH_GRADIENT_SPACING_CLAMP, "SPACING_CLAMP", 0, "Clamp", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_gradient_fill_items[] = {
      {BRUSH_GRADIENT_LINEAR, "LINEAR", 0, "Linear", ""},
      {BRUSH_GRADIENT_RADIAL, "RADIAL", 0, "Radial", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_mask_pressure_items[] = {
      {0, "NONE", 0, "Off", ""},
      {BRUSH_MASK_PRESSURE_RAMP, "RAMP", ICON_STYLUS_PRESSURE, "Ramp", ""},
      {BRUSH_MASK_PRESSURE_CUTOFF, "CUTOFF", ICON_STYLUS_PRESSURE, "Cutoff", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_size_unit_items[] = {
      {0, "VIEW", 0, "View", "Measure brush size relative to the view"},
      {BRUSH_LOCK_SIZE, "SCENE", 0, "Scene", "Measure brush size relative to the scene"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem color_gradient_items[] = {
      {0, "COLOR", 0, "Color", "Paint with a single color"},
      {BRUSH_USE_GRADIENT, "GRADIENT", 0, "Gradient", "Paint with a gradient"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_spacing_unit_items[] = {
      {0, "VIEW", 0, "View", "Calculate brush spacing relative to the view"},
      {BRUSH_SCENE_SPACING,
       "SCENE",
       0,
       "Scene",
       "Calculate brush spacing relative to the scene using the stroke location"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_jitter_unit_items[] = {
      {BRUSH_ABSOLUTE_JITTER, "VIEW", 0, "View", "Jittering happens in screen space, in pixels"},
      {0, "BRUSH", 0, "Brush", "Jittering happens relative to the brush size"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem falloff_shape_unit_items[] = {
      {0, "SPHERE", 0, "Sphere", "Apply brush influence in a Sphere, outwards from the center"},
      {PAINT_FALLOFF_SHAPE_TUBE,
       "PROJECTED",
       0,
       "Projected",
       "Apply brush influence in a 2D circle, projected from the view"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_deformation_target_items[] = {
      {BRUSH_DEFORM_TARGET_GEOMETRY,
       "GEOMETRY",
       0,
       "Geometry",
       "Brush deformation displaces the vertices of the mesh"},
      {BRUSH_DEFORM_TARGET_CLOTH_SIM,
       "CLOTH_SIM",
       0,
       "Cloth Simulation",
       "Brush deforms the mesh by deforming the constraints of a cloth simulation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_elastic_deform_type_items[] = {
      {BRUSH_ELASTIC_DEFORM_GRAB, "GRAB", 0, "Grab", ""},
      {BRUSH_ELASTIC_DEFORM_GRAB_BISCALE, "GRAB_BISCALE", 0, "Bi-Scale Grab", ""},
      {BRUSH_ELASTIC_DEFORM_GRAB_TRISCALE, "GRAB_TRISCALE", 0, "Tri-Scale Grab", ""},
      {BRUSH_ELASTIC_DEFORM_SCALE, "SCALE", 0, "Scale", ""},
      {BRUSH_ELASTIC_DEFORM_TWIST, "TWIST", 0, "Twist", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_snake_hook_deform_type_items[] = {
      {BRUSH_SNAKE_HOOK_DEFORM_FALLOFF,
       "FALLOFF",
       0,
       "Radius Falloff",
       "Applies the brush falloff in the tip of the brush"},
      {BRUSH_SNAKE_HOOK_DEFORM_ELASTIC,
       "ELASTIC",
       0,
       "Elastic",
       "Modifies the entire mesh using elastic deform"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_plane_inversion_mode_items[] = {
      {BRUSH_PLANE_INVERT_DISPLACEMENT,
       "INVERT_DISPLACEMENT",
       0,
       "Invert Displacement",
       "Displace the vertices away from the plane."},
      {BRUSH_PLANE_SWAP_HEIGHT_AND_DEPTH,
       "SWAP_DEPTH_AND_HEIGHT",
       0,
       "Swap Height and Depth",
       "Swap the roles of Height and Depth."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_project_ray_direction_type_items[] = {
      {BRUSH_PROJECT_RAY_DIRECTION_VIEW_NORMAL,
       "VIEW_NORMAL",
       0,
       "View Normal",
       "Project the vertices along the view normal."},
      {BRUSH_PROJECT_RAY_DIRECTION_PLANE_NORMAL,
       "PLANE_NORMAL",
       0,
       "Plane Normal",
       "Project the vertices along the plane normal."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_cloth_deform_type_items[] = {
      {BRUSH_CLOTH_DEFORM_DRAG, "DRAG", 0, "Drag", ""},
      {BRUSH_CLOTH_DEFORM_PUSH, "PUSH", 0, "Push", ""},
      {BRUSH_CLOTH_DEFORM_PINCH_POINT, "PINCH_POINT", 0, "Pinch Point", ""},
      {BRUSH_CLOTH_DEFORM_PINCH_PERPENDICULAR,
       "PINCH_PERPENDICULAR",
       0,
       "Pinch Perpendicular",
       ""},
      {BRUSH_CLOTH_DEFORM_INFLATE, "INFLATE", 0, "Inflate", ""},
      {BRUSH_CLOTH_DEFORM_GRAB, "GRAB", 0, "Grab", ""},
      {BRUSH_CLOTH_DEFORM_EXPAND, "EXPAND", 0, "Expand", ""},
      {BRUSH_CLOTH_DEFORM_SNAKE_HOOK, "SNAKE_HOOK", 0, "Snake Hook", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_cloth_force_falloff_type_items[] = {
      {BRUSH_CLOTH_FORCE_FALLOFF_RADIAL, "RADIAL", 0, "Radial", ""},
      {BRUSH_CLOTH_FORCE_FALLOFF_PLANE, "PLANE", 0, "Plane", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_boundary_falloff_type_items[] = {
      {BRUSH_BOUNDARY_FALLOFF_CONSTANT,
       "CONSTANT",
       0,
       "Constant",
       "Applies the same deformation in the entire boundary"},
      {BRUSH_BOUNDARY_FALLOFF_RADIUS,
       "RADIUS",
       0,
       "Brush Radius",
       "Applies the deformation in a localized area limited by the brush radius"},
      {BRUSH_BOUNDARY_FALLOFF_LOOP,
       "LOOP",
       0,
       "Loop",
       "Applies the brush falloff in a loop pattern"},
      {BRUSH_BOUNDARY_FALLOFF_LOOP_INVERT,
       "LOOP_INVERT",
       0,
       "Loop and Invert",
       "Applies the falloff radius in a loop pattern, inverting the displacement direction in "
       "each pattern repetition"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_cloth_simulation_area_type_items[] = {
      {BRUSH_CLOTH_SIMULATION_AREA_LOCAL,
       "LOCAL",
       0,
       "Local",
       "Simulates only a specific area around the brush limited by a fixed radius"},
      {BRUSH_CLOTH_SIMULATION_AREA_GLOBAL, "GLOBAL", 0, "Global", "Simulates the entire mesh"},
      {BRUSH_CLOTH_SIMULATION_AREA_DYNAMIC,
       "DYNAMIC",
       0,
       "Dynamic",
       "The active simulation area moves with the brush"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_smooth_deform_type_items[] = {
      {BRUSH_SMOOTH_DEFORM_LAPLACIAN,
       "LAPLACIAN",
       0,
       "Laplacian",
       "Smooths the surface and the volume"},
      {BRUSH_SMOOTH_DEFORM_SURFACE,
       "SURFACE",
       0,
       "Surface",
       "Smooths the surface of the mesh, preserving the volume"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_pose_deform_type_items[] = {
      {BRUSH_POSE_DEFORM_ROTATE_TWIST, "ROTATE_TWIST", 0, "Rotate/Twist", ""},
      {BRUSH_POSE_DEFORM_SCALE_TRANSLATE, "SCALE_TRANSLATE", 0, "Scale/Translate", ""},
      {BRUSH_POSE_DEFORM_SQUASH_STRETCH, "SQUASH_STRETCH", 0, "Squash & Stretch", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_pose_origin_type_items[] = {
      {BRUSH_POSE_ORIGIN_TOPOLOGY,
       "TOPOLOGY",
       0,
       "Topology",
       "Sets the rotation origin automatically using the topology and shape of the mesh as a "
       "guide"},
      {BRUSH_POSE_ORIGIN_FACE_SETS,
       "FACE_SETS",
       0,
       "Face Sets",
       "Creates a pose segment per face set, starting from the active face set"},
      {BRUSH_POSE_ORIGIN_FACE_SETS_FK,
       "FACE_SETS_FK",
       0,
       "Face Sets FK",
       "Simulates an FK deformation using the face set under the cursor as control"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_smear_deform_type_items[] = {
      {BRUSH_SMEAR_DEFORM_DRAG, "DRAG", 0, "Drag", ""},
      {BRUSH_SMEAR_DEFORM_PINCH, "PINCH", 0, "Pinch", ""},
      {BRUSH_SMEAR_DEFORM_EXPAND, "EXPAND", 0, "Expand", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_slide_deform_type_items[] = {
      {BRUSH_SLIDE_DEFORM_DRAG, "DRAG", 0, "Drag", ""},
      {BRUSH_SLIDE_DEFORM_PINCH, "PINCH", 0, "Pinch", ""},
      {BRUSH_SLIDE_DEFORM_EXPAND, "EXPAND", 0, "Expand", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem brush_boundary_deform_type_items[] = {
      {BRUSH_BOUNDARY_DEFORM_BEND, "BEND", 0, "Bend", ""},
      {BRUSH_BOUNDARY_DEFORM_EXPAND, "EXPAND", 0, "Expand", ""},
      {BRUSH_BOUNDARY_DEFORM_INFLATE, "INFLATE", 0, "Inflate", ""},
      {BRUSH_BOUNDARY_DEFORM_GRAB, "GRAB", 0, "Grab", ""},
      {BRUSH_BOUNDARY_DEFORM_TWIST, "TWIST", 0, "Twist", ""},
      {BRUSH_BOUNDARY_DEFORM_SMOOTH, "SMOOTH", 0, "Smooth", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Brush", "ID");
  srna.label("Brush")
      .description("Brush data-block for storing brush settings for painting and sculpting")
      .icon(ICON_BRUSH_DATA);

  srna.add_bool("has_unsaved_changes")
      .editable(false)
      .label("Has unsaved changes")
      .description(
          "Indicates that there are any user visible changes since the brush has "
          "been imported or read from the file");

  /* enums */
  srna.add_enum("blend")
      .items(prop_blend_items)
      .label("Blending Mode")
      .description("Brush blending mode")
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .update("rna_Brush_update");

  /**
   * Begin per-mode brush type properties.
   *
   * keep in sync with #BKE_paint_get_tool_prop_id_from_paintmode
   */
  srna.add_enum("sculpt_brush_type")
      .sdna("sculpt_brush_type")
      .items(rna_enum_brush_sculpt_brush_type_items)
      .label("Brush Type")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("vertex_brush_type")
      .sdna("vertex_brush_type")
      .items(rna_enum_brush_vertex_brush_type_items)
      .label("Brush Type")
      .update("rna_Brush_update");

  srna.add_enum("weight_brush_type")
      .sdna("weight_brush_type")
      .items(rna_enum_brush_weight_brush_type_items)
      .label("Brush Type")
      .update("rna_Brush_update");

  srna.add_enum("image_brush_type")
      .sdna("image_brush_type")
      .items(rna_enum_brush_image_brush_type_items)
      .label("Brush Type")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_Brush_update");

  srna.add_enum("gpencil_brush_type")
      .sdna("gpencil_brush_type")
      .items(rna_enum_brush_gpencil_types_items)
      .label("Brush Type")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_enum("gpencil_vertex_brush_type")
      .sdna("gpencil_vertex_brush_type")
      .items(rna_enum_brush_gpencil_vertex_types_items)
      .label("Brush Type")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_enum("gpencil_sculpt_brush_type")
      .sdna("gpencil_sculpt_brush_type")
      .items(rna_enum_brush_gpencil_sculpt_types_items)
      .label("Brush Type")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_enum("gpencil_weight_brush_type")
      .sdna("gpencil_weight_brush_type")
      .items(rna_enum_brush_gpencil_weight_types_items)
      .label("Brush Type")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_enum("curves_sculpt_brush_type")
      .sdna("curves_sculpt_brush_type")
      .items(rna_enum_brush_curves_sculpt_brush_type_items)
      .label("Brush Type")
      .translation_context(BLT_I18NCONTEXT_ID_CURVES)
      .animatable(false)
      .update("rna_Brush_update");

  /** End per mode brush type properties. */

  srna.add_enum("direction")
      .sdna_bitflag("flag")
      .items(prop_direction_items)
      .funcs(nullptr, nullptr, "rna_Brush_direction_itemf")
      .label("Direction")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("stroke_method")
      .items(sculpt_stroke_method_items)
      .funcs(nullptr, nullptr, "rna_Brush_stroke_itemf")
      .label("Stroke Method")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update("rna_Brush_stroke_update");

  srna.add_enum("sculpt_plane")
      .items(brush_sculpt_plane_items)
      .label("Sculpt Plane")
      .update("rna_Brush_update");

  srna.add_enum("mask_tool")
      .items(brush_mask_tool_items)
      .label("Mask Tool")
      .translation_context(BLT_I18NCONTEXT_ID_MASK)
      .update("rna_Brush_update");

  srna.add_enum("curve_distance_falloff_preset")
      .items(rna_enum_brush_curve_preset_items)
      .label("Falloff Curve Preset")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Brush_curves_update");

  srna.add_enum("deform_target")
      .items(brush_deformation_target_items)
      .label("Deformation Target")
      .description("How the deformation of the brush will affect the object")
      .update("rna_Brush_update");

  srna.add_enum("elastic_deform_type")
      .items(brush_elastic_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("snake_hook_deform_type")
      .items(brush_snake_hook_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .update("rna_Brush_update");

  srna.add_enum("plane_inversion_mode")
      .items(brush_plane_inversion_mode_items)
      .label("Inversion Mode")
      .description("Inversion Mode")
      .update("rna_Brush_update");

  srna.add_enum("project_ray_direction_type")
      .items(brush_project_ray_direction_type_items)
      .label("Ray Direction")
      .description("Ray Direction")
      .update("rna_Brush_update");

  srna.add_float("minimum_distance", PROP_DISTANCE)
      .sdna("minimum_distance")
      .default_value(0)
      .range(0.0f, 10.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .label("Minimum Distance")
      .description("Minimum distance to other scene objects after projecting onto them")
      .update("rna_Brush_update");

  srna.add_enum("cloth_deform_type")
      .items(brush_cloth_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("cloth_force_falloff_type")
      .items(brush_cloth_force_falloff_type_items)
      .label("Force Falloff")
      .description("Shape used in the brush to apply force to the cloth")
      .update("rna_Brush_update");

  srna.add_enum("cloth_simulation_area_type")
      .items(brush_cloth_simulation_area_type_items)
      .label("Simulation Area")
      .description("Part of the mesh that is going to be simulated when the stroke is active")
      .update("rna_Brush_update");

  srna.add_enum("boundary_falloff_type")
      .items(brush_boundary_falloff_type_items)
      .label("Boundary Falloff")
      .description("How the brush falloff is applied across the boundary")
      .update("rna_Brush_update");

  srna.add_enum("smooth_deform_type")
      .items(brush_smooth_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .update("rna_Brush_update");

  srna.add_enum("smear_deform_type")
      .items(brush_smear_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("slide_deform_type")
      .items(brush_slide_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("boundary_deform_type")
      .items(brush_boundary_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_enum("pose_deform_type")
      .items(brush_pose_deform_type_items)
      .label("Deformation")
      .description("Deformation type that is used in the brush")
      .update("rna_Brush_update");

  srna.add_enum("pose_origin_type")
      .items(brush_pose_origin_type_items)
      .label("Rotation Origins")
      .description("Method to set the rotation origins for the segments of the brush")
      .update("rna_Brush_update");

  srna.add_enum("jitter_unit") /* as an enum */
      .sdna_bitflag("flag")
      .items(brush_jitter_unit_items)
      .label("Jitter Unit")
      .description("Jitter in screen space or relative to brush size")
      .update("rna_Brush_update");

  srna.add_enum("falloff_shape") /* as an enum */
      .sdna_bitflag("falloff_shape")
      .items(falloff_shape_unit_items)
      .label("Falloff Shape")
      .description("Use projected or spherical falloff")
      .update("rna_Brush_update");

  /* number values */
  srna.add_int("size", PROP_PIXEL_DIAMETER)
      .funcs(nullptr, "rna_Brush_set_size")
      .range(1, MAX_BRUSH_PIXEL_DIAMETER * 10)
      .soft_range(1, MAX_BRUSH_PIXEL_DIAMETER)
      .label("Size")
      .description("Diameter of the brush in pixels")
      .update("rna_Brush_size_update");

  srna.add_float("unprojected_size", PROP_DISTANCE_DIAMETER)
      .funcs(nullptr, "rna_Brush_set_unprojected_size")
      .range(0.001, FLT_MAX)
      .soft_range(0.001, 1)
      .step(1)
      .precision(-1)
      .label("Unprojected Size")
      .description("Diameter of brush in Blender units")
      .update("rna_Brush_size_update");

  srna.add_int("input_samples", PROP_UNSIGNED)
      .sdna("input_samples")
      .range(1, PAINT_MAX_INPUT_SAMPLES)
      .label("Input Samples")
      .description("Number of input samples to average together to smooth the brush stroke")
      .update("rna_Brush_update");

  srna.add_float("jitter")
      .sdna("jitter")
      .range(0.0f, 1000.0f)
      .soft_range(0.0f, 2.0f)
      .step(0.1)
      .precision(4)
      .label("Jitter")
      .description("Jitter the position of the brush while painting")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_int("jitter_absolute", PROP_PIXEL)
      .sdna("jitter_absolute")
      .range(0, 1000000)
      .label("Jitter")
      .description("Jitter the position of the brush in pixels while painting")
      .translation_context(BLT_I18NCONTEXT_ID_BRUSH)
      .update("rna_Brush_update");

  srna.add_int("spacing", PROP_PERCENTAGE)
      .sdna("spacing")
      .range(1, 1000)
      .soft_range(1, 500)
      .step(5)
      .label("Spacing")
      .description("Spacing between brush daubs as a percentage of brush diameter")
      .update("rna_Brush_update");

  srna.add_int("grad_spacing", PROP_PIXEL)
      .sdna("gradient_spacing")
      .range(1, 10000)
      .step(5)
      .label("Gradient Spacing")
      .description("Spacing before brush gradient goes full circle")
      .update("rna_Brush_update");

  srna.add_bool("use_color_jitter")
      .sdna("flag2", BRUSH_JITTER_COLOR)
      .label("Use Color Jitter")
      .description("Jitter brush color")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_float("hue_jitter")
      .sdna("hsv_jitter[0]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Hue Jitter")
      .description("Color jitter effect on hue")
      .update("rna_Brush_update");

  srna.add_float("saturation_jitter")
      .sdna("hsv_jitter[1]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Saturation Jitter")
      .description("Color jitter effect on saturation")
      .update("rna_Brush_update");

  srna.add_float("value_jitter")
      .sdna("hsv_jitter[2]")
      .range(0, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Value Jitter")
      .description("Color jitter effect on value")
      .update("rna_Brush_update");

  srna.add_bool("use_stroke_random_hue")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_HUE_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false);

  srna.add_bool("use_stroke_random_sat")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_SAT_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false);

  srna.add_bool("use_stroke_random_val")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_VAL_AT_STROKE)
      .icon(ICON_GP_SELECT_STROKES)
      .label("Stroke Random")
      .description("Use randomness at stroke level")
      .animatable(false);

  srna.add_bool("use_random_press_hue")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_HUE_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("use_random_press_sat")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_SAT_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("use_random_press_val")
      .sdna("color_jitter_flag", BRUSH_COLOR_JITTER_USE_VAL_RAND_PRESS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Use pressure to modulate randomness")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_pointer("curve_random_hue")
      .sdna("curve_rand_hue")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_random_saturation")
      .sdna("curve_rand_saturation")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_random_value")
      .sdna("curve_rand_value")
      .struct_type("CurveMapping")
      .label("Random Curve")
      .description("Curve used for modulating effect")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_size")
      .sdna("curve_size")
      .struct_type("CurveMapping")
      .label("Pressure Size Mapping")
      .description("Curve used to map pressure to brush size")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_strength")
      .sdna("curve_strength")
      .struct_type("CurveMapping")
      .label("Pressure Strength Mapping")
      .description("Curve used to map pressure to brush strength")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_jitter")
      .sdna("curve_jitter")
      .struct_type("CurveMapping")
      .label("Pressure Jitter Mapping")
      .description("Curve used to map pressure to brush jitter")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_hardness")
      .sdna("curve_hardness")
      .struct_type("CurveMapping")
      .label("Pressure Hardness Mapping")
      .description("Curve used to map pressure to brush hardness")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_auto_smooth")
      .sdna("curve_auto_smooth")
      .struct_type("CurveMapping")
      .label("Pressure Auto-Smooth Mapping")
      .description("Curve used to map pressure to brush auto-smooth")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_spacing")
      .sdna("curve_spacing")
      .struct_type("CurveMapping")
      .label("Pressure Spacing Mapping")
      .description("Curve used to map pressure to brush spacing")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_plane_offset")
      .sdna("curve_plane_offset")
      .struct_type("CurveMapping")
      .label("Pressure Plane Offset Mapping")
      .description("Curve used to map pressure to plane offset")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_area_radius")
      .sdna("curve_area_radius")
      .struct_type("CurveMapping")
      .label("Pressure Area Radius Mapping")
      .description("Curve used to map pressure to area radius")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_flow")
      .sdna("curve_flow")
      .struct_type("CurveMapping")
      .label("Pressure Flow Mapping")
      .description("Curve used to map pressure to brush flow")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_wet_mix")
      .sdna("curve_wet_mix")
      .struct_type("CurveMapping")
      .label("Pressure Wet Mix Mapping")
      .description("Curve used to map pressure to wet mix")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_wet_persistence")
      .sdna("curve_wet_persistence")
      .struct_type("CurveMapping")
      .label("Pressure Wet Persistence Mapping")
      .description("Curve used to map pressure to wet persistence")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_pointer("curve_density")
      .sdna("curve_density")
      .struct_type("CurveMapping")
      .label("Pressure Density Mapping")
      .description("Curve used to map pressure to brush density")
      .animatable(false)
      .update("rna_Brush_update");

  srna.add_int("smooth_stroke_radius", PROP_PIXEL)
      .range(10, 200)
      .label("Smooth Stroke Radius")
      .description("Minimum distance from last point before stroke continues")
      .update("rna_Brush_update");

  srna.add_float("smooth_stroke_factor", PROP_FACTOR)
      .range(0.5, 0.99)
      .label("Smooth Stroke Factor")
      .description("Higher values give a smoother stroke")
      .update("rna_Brush_update");

  srna.add_float("rate")
      .sdna("rate")
      .range(0.0001f, 10000.0f)
      .soft_range(0.01f, 1.0f)
      .step(1)
      .label("Rate")
      .description("Interval between paints for Airbrush")
      .update("rna_Brush_update");

  srna.add_float_array("color", 3, PROP_COLOR)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .sdna("color")
      .label("Color")
      .update("rna_Brush_color_update");

  srna.add_float_array("secondary_color", 3, PROP_COLOR)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .sdna("secondary_color")
      .label("Secondary Color")
      .update("rna_Brush_color_update");

  srna.add_float("weight", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Weight")
      .description("Vertex weight when brush is applied")
      .update("rna_Brush_update");

  srna.add_float("strength", PROP_FACTOR)
      .sdna("alpha")
      .range(0.0f, 10.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .label("Strength")
      .description("How powerful the effect of the brush is when applied")
      .update("rna_Brush_update");

  srna.add_float("flow", PROP_FACTOR)
      .sdna("flow")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Flow")
      .description("Amount of paint that is applied per stroke sample")
      .update("rna_Brush_update");

  srna.add_float("wet_mix", PROP_FACTOR)
      .sdna("wet_mix")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Wet Mix")
      .description("Amount of paint that is picked from the surface into the brush color")
      .update("rna_Brush_update");

  srna.add_float("wet_persistence", PROP_FACTOR)
      .sdna("wet_persistence")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Wet Persistence")
      .description(
          "Amount of wet paint that stays in the brush after applying paint to the surface")
      .update("rna_Brush_update");

  srna.add_float("density", PROP_FACTOR)
      .sdna("density")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Density")
      .description("Amount of random elements that are going to be affected by the brush")
      .update("rna_Brush_update");

  srna.add_float("tip_scale_x", PROP_FACTOR)
      .sdna("tip_scale_x")
      .range(0.0001f, 1.0f)
      .step(0.001)
      .label("Tip Scale X")
      .description("Scale of the brush tip in the X axis")
      .update("rna_Brush_update");

  srna.add_bool("use_hardness_pressure")
      .sdna("flag", BRUSH_HARDNESS_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure for Hardness")
      .description("Use pressure to modulate hardness")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("invert_hardness_pressure")
      .sdna("paint_flags", BRUSH_PAINT_UNUSED_2)
      .icon(ICON_ARROW_LEFTRIGHT)
      .label("Invert Pressure for Hardness")
      .description("Invert the modulation of pressure in hardness")
      .animatable(false)
      .update("rna_Brush_update")
      .deprecated("Replaced by pressure curves.", 503, 600);

  srna.add_bool("use_flow_pressure")
      .sdna("paint_flags", BRUSH_PAINT_FLOW_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure for Flow")
      .description("Use pressure to modulate flow")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("invert_flow_pressure")
      .sdna("paint_flags", BRUSH_PAINT_UNUSED_3)
      .icon(ICON_ARROW_LEFTRIGHT)
      .label("Invert Pressure for Flow")
      .description("Invert the modulation of pressure in flow")
      .animatable(false)
      .update("rna_Brush_update")
      .deprecated("Replaced by pressure curves.", 504, 600);

  srna.add_bool("use_wet_mix_pressure")
      .sdna("paint_flags", BRUSH_PAINT_WET_MIX_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure for Wet Mix")
      .description("Use pressure to modulate wet mix")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("invert_wet_mix_pressure")
      .sdna("paint_flags", BRUSH_PAINT_UNUSED_4)
      .icon(ICON_ARROW_LEFTRIGHT)
      .label("Invert Pressure for Wet Mix")
      .description("Invert the modulation of pressure in wet mix")
      .animatable(false)
      .update("rna_Brush_update")
      .deprecated("Replaced by pressure curves.", 504, 600);

  srna.add_bool("use_wet_persistence_pressure")
      .sdna("paint_flags", BRUSH_PAINT_WET_PERSISTENCE_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure for Wet Persistence")
      .description("Use pressure to modulate wet persistence")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("invert_wet_persistence_pressure")
      .sdna("paint_flags", BRUSH_PAINT_UNUSED_5)
      .icon(ICON_ARROW_LEFTRIGHT)
      .label("Invert Pressure for Wet Persistence")
      .description("Invert the modulation of pressure in wet persistence")
      .animatable(false)
      .update("rna_Brush_update")
      .deprecated("Replaced by pressure curves.", 504, 600);

  srna.add_bool("use_density_pressure")
      .sdna("paint_flags", BRUSH_PAINT_DENSITY_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure for Density")
      .description("Use pressure to modulate density")
      .animatable(false)
      .update("rna_Brush_curves_update");

  srna.add_bool("invert_density_pressure")
      .sdna("paint_flags", BRUSH_PAINT_UNUSED_6)
      .icon(ICON_ARROW_LEFTRIGHT)
      .label("Invert Pressure for Density")
      .description("Invert the modulation of pressure in density")
      .animatable(false)
      .update("rna_Brush_update")
      .deprecated("Replaced by pressure curves.", 504, 600);

  srna.add_float("dash_ratio", PROP_FACTOR)
      .sdna("dash_ratio")
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Dash Ratio")
      .description("Ratio of samples in a cycle that the brush is enabled")
      .update("rna_Brush_update");

  srna.add_int("dash_samples", PROP_UNSIGNED)
      .sdna("dash_samples")
      .range(1, 10000)
      .step(5)
      .label("Dash Length")
      .description("Length of a dash cycle measured in stroke samples")
      .update("rna_Brush_update");

  srna.add_float("plane_offset")
      .sdna("plane_offset")
      .default_value(0)
      .range(-2.0f, 2.0f)
      .soft_range(-0.5f, 0.5f)
      .step(0.001)
      .label("Plane Offset")
      .description("Adjust plane on which the brush acts towards or away from the object surface")
      .update("rna_Brush_update");

  srna.add_float("plane_trim")
      .sdna("plane_trim")
      .range(0, 1.0f)
      .label("Plane Trim")
      .description(
          "If a vertex is further away from offset plane than this, then it is not affected")
      .update("rna_Brush_update");

  srna.add_float("height", PROP_DISTANCE)
      .sdna("height")
      .default_value(0.5f)
      .range(0, 1.0f)
      .soft_range(0, 0.2f)
      .step(1)
      .label("Brush Height")
      .description("Affectable height of brush (i.e. the layer height for the layer tool)")
      .update("rna_Brush_update");

  srna.add_float("plane_depth", PROP_FACTOR)
      .sdna("plane_depth")
      .default_value(0.0f)
      .range(0, 1.0f)
      .step(1)
      .label("Depth")
      .description(
          "The maximum distance below the plane for affected vertices. "
          "Increasing the depth affects vertices farther below the plane.")
      .update("rna_Brush_update");

  srna.add_float("plane_height", PROP_FACTOR)
      .sdna("plane_height")
      .default_value(1.0f)
      .range(0, 1.0f)
      .step(1)
      .label("Height")
      .description(
          "The maximum distance above the plane for affected vertices. "
          "Increasing the height affects vertices farther above the plane.")
      .update("rna_Brush_update");

  srna.add_float("stabilize_normal", PROP_FACTOR)
      .sdna("stabilize_normal")
      .default_value(0.0f)
      .range(0, 1.0f)
      .step(1)
      .label("Stabilize Normal")
      .description(
          "How stable the plane normal is over the course of the stroke. "
          "A value of 0 corresponds to using the current normal, "
          "and a value of 1 corresponds to using the initial normal.")
      .update("rna_Brush_update");

  srna.add_float("stabilize_plane", PROP_FACTOR)
      .sdna("stabilize_plane")
      .default_value(0.0f)
      .range(0, 1.0f)
      .step(1)
      .label("Stabilize Center")
      .description(
          "How stable the plane center is over the course of the stroke. "
          "A value of 0 corresponds to using the current center, "
          "and a value of 1 corresponds to using the initial center.")
      .update("rna_Brush_update");

  srna.add_float("texture_sample_bias", PROP_FACTOR)
      .sdna("texture_sample_bias")
      .default_value(0)
      .range(-1, 1)
      .label("Texture Sample Bias")
      .description("Value added to texture samples")
      .update("rna_Brush_update");

  srna.add_bool("use_color_as_displacement")
      .sdna("flag2", BRUSH_USE_COLOR_AS_DISPLACEMENT)
      .label("Vector Displacement")
      .description(
          "Handle each pixel color as individual vector for displacement (area plane mapping "
          "only)")
      .update("rna_Brush_update");

  srna.add_float("normal_weight", PROP_FACTOR)
      .sdna("normal_weight")
      .default_value(0)
      .range(0.0f, 1.0f)
      .label("Normal Weight")
      .description("How much grab will pull vertices out of surface during a grab")
      .update("rna_Brush_update");

  srna.add_float("elastic_deform_volume_preservation")
      .sdna("elastic_deform_volume_preservation")
      .range(0.0f, 0.9f)
      .step(0.01f)
      .label("Volume Preservation")
      .description(
          "Poisson ratio for elastic deformation. Higher values preserve volume "
          "more, but also lead to more bulging.")
      .update("rna_Brush_update");

  srna.add_float("rake_factor", PROP_FACTOR)
      .sdna("rake_factor")
      .default_value(0)
      .range(0.0f, 10.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.001)
      .label("Rake")
      .description("How much grab will follow cursor rotation")
      .update("rna_Brush_update");

  srna.add_float("crease_pinch_factor", PROP_FACTOR)
      .sdna("crease_pinch_factor")
      .range(0.0f, 1.0f)
      .label("Crease Brush Pinch Factor")
      .description("How much the crease brush pinches")
      .update("rna_Brush_update");

  srna.add_float("pose_offset", PROP_FACTOR)
      .sdna("pose_offset")
      .range(0.0f, 2.0f)
      .label("Pose Origin Offset")
      .description("Offset of the pose origin in relation to the brush radius")
      .update("rna_Brush_update");

  srna.add_float("disconnected_distance_max", PROP_DISTANCE)
      .sdna("disconnected_distance_max")
      .range(0.0f, 10.0f)
      .label("Max Element Distance")
      .description("Maximum distance to search for disconnected loose parts in the mesh")
      .update("rna_Brush_update");

  srna.add_float("boundary_offset", PROP_FACTOR)
      .sdna("boundary_offset")
      .range(0.0f, 30.0f)
      .label("Boundary Origin Offset")
      .description("Offset of the boundary origin in relation to the brush radius")
      .update("rna_Brush_update");

  srna.add_float("surface_smooth_shape_preservation", PROP_FACTOR)
      .sdna("surface_smooth_shape_preservation")
      .range(0.0f, 1.0f)
      .label("Shape Preservation")
      .description("How much of the original shape is preserved when smoothing")
      .update("rna_Brush_update");

  srna.add_float("surface_smooth_current_vertex", PROP_FACTOR)
      .sdna("surface_smooth_current_vertex")
      .range(0.0f, 1.0f)
      .label("Per Vertex Displacement")
      .description("How much the position of each individual vertex influences the final result")
      .update("rna_Brush_update");

  srna.add_int("surface_smooth_iterations", PROP_UNSIGNED)
      .sdna("surface_smooth_iterations")
      .range(1, 10)
      .label("Iterations")
      .description("Number of smoothing iterations per brush step")
      .update("rna_Brush_update");

  srna.add_float("multiplane_scrape_angle", PROP_FACTOR)
      .sdna("multiplane_scrape_angle")
      .range(0.0f, 160.0f)
      .label("Plane Angle")
      .description("Angle between the planes of the crease")
      .update("rna_Brush_update");

  srna.add_int("pose_smooth_iterations", PROP_UNSIGNED)
      .sdna("pose_smooth_iterations")
      .range(0, 100)
      .label("Smooth Iterations")
      .description("Smooth iterations applied after calculating the pose factor of each vertex")
      .update("rna_Brush_update");

  srna.add_int("pose_ik_segments", PROP_UNSIGNED)
      .sdna("pose_ik_segments")
      .range(1, 20)
      .label("Pose IK Segments")
      .description("Number of segments of the inverse kinematics chain that will deform the mesh")
      .update("rna_Brush_update");

  srna.add_float("tip_roundness", PROP_FACTOR)
      .sdna("tip_roundness")
      .range(0.0f, 1.0f)
      .label("Tip Roundness")
      .description("Roundness of the brush tip")
      .update("rna_Brush_update");

  srna.add_float("cloth_mass", PROP_FACTOR)
      .sdna("cloth_mass")
      .range(0.01f, 2.0f)
      .label("Cloth Mass")
      .description("Mass of each simulation particle")
      .update("rna_Brush_update");

  srna.add_float("cloth_damping", PROP_FACTOR)
      .sdna("cloth_damping")
      .range(0.01f, 1.0f)
      .label("Cloth Damping")
      .description("How much the applied forces are propagated through the cloth")
      .update("rna_Brush_update");

  srna.add_float("cloth_sim_limit", PROP_FACTOR)
      .sdna("cloth_sim_limit")
      .range(0.1f, 10.0f)
      .label("Simulation Limit")
      .description(
          "Factor added relative to the size of the radius to limit the cloth simulation effects")
      .update("rna_Brush_update");

  srna.add_float("cloth_sim_falloff", PROP_FACTOR)
      .sdna("cloth_sim_falloff")
      .range(0.0f, 1.0f)
      .label("Simulation Falloff")
      .description("Area to apply deformation falloff to the effects of the simulation")
      .update("rna_Brush_update");

  srna.add_float("cloth_constraint_softbody_strength", PROP_FACTOR)
      .sdna("cloth_constraint_softbody_strength")
      .range(0.0f, 1.0f)
      .label("Soft Body Plasticity")
      .description("How much the cloth preserves the original shape, acting as a soft body")
      .update("rna_Brush_update");

  srna.add_float("hardness", PROP_FACTOR)
      .sdna("hardness")
      .range(0.0f, 1.0f)
      .label("Hardness")
      .description("How close the brush falloff starts from the edge of the brush")
      .update("rna_Brush_update");

  srna.add_float("auto_smooth_factor", PROP_FACTOR)
      .sdna("autosmooth_factor")
      .default_value(0)
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Auto-Smooth")
      .description("Amount of smoothing to automatically apply to each stroke")
      .update("rna_Brush_update");

  srna.add_float("topology_rake_factor", PROP_FACTOR)
      .sdna("topology_rake_factor")
      .default_value(0)
      .range(0.0f, 1.0f)
      .step(0.001)
      .label("Topology Rake")
      .description(
          "Automatically align edges to the brush direction to "
          "generate cleaner topology and define sharp features. "
          "Best used on low-poly meshes as it has a performance impact.")
      .update("rna_Brush_update");

  srna.add_float("tilt_strength_factor", PROP_FACTOR)
      .sdna("tilt_strength_factor")
      .default_value(0)
      .range(-1.0f, 1.0f)
      .step(0.001)
      .label("Tilt Strength")
      .description(
          "How much the tilt of the pen will affect the brush. Negative values "
          "indicate inverting the tilt directions.")
      .update("rna_Brush_update");

  srna.add_float("normal_radius_factor", PROP_FACTOR)
      .sdna("normal_radius_factor")
      .range(0.0f, 2.0f)
      .step(0.001)
      .label("Normal Radius")
      .description(
          "Ratio between the brush radius and the radius that is going to be "
          "used to sample the normal")
      .update("rna_Brush_update");

  srna.add_float("area_radius_factor", PROP_FACTOR)
      .sdna("area_radius_factor")
      .range(0.0f, 2.0f)
      .step(0.001)
      .label("Area Radius")
      .description(
          "Ratio between the brush radius and the radius that is going to be "
          "used to sample the area center")
      .update("rna_Brush_update");

  srna.add_float("wet_paint_radius_factor", PROP_FACTOR)
      .sdna("wet_paint_radius_factor")
      .range(0.0f, 2.0f)
      .step(0.001)
      .label("Wet Paint Radius")
      .description(
          "Ratio between the brush radius and the radius that is going to be "
          "used to sample the color to blend in wet paint")
      .update("rna_Brush_update");

  srna.add_float_array("stencil_pos", 2, PROP_XYZ)
      .sdna("stencil_pos")
      .label("Stencil Position")
      .description("Position of stencil in viewport")
      .update("rna_Brush_update");

  srna.add_float_array("stencil_dimension", 2, PROP_XYZ)
      .sdna("stencil_dimension")
      .label("Stencil Dimensions")
      .description("Dimensions of stencil in viewport")
      .update("rna_Brush_update");

  srna.add_float_array("mask_stencil_pos", 2, PROP_XYZ)
      .sdna("mask_stencil_pos")
      .label("Mask Stencil Position")
      .description("Position of mask stencil in viewport")
      .update("rna_Brush_update");

  srna.add_float_array("mask_stencil_dimension", 2, PROP_XYZ)
      .sdna("mask_stencil_dimension")
      .label("Mask Stencil Dimensions")
      .description("Dimensions of mask stencil in viewport")
      .update("rna_Brush_update");

  srna.add_float("sharp_threshold")
      .range(0.0, 100.0)
      .soft_range(0.0, 1.0)
      .step(1)
      .sdna("sharp_threshold")
      .label("Sharp Threshold")
      .description("Threshold below which, no sharpening is done")
      .update("rna_Brush_update");

  srna.add_float("fill_threshold")
      .range(0.0, 100.0)
      .soft_range(0.0, 1.0)
      .step(1)
      .sdna("fill_threshold")
      .label("Fill Threshold")
      .description("Threshold above which filling is not propagated")
      .update("rna_Brush_update");

  srna.add_int("blur_kernel_radius")
      .sdna("blur_kernel_radius")
      .range(1, 10000)
      .soft_range(1, 50)
      .label("Kernel Radius")
      .description("Radius of kernel used for soften and sharpen in pixels")
      .update("rna_Brush_update");

  srna.add_enum("blur_mode")
      .items(brush_blur_mode_items)
      .label("Blur Mode")
      .update("rna_Brush_update");

  srna.add_float("falloff_angle", PROP_ANGLE)
      .deprecated("Automasking 'View Normal' should be used instead", 503, 600)
      .sdna("falloff_angle_legacy")
      .range(0, M_PI_2)
      .label("Falloff Angle")
      .description("Paint most on faces pointing towards the view according to this angle")
      .update("rna_Brush_update");

  /* flag */
  srna.add_bool("use_original_normal")
      .sdna("flag", BRUSH_ORIGINAL_NORMAL)
      .label("Original Normal")
      .description("When locked keep using normal of surface where stroke was initiated")
      .update("rna_Brush_update");

  srna.add_bool("use_original_plane")
      .sdna("flag", BRUSH_ORIGINAL_PLANE)
      .label("Original Plane")
      .description("When locked keep using the plane origin of surface where stroke was initiated")
      .update("rna_Brush_update");

  srna.add_enum("use_scene_spacing")
      .sdna_bitflag("flag")
      .items(brush_spacing_unit_items)
      .label("Spacing Distance")
      .description("Calculate the brush spacing using view or scene distance")
      .update("rna_Brush_update");

  srna.add_bool("use_grab_active_vertex")
      .sdna("flag", BRUSH_GRAB_ACTIVE_VERTEX)
      .label("Grab Active Vertex")
      .description(
          "Apply the maximum grab strength to the active vertex instead of the cursor location")
      .update("rna_Brush_update");

  srna.add_bool("use_grab_silhouette")
      .sdna("flag2", BRUSH_GRAB_SILHOUETTE)
      .label("Grab Silhouette")
      .description("Grabs trying to automask the silhouette of the object")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_antialiasing")
      .sdna("sampling_flag", BRUSH_PAINT_ANTIALIASING)
      .label("Anti-Aliasing")
      .description("Smooths the edges of the strokes")
      .update("rna_Brush_update");

  srna.add_bool("use_multiplane_scrape_dynamic")
      .sdna("flag2", BRUSH_MULTIPLANE_SCRAPE_DYNAMIC)
      .label("Dynamic Mode")
      .description(
          "The angle between the planes changes during the stroke to fit the "
          "surface under the cursor")
      .update("rna_Brush_update");

  srna.add_bool("show_multiplane_scrape_planes_preview")
      .sdna("flag2", BRUSH_MULTIPLANE_SCRAPE_PLANES_PREVIEW)
      .label("Show Cursor Preview")
      .description("Preview the scrape planes in the cursor during the stroke")
      .update("rna_Brush_update");

  srna.add_bool("use_pose_ik_anchored")
      .sdna("flag2", BRUSH_POSE_IK_ANCHORED)
      .label("Keep Anchor Point")
      .description("Keep the position of the last segment in the IK chain fixed")
      .update("rna_Brush_update");

  srna.add_bool("use_pose_lock_rotation")
      .sdna("flag2", BRUSH_POSE_USE_LOCK_ROTATION)
      .label("Lock Rotation When Scaling")
      .description("Do not rotate the segment when using the scale deform mode")
      .update("rna_Brush_update");

  srna.add_bool("use_connected_only")
      .sdna("flag2", BRUSH_USE_CONNECTED_ONLY)
      .label("Connected Only")
      .description("Affect only topologically connected elements")
      .update("rna_Brush_update");

  srna.add_bool("use_cloth_pin_simulation_boundary")
      .sdna("flag2", BRUSH_CLOTH_PIN_SIMULATION_BOUNDARY)
      .label("Pin Simulation Boundary")
      .description(
          "Lock the position of the vertices in the simulation falloff area to avoid artifacts "
          "and "
          "create a softer transition with unaffected areas")
      .update("rna_Brush_update");

  srna.add_bool("use_cloth_collision")
      .sdna("flag2", BRUSH_CLOTH_USE_COLLISION)
      .label("Enable Collision")
      .description("Collide with objects during the simulation")
      .update("rna_Brush_update");

  srna.add_bool("invert_to_scrape_fill")
      .sdna("flag", BRUSH_INVERT_TO_SCRAPE_FILL)
      .label("Invert to Scrape or Fill")
      .description(
          "Use Scrape or Fill brush when inverting this brush instead of "
          "inverting its displacement direction")
      .update("rna_Brush_update");

  srna.add_bool("use_pressure_strength")
      .sdna("flag", BRUSH_ALPHA_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Strength Pressure")
      .description("Enable tablet pressure sensitivity for strength")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_offset_pressure")
      .sdna("flag", BRUSH_OFFSET_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Plane Offset Pressure")
      .description("Enable tablet pressure sensitivity for offset")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_pressure_area_radius")
      .sdna("flag2", BRUSH_AREA_RADIUS_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Area Radius Pressure")
      .description("Enable tablet pressure sensitivity for area radius")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_pressure_size")
      .sdna("flag", BRUSH_SIZE_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Size Pressure")
      .description("Enable tablet pressure sensitivity for size")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_pressure_jitter")
      .sdna("flag", BRUSH_JITTER_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Jitter Pressure")
      .description("Enable tablet pressure sensitivity for jitter")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_pressure_spacing")
      .sdna("flag", BRUSH_SPACING_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Spacing Pressure")
      .description("Enable tablet pressure sensitivity for spacing")
      .update("rna_Brush_curves_update");

  srna.add_enum("use_pressure_masking")
      .sdna("mask_pressure")
      .items(brush_mask_pressure_items)
      .label("Mask Pressure Mode")
      .description("Pen pressure makes texture influence smaller")
      .update("rna_Brush_update");

  srna.add_bool("use_smooth_pressure")
      .sdna("flag", BRUSH_SMOOTH_PRESSURE)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Smooth Pressure")
      .description("Use pressure to modulate auto-smoothing.")
      .update("rna_Brush_curves_update");

  srna.add_bool("use_plane_trim")
      .sdna("flag", BRUSH_PLANE_TRIM)
      .label("Use Plane Trim")
      .description("Limit the distance from the offset plane that a vertex can be affected")
      .update("rna_Brush_update");

  srna.add_bool("use_frontface")
      .sdna("flag", BRUSH_FRONTFACE)
      .label("Use Front-Face")
      .description("Brush only affects vertices that face the viewer")
      .update("rna_Brush_update");

  srna.add_bool("use_frontface_falloff")
      .deprecated("Automasking 'View Normal' should be used instead", 503, 600)
      .sdna("flag", BRUSH_UNUSED_7)
      .label("Use Front-Face Falloff")
      .description("Blend brush influence by how much they face the front")
      .update("rna_Brush_update");

  srna.add_bool("use_smooth_stroke")
      .sdna("flag", BRUSH_SMOOTH_STROKE)
      .label("Smooth Stroke")
      .description("Brush lags behind mouse and follows a smoother path")
      .update("rna_Brush_update");

  srna.add_bool("use_persistent")
      .sdna("flag", BRUSH_PERSISTENT)
      .label("Persistent")
      .description("Sculpt on a persistent layer of the mesh")
      .update("rna_Brush_update");

  srna.add_bool("use_bidirectional")
      .sdna("flag2", BRUSH_PROJECT_USE_BIDIRECTIONAL)
      .label("Bidirectional")
      .description(
          "Project vertices both along the projection direction and its "
          "inverse, choosing the closest intersection.")
      .update("rna_Brush_update");

  srna.add_bool("use_accumulate")
      .sdna("flag", BRUSH_ACCUMULATE)
      .label("Accumulate")
      .description("Accumulate stroke daubs on top of each other")
      .update("rna_Brush_update");

  srna.add_bool("use_space_attenuation")
      .sdna("flag", BRUSH_SPACE_ATTEN)
      .label("Adjust Strength for Spacing")
      .description(
          "Automatically adjust strength to give consistent results for different spacings")
      .update("rna_Brush_update");

  /* adaptive space is not implemented yet */
  srna.add_bool("use_adaptive_space")
      .sdna("flag", BRUSH_ADAPTIVE_SPACE)
      .label("Adaptive Spacing")
      .description("Space daubs according to surface orientation instead of screen space")
      .update("rna_Brush_update");

  srna.add_enum("use_locked_size") /* as an enum */
      .sdna_bitflag("flag")
      .items(brush_size_unit_items)
      .label("Size Unit")
      .description("Measure brush size relative to the view or the scene")
      .update("rna_Brush_update");

  srna.add_enum("color_type") /* as an enum */
      .sdna_bitflag("flag")
      .items(color_gradient_items)
      .funcs(nullptr, "rna_Brush_use_gradient_set")
      .label("Color Type")
      .description("Use single color or gradient when painting")
      .update("rna_Brush_update");

  srna.add_bool("use_edge_to_edge")
      .sdna("flag", BRUSH_EDGE_TO_EDGE)
      .label("Edge-to-Edge")
      .description("Drag anchor brush from edge-to-edge")
      .update("rna_Brush_update");

  /* only for projection paint & vertex paint, TODO: other paint modes. */
  srna.add_bool("use_alpha")
      .sdna_negative("flag", BRUSH_LOCK_ALPHA)
      .label("Affect Alpha")
      .description("When this is disabled, lock alpha while painting")
      .update("rna_Brush_update");

  srna.add_pointer("curve_distance_falloff")
      .never_null()
      .label("Falloff Curve")
      .description("Editable falloff curve")
      .update("rna_Brush_update");

  srna.add_pointer("paint_curve")
      .editable()
      .label("Paint Curve")
      .description("Active paint curve")
      .update("rna_Brush_update");

  srna.add_pointer("gradient")
      .sdna("gradient")
      .struct_type("ColorRamp")
      .label("Gradient")
      .update("rna_Brush_update");

  /* gradient source */
  srna.add_enum("gradient_stroke_mode")
      .items(brush_gradient_items)
      .label("Gradient Stroke Mode")
      .update("rna_Brush_update");

  srna.add_enum("gradient_fill_mode")
      .items(brush_gradient_fill_items)
      .label("Gradient Fill Mode")
      .update("rna_Brush_update");

  /* overlay flags */
  srna.add_bool("use_primary_overlay")
      .sdna("overlay_flags", BRUSH_OVERLAY_PRIMARY)
      .label("Use Texture Overlay")
      .description("Show texture in viewport")
      .update("rna_Brush_update");

  srna.add_bool("use_secondary_overlay")
      .sdna("overlay_flags", BRUSH_OVERLAY_SECONDARY)
      .label("Use Texture Overlay")
      .description("Show texture in viewport")
      .update("rna_Brush_update");

  srna.add_bool("use_cursor_overlay")
      .sdna("overlay_flags", BRUSH_OVERLAY_CURSOR)
      .label("Use Cursor Overlay")
      .description("Show cursor in viewport")
      .update("rna_Brush_update");

  srna.add_bool("use_cursor_overlay_override")
      .sdna("overlay_flags", BRUSH_OVERLAY_CURSOR_OVERRIDE_ON_STROKE)
      .label("Override Overlay")
      .description("Don't show overlay during a stroke")
      .update("rna_Brush_update");

  srna.add_bool("use_primary_overlay_override")
      .sdna("overlay_flags", BRUSH_OVERLAY_PRIMARY_OVERRIDE_ON_STROKE)
      .label("Override Overlay")
      .description("Don't show overlay during a stroke")
      .update("rna_Brush_update");

  srna.add_bool("use_secondary_overlay_override")
      .sdna("overlay_flags", BRUSH_OVERLAY_SECONDARY_OVERRIDE_ON_STROKE)
      .label("Override Overlay")
      .description("Don't show overlay during a stroke")
      .update("rna_Brush_update");

  /* paint mode flags */
  srna.add_bool("use_paint_sculpt")
      .sdna("ob_mode", OB_MODE_SCULPT)
      .label("Use Sculpt")
      .description("Use this brush in sculpt mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_uv_sculpt")
      .sdna("ob_mode", OB_MODE_EDIT)
      .label("Use UV Sculpt")
      .description("Use this brush in UV sculpt mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_vertex")
      .sdna("ob_mode", OB_MODE_VERTEX_PAINT)
      .label("Use Vertex")
      .description("Use this brush in vertex paint mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_weight")
      .sdna("ob_mode", OB_MODE_WEIGHT_PAINT)
      .label("Use Weight")
      .description("Use this brush in weight paint mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_image")
      .sdna("ob_mode", OB_MODE_TEXTURE_PAINT)
      .label("Use Texture")
      .description("Use this brush in texture paint mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_grease_pencil")
      .sdna("ob_mode", OB_MODE_PAINT_GREASE_PENCIL)
      .label("Use Paint")
      .description("Use this brush in Grease Pencil drawing mode")
      .update("rna_Brush_update");

  srna.add_bool("use_vertex_grease_pencil")
      .sdna("ob_mode", OB_MODE_VERTEX_GREASE_PENCIL)
      .label("Use Vertex")
      .description("Use this brush in Grease Pencil vertex color mode")
      .update("rna_Brush_update");

  srna.add_bool("use_paint_sculpt_curves")
      .sdna("ob_mode", OB_MODE_SCULPT_CURVES)
      .label("Use Sculpt")
      .description("Use this brush in sculpt curves mode")
      .update("rna_Brush_update");

  /* texture */
  srna.add_pointer("texture_slot")
      .never_null()
      .struct_type("BrushTextureSlot")
      .sdna("mtex")
      .editable(false)
      .label("Texture Slot");

  srna.add_pointer("texture")
      .sdna("mtex.tex")
      .editable()
      .context_update()
      .label("Texture")
      .update(NC_TEXTURE, "rna_Brush_main_tex_update");

  srna.add_pointer("mask_texture_slot")
      .never_null()
      .struct_type("BrushTextureSlot")
      .sdna("mask_mtex")
      .editable(false)
      .label("Mask Texture Slot");

  srna.add_pointer("mask_texture")
      .sdna("mask_mtex.tex")
      .editable()
      .context_update()
      .label("Mask Texture")
      .update(NC_TEXTURE, "rna_Brush_secondary_tex_update");

  srna.add_int("texture_overlay_alpha", PROP_PERCENTAGE)
      .sdna("texture_overlay_alpha")
      .range(0, 100)
      .label("Texture Overlay Alpha")
      .update("rna_Brush_update");

  srna.add_int("mask_overlay_alpha", PROP_PERCENTAGE)
      .sdna("mask_overlay_alpha")
      .range(0, 100)
      .label("Mask Texture Overlay Alpha")
      .update("rna_Brush_update");

  srna.add_pointer("tip_settings")
      .struct_type("BrushTipSettings")
      .sdna("tip_settings")
      .editable(false)
      .label("Tip Settings")
      .description("Brush tip orientation settings");

  srna.add_int("cursor_overlay_alpha", PROP_PERCENTAGE)
      .sdna("cursor_overlay_alpha")
      .range(0, 100)
      .label("Mask Texture Overlay Alpha")
      .update("rna_Brush_update");

  srna.add_float_array("cursor_color_add", 4, PROP_COLOR_GAMMA)
      .sdna("add_col")
      .label("Add Color")
      .description("Color of cursor when adding")
      .update("rna_Brush_update");

  srna.add_float_array("cursor_color_subtract", 4, PROP_COLOR_GAMMA)
      .sdna("sub_col")
      .label("Subtract Color")
      .description("Color of cursor when subtracting")
      .update("rna_Brush_update");

  srna.add_pointer("brush_capabilities")
      .never_null()
      .struct_type("BrushCapabilities")
      .funcs("rna_Brush_capabilities_get")
      .label("Brush Capabilities")
      .description("Brush's capabilities");

  /* brush capabilities (mode-dependent) */
  srna.add_pointer("sculpt_capabilities")
      .never_null()
      .struct_type("BrushCapabilitiesSculpt")
      .funcs("rna_Sculpt_brush_capabilities_get")
      .label("Sculpt Capabilities");

  srna.add_pointer("image_paint_capabilities")
      .never_null()
      .struct_type("BrushCapabilitiesImagePaint")
      .funcs("rna_Imapaint_brush_capabilities_get")
      .label("Image Paint Capabilities");

  srna.add_pointer("vertex_paint_capabilities")
      .never_null()
      .struct_type("BrushCapabilitiesVertexPaint")
      .funcs("rna_Vertexpaint_brush_capabilities_get")
      .label("Vertex Paint Capabilities");

  srna.add_pointer("weight_paint_capabilities")
      .never_null()
      .struct_type("BrushCapabilitiesWeightPaint")
      .funcs("rna_Weightpaint_brush_capabilities_get")
      .label("Weight Paint Capabilities");

  srna.add_pointer("gpencil_settings")
      .struct_type("BrushGpencilSettings")
      .sdna("gpencil_settings")
      .editable(false)
      .label("Gpencil Settings");

  srna.add_pointer("curves_sculpt_settings")
      .struct_type("BrushCurvesSculptSettings")
      .editable(false)
      .label("Curves Sculpt Settings");

  srna.add_pointer("mesh_automasking_settings")
      .struct_type("MeshAutomaskingSettings")
      .editable(false)
      .label("Mesh Automasking Settings")
      .description(nullptr);

  srna.add_bool("use_unified_size")
      .sdna("unified_paint_flags", BRUSH_USE_UNIFIED_PAINT_SIZE)
      .label("Use Unified Size")
      .description("Use shared size for this brush")
      .update("rna_Brush_update");

  srna.add_bool("use_unified_strength")
      .sdna("unified_paint_flags", BRUSH_USE_UNIFIED_PAINT_ALPHA)
      .label("Use Unified Strength")
      .description("Use shared strength for this brush")
      .update("rna_Brush_update");

  srna.add_bool("use_unified_weight")
      .sdna("unified_paint_flags", BRUSH_USE_UNIFIED_PAINT_WEIGHT)
      .label("Use Unified Weight")
      .description("Use shared weight for this brush")
      .update("rna_Brush_update");

  srna.add_bool("use_unified_color")
      .sdna("unified_paint_flags", BRUSH_USE_UNIFIED_PAINT_COLOR)
      .label("Use Unified Color")
      .description("Use shared color for this brush")
      .update("rna_Brush_update");

  srna.add_bool("use_unified_input_samples")
      .sdna("unified_paint_flags", BRUSH_USE_UNIFIED_PAINT_INPUT_SAMPLES)
      .label("Use Unified Input Samples")
      .description("Use shared input samples for this brush")
      .update("rna_Brush_update");
}

/**
 * A brush stroke is a list of changes to the brush that
 * can occur during a stroke
 *
 * - 3D location of the brush
 * - 2D mouse location
 * - Tablet pressure
 * - Brush type switch
 * - Time
 */
static void rna_def_operator_stroke_element(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "OperatorStrokeElement", "PropertyGroup");
  srna.label("Operator Stroke Element");

  srna.add_float_array("location", 3, PROP_XYZ).idproperty().label("Location");

  srna.add_float_array("mouse", 2, PROP_XYZ).idproperty().label("Mouse");

  srna.add_float_array("mouse_event", 2, PROP_XYZ).idproperty().label("Mouse Event");

  srna.add_float("pressure", PROP_FACTOR)
      .idproperty()
      .range(0.0f, 1.0f)
      .label("Pressure")
      .description("Tablet pressure");

  srna.add_float("size")
      .idproperty()
      .range(0.0f, FLT_MAX)
      .label("Brush Size")
      .description("Brush size in screen space");

  srna.add_float("x_tilt", PROP_FACTOR)
      .idproperty()
      .range(-1.0f, 1.0f)
      .label("Tilt X")
      .description("Pen tilt from left (-1.0) to right (+1.0)");

  srna.add_float("y_tilt", PROP_FACTOR)
      .idproperty()
      .range(-1.0f, 1.0f)
      .label("Tilt Y")
      .description("Pen tilt from backward (-1.0) to forward (+1.0)");

  /* used in uv painting */
  srna.add_float("time", PROP_UNSIGNED).idproperty().label("Time");

  /* used for Grease Pencil sketching sessions */
  srna.add_bool("is_start").idproperty().label("Is Stroke Start");

  /* XXX: Tool: this will be for pressing a modifier key for a different brush,
   *      e.g. switching to a Smooth brush in the middle of the stroke */

  /* XXX: i don't think blender currently supports the ability to properly do a remappable modifier
   *      in the middle of a stroke */
}

void RNA_def_brush(BlenderRNA *brna)
{
  rna_def_brush(brna);
  rna_def_brush_capabilities(brna);
  rna_def_sculpt_capabilities(brna);
  rna_def_image_paint_capabilities(brna);
  rna_def_vertex_paint_capabilities(brna);
  rna_def_weight_paint_capabilities(brna);
  rna_def_gpencil_options(brna);
  rna_def_curves_sculpt_options(brna);
  rna_def_brush_texture_slot(brna);
  rna_def_brush_tip_settings(brna);
  rna_def_operator_stroke_element(brna);
}

}  // namespace blender

#endif
