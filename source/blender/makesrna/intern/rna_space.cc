/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>
#include <cstring>

#include "BLI_math_constants.hh"
#include "BLI_string_ref.hh"
#include "BLT_translation.hh"

#include "BKE_context.hh"
#include "BKE_geometry_set.hh"
#include "BKE_image_render.hh"
#include "BKE_movieclip.hh"
#include "BKE_object_types.hh"
#include "BKE_view3d_runtime.hh"

#include "ED_asset.hh"
#include "ED_buttons.hh"
#include "ED_space_action.hh"
#include "ED_space_graph.hh"
#include "ED_spreadsheet.hh"
#include "ED_userpref.hh"

#include "BLI_string.hh"
#include "BLI_sys_types.hh"

#include "DNA_action_types.h"
#include "DNA_camera_types.h"
#include "DNA_layer_types.h"
#include "DNA_mask_types.h"
#include "DNA_object_types.h"
#include "DNA_space_types.h"
#include "DNA_view3d_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "RNA_types.hh"
#include "rna_internal.hh"

#include "SEQ_sequencer.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "RNA_enum_types.hh"

namespace blender {

static const EnumPropertyItem rna_enum_geometry_component_type_items_data[] = {
    {int(bke::GeometryComponent::Type::Mesh),
     "MESH",
     ICON_MESH_DATA,
     "Mesh",
     "Mesh component containing point, corner, edge and face data"},
    {int(bke::GeometryComponent::Type::PointCloud),
     "POINTCLOUD",
     ICON_POINTCLOUD_DATA,
     "Point Cloud",
     "Point cloud component containing only point data"},
    {int(bke::GeometryComponent::Type::Curve),
     "CURVE",
     ICON_CURVE_DATA,
     "Curve",
     "Curve component containing spline and control point data"},
    {int(bke::GeometryComponent::Type::Instance),
     "INSTANCES",
     ICON_EMPTY_AXIS,
     "Instances",
     "Instances of objects or collections"},
    {int(bke::GeometryComponent::Type::GreasePencil),
     "GREASEPENCIL",
     ICON_GREASEPENCIL,
     "Grease Pencil",
     "Grease Pencil component containing layers and curves data"},
    {int(bke::GeometryComponent::Type::Volume),
     "VOLUME",
     ICON_VOLUME_DATA,
     "Volume",
     "Volume component containing volume grids"},
};

const Span<EnumPropertyItem> rna_enum_geometry_component_type_items =
    rna_enum_geometry_component_type_items_data;

const EnumPropertyItem rna_enum_geometry_item_type_items[] = {
    {SPREADSHEET_GEOMETRY_ITEM_TYPE_DOMAIN, "DOMAIN", ICON_NONE, "Domain", "Domain data"},
    {SPREADSHEET_GEOMETRY_ITEM_TYPE_BUNDLE, "BUNDLE", ICON_NONE, "Bundle", "Bundle data"},
};

static const EnumPropertyItem rna_enum_space_type_items_data[] = {
    /* empty must be here for python, is skipped for UI */
    {SPACE_EMPTY, "EMPTY", ICON_NONE, "Empty", ""},

    /* General. */
    RNA_ENUM_ITEM_HEADING(N_("General"), nullptr),
    {SPACE_VIEW3D,
     "VIEW_3D",
     ICON_VIEW3D,
     "3D Viewport",
     "Manipulate objects in a 3D environment"},
    {SPACE_IMAGE,
     "IMAGE_EDITOR",
     ICON_IMAGE,
     "UV/Image Editor",
     "View and edit images and UV Maps"},
    {SPACE_NODE,
     "NODE_EDITOR",
     ICON_NODETREE,
     "Node Editor",
     "Editor for node-based shading and compositing tools"},
    {SPACE_SEQ,
     "SEQUENCE_EDITOR",
     ICON_SEQUENCE,
     "Video Sequencer",
     "Non-linear editor for arranging and mixing scenes, video, audio, and effects"},
    {SPACE_CLIP, "CLIP_EDITOR", ICON_TRACKER, "Movie Clip Editor", "Motion tracking tools"},

    /* Animation. */
    RNA_ENUM_ITEM_HEADING(N_("Animation"), nullptr),
#if 0
    {SPACE_ACTION,
     "TIMELINE",
     ICON_TIME,
     "Timeline",
     "Timeline and playback controls (NOTE: Switch to 'Timeline' mode)"}, /* XXX */
#endif
    {SPACE_ACTION, "DOPESHEET_EDITOR", ICON_ACTION, "Dope Sheet", "Adjust timing of keyframes"},
    {SPACE_GRAPH,
     "GRAPH_EDITOR",
     ICON_GRAPH,
     "Graph Editor",
     "Edit drivers and keyframe interpolation"},
    {SPACE_NLA, "NLA_EDITOR", ICON_NLA, "Nonlinear Animation", "Combine and layer Actions"},

    /* Scripting. */
    RNA_ENUM_ITEM_HEADING(N_("Scripting"), nullptr),
    {SPACE_TEXT,
     "TEXT_EDITOR",
     ICON_TEXT,
     "Text Editor",
     "Edit scripts and in-file documentation"},
    {SPACE_CONSOLE,
     "CONSOLE",
     ICON_CONSOLE,
     "Python Console",
     "Interactive programmatic console for "
     "advanced editing and script development"},
    {SPACE_INFO, "INFO", ICON_INFO, "Info", "Log of operations, warnings and error messages"},
    /* Special case: Top-bar and Status-bar aren't supposed to be a regular editor for the user. */
    {SPACE_TOPBAR,
     "TOPBAR",
     ICON_NONE,
     "Top Bar",
     "Global bar at the top of the screen for "
     "global per-window settings"},
    {SPACE_STATUSBAR,
     "STATUSBAR",
     ICON_NONE,
     "Status Bar",
     "Global bar at the bottom of the "
     "screen for general status information"},

    /* Data. */
    RNA_ENUM_ITEM_HEADING(N_("Data"), nullptr),
    {SPACE_OUTLINER,
     "OUTLINER",
     ICON_OUTLINER,
     "Outliner",
     "Overview of scene graph and all available data-blocks"},
    {SPACE_PROPERTIES,
     "PROPERTIES",
     ICON_PROPERTIES,
     "Properties",
     "Edit properties of active object and related data-blocks"},
    {SPACE_FILE, "FILE_BROWSER", ICON_FILEBROWSER, "File Browser", "Browse for files and assets"},
    {SPACE_SPREADSHEET,
     "SPREADSHEET",
     ICON_SPREADSHEET,
     "Spreadsheet",
     "Explore geometry data in a table"},
    {SPACE_USERPREF,
     "PREFERENCES",
     ICON_PREFERENCES,
     "Preferences",
     "Edit persistent configuration settings"},
    {SPACE_PROJECT,
     "PROJECT",
     ICON_PROJECT,
     "Project Settings",
     "Manage the current Blender project"},
};

const Span<EnumPropertyItem> rna_enum_space_type_items = rna_enum_space_type_items_data;

static const EnumPropertyItem rna_enum_space_graph_mode_items_data[] = {
    {SIPO_MODE_ANIMATION,
     "FCURVES",
     ICON_GRAPH,
     "Graph Editor",
     "Edit animation/keyframes displayed as 2D curves"},
    {SIPO_MODE_DRIVERS,
     "DRIVERS",
     ICON_DRIVER,
     "Drivers",
     "Define and edit drivers that link properties to custom functions or other data"},
};

const Span<EnumPropertyItem> rna_enum_space_graph_mode_items =
    rna_enum_space_graph_mode_items_data;

static const EnumPropertyItem rna_enum_space_sequencer_view_type_items_data[] = {
    {SEQ_VIEW_SEQUENCE, "SEQUENCER", ICON_SEQ_SEQUENCER, "Sequencer", ""},
    {SEQ_VIEW_PREVIEW, "PREVIEW", ICON_SEQ_PREVIEW, "Preview", ""},
    {SEQ_VIEW_SEQUENCE_PREVIEW,
     "SEQUENCER_PREVIEW",
     ICON_SEQ_SPLITVIEW,
     "Sequencer & Preview",
     ""},
};

const Span<EnumPropertyItem> rna_enum_space_sequencer_view_type_items =
    rna_enum_space_sequencer_view_type_items_data;

static const EnumPropertyItem rna_enum_space_file_browse_mode_items_data[] = {
    {FILE_BROWSE_MODE_FILES,
     "FILES",
     ICON_FILEBROWSER,
     "File Browser",
     "Built-in file manager for opening, saving, and linking data"},
    {FILE_BROWSE_MODE_ASSETS,
     "ASSETS",
     ICON_ASSET_MANAGER,
     "Asset Browser",
     "Manage assets in the current file and access linked asset libraries"},
};

const Span<EnumPropertyItem> rna_enum_space_file_browse_mode_items =
    rna_enum_space_file_browse_mode_items_data;

#define SACT_ITEM_DOPESHEET \
  {SACTCONT_DOPESHEET, "DOPESHEET", ICON_ACTION, "Dope Sheet", "Edit all keyframes in scene"}
#define SACT_ITEM_ACTION \
  {SACTCONT_ACTION, \
   "ACTION", \
   ICON_OBJECT_DATA, \
   "Action Editor", \
   "Edit keyframes in active object's Object-level action"}
#define SACT_ITEM_SHAPEKEY \
  {SACTCONT_SHAPEKEY, \
   "SHAPEKEY", \
   ICON_SHAPEKEY_DATA, \
   "Shape Key Editor", \
   "Edit keyframes in active object's Shape Keys action"}
#define SACT_ITEM_GPENCIL \
  {SACTCONT_GPENCIL, \
   "GPENCIL", \
   ICON_OUTLINER_OB_GREASEPENCIL, \
   "Grease Pencil", \
   "Edit timings for all Grease Pencil sketches in file"}
#define SACT_ITEM_MASK \
  {SACTCONT_MASK, "MASK", ICON_MOD_MASK, "Mask", "Edit timings for Mask Editor splines"}
#define SACT_ITEM_CACHEFILE \
  {SACTCONT_CACHEFILE, \
   "CACHEFILE", \
   ICON_FILE, \
   "Cache File", \
   "Edit timings for Cache File data-blocks"}
#define SACT_ITEM_TIMELINE \
  {SACTCONT_TIMELINE, \
   "TIMELINE", \
   ICON_TIME, \
   "Timeline", \
   "Simple timeline view with playback controls in the header, without channel list, " \
   "side-panel, or footer"}

#ifndef RNA_RUNTIME
/* XXX: action-editor is currently for object-level only actions,
 * so show that using object-icon hint */
static const EnumPropertyItem rna_enum_space_action_mode_all_items[] = {
    SACT_ITEM_DOPESHEET,
    SACT_ITEM_ACTION,
    SACT_ITEM_SHAPEKEY,
    SACT_ITEM_GPENCIL,
    SACT_ITEM_MASK,
    SACT_ITEM_CACHEFILE,
    SACT_ITEM_TIMELINE,
};
static const EnumPropertyItem rna_enum_space_action_ui_mode_items[] = {
    SACT_ITEM_DOPESHEET,
    SACT_ITEM_ACTION,
    SACT_ITEM_SHAPEKEY,
    SACT_ITEM_GPENCIL,
    SACT_ITEM_MASK,
    SACT_ITEM_CACHEFILE,
};
#endif

static const EnumPropertyItem rna_enum_space_action_mode_items_data[] = {
    SACT_ITEM_DOPESHEET,
    SACT_ITEM_TIMELINE,
};

const Span<EnumPropertyItem> rna_enum_space_action_mode_items =
    rna_enum_space_action_mode_items_data;

#undef SACT_ITEM_DOPESHEET
#undef SACT_ITEM_ACTION
#undef SACT_ITEM_SHAPEKEY
#undef SACT_ITEM_GPENCIL
#undef SACT_ITEM_MASK
#undef SACT_ITEM_CACHEFILE
#undef SACT_ITEM_TIMELINE

#define SI_ITEM_VIEW(identifier, name, icon) \
  {SI_MODE_VIEW, identifier, icon, name, "Inspect images or render results"}
#define SI_ITEM_UV {SI_MODE_UV, "UV", ICON_UV, "UV Editor", "View and edit UVs"}
#define SI_ITEM_PAINT {SI_MODE_PAINT, "PAINT", ICON_TPAINT_HLT, "Paint", "Paint images in 2D"}
#define SI_ITEM_MASK {SI_MODE_MASK, "MASK", ICON_MOD_MASK, "Mask", "View and edit masks"}

static const EnumPropertyItem rna_enum_space_image_mode_all_items_data[] = {
    SI_ITEM_VIEW("VIEW", "View", ICON_FILE_IMAGE),
    SI_ITEM_UV,
    SI_ITEM_PAINT,
    SI_ITEM_MASK,
};

const Span<EnumPropertyItem> rna_enum_space_image_mode_all_items =
    rna_enum_space_image_mode_all_items_data;

static const EnumPropertyItem rna_enum_space_image_mode_ui_items[] = {
    SI_ITEM_VIEW("VIEW", "View", ICON_FILE_IMAGE),
    SI_ITEM_PAINT,
    SI_ITEM_MASK,
};

static const EnumPropertyItem rna_enum_space_image_render_stage_items_data[] = {
    {IMA_RENDER_STAGE_LAYERS,
     "LAYERS",
     ICON_RENDERLAYERS,
     "Layers",
     "Display render layers and passes, as rendered before compositing"},
    {IMA_RENDER_STAGE_COMPOSITOR,
     "COMPOSITOR",
     ICON_NODE_COMPOSITING,
     "Compositor",
     "Display the compositor output or a viewer node"},
    {IMA_RENDER_STAGE_SEQUENCER,
     "SEQUENCER",
     ICON_SEQUENCE,
     "Sequencer",
     "Display the sequencer output"},
};

const Span<EnumPropertyItem> rna_enum_space_image_render_stage_items =
    rna_enum_space_image_render_stage_items_data;

static const EnumPropertyItem rna_enum_space_image_subtype_items_data[] = {
    {SI_SUBTYPE_IMAGE, "IMAGE_EDITOR", ICON_IMAGE, "Image Editor", "View and edit images"},
    {SI_SUBTYPE_UV, "UV", ICON_UV, "UV Editor", "View and edit UVs"},
    {SI_SUBTYPE_RENDER_VIEWER,
     "RENDER_VIEWER",
     ICON_RENDER_STILL,
     "Render Viewer",
     "View the render result or compositor viewer of the scene"},
};

const Span<EnumPropertyItem> rna_enum_space_image_subtype_items =
    rna_enum_space_image_subtype_items_data;

#undef SI_ITEM_VIEW
#undef SI_ITEM_UV
#undef SI_ITEM_PAINT
#undef SI_ITEM_MASK

#define V3D_S3D_CAMERA_LEFT {STEREO_LEFT_ID, "LEFT", ICON_RESTRICT_RENDER_OFF, "Left", ""},
#define V3D_S3D_CAMERA_RIGHT {STEREO_RIGHT_ID, "RIGHT", ICON_RESTRICT_RENDER_OFF, "Right", ""},
#define V3D_S3D_CAMERA_S3D {STEREO_3D_ID, "S3D", ICON_CAMERA_STEREO, "3D", ""},
#ifdef RNA_RUNTIME
#  define V3D_S3D_CAMERA_VIEWS {STEREO_MONO_ID, "MONO", ICON_RESTRICT_RENDER_OFF, "Views", ""},
#endif

static const EnumPropertyItem stereo3d_camera_items[] = {
    V3D_S3D_CAMERA_LEFT V3D_S3D_CAMERA_RIGHT V3D_S3D_CAMERA_S3D};

#ifdef RNA_RUNTIME
static const EnumPropertyItem multiview_camera_items[] = {V3D_S3D_CAMERA_VIEWS V3D_S3D_CAMERA_S3D};
#endif

#undef V3D_S3D_CAMERA_LEFT
#undef V3D_S3D_CAMERA_RIGHT
#undef V3D_S3D_CAMERA_S3D
#undef V3D_S3D_CAMERA_VIEWS

/**
 * This will be split to give different items in file than in asset browsing mode, see
 * #rna_FileSelectParams_sort_method_itemf().
 */
static const EnumPropertyItem rna_enum_fileselect_params_sort_items_data[] = {
    {FILE_SORT_ALPHA, "FILE_SORT_ALPHA", ICON_NONE, "Name", "Sort the file list alphabetically"},
    {FILE_SORT_EXTENSION,
     "FILE_SORT_EXTENSION",
     ICON_NONE,
     "Extension",
     "Sort the file list by extension/type"},
    {FILE_SORT_TIME,
     "FILE_SORT_TIME",
     ICON_NONE,
     "Modified Date",
     "Sort files by modification time"},
    {FILE_SORT_SIZE, "FILE_SORT_SIZE", ICON_NONE, "Size", "Sort files by size"},
    {FILE_SORT_ASSET_CATALOG,
     "ASSET_CATALOG",
     0,
     "Asset Catalog",
     "Sort the asset list so that assets in the same catalog are kept together. Within a single "
     "catalog, assets are ordered by name. The catalogs are in order of the flattened catalog "
     "hierarchy."},
};
const Span<EnumPropertyItem> rna_enum_fileselect_params_sort_items =
    rna_enum_fileselect_params_sort_items_data;

static const EnumPropertyItem rna_enum_asset_catalog_visibility_items[] = {
    {FILE_SHOW_ASSETS_ALL_CATALOGS, "ALL", ICON_NONE, "All", "Show assets from all catalogs"},
    {FILE_SHOW_ASSETS_FROM_CATALOG,
     "CATALOG",
     ICON_NONE,
     "Catalog",
     "Show assets from the active catalog only"},
    {FILE_SHOW_ASSETS_WITHOUT_CATALOG,
     "UNASSIGNED",
     ICON_NONE,
     "Unassigned",
     "Show assets not assigned to any catalog"},
};

static const EnumPropertyItem rna_enum_fileselect_params_asset_import_method_items[] = {
    {FILE_ASSET_IMPORT_FOLLOW_PREFS,
     "FOLLOW_PREFS",
     0,
     "Follow Asset or Preferences",
     "Use the import method set in the Preferences for this asset library, don't override it "
     "for this Asset Browser"},
    {FILE_ASSET_IMPORT_LINK,
     "LINK",
     ICON_LINK_BLEND,
     "Link",
     "Import the assets as linked data-block"},
    {FILE_ASSET_IMPORT_APPEND,
     "APPEND",
     ICON_APPEND_BLEND,
     "Append",
     "Import the asset as copied data-block, with no link to the original asset data-block"},
    {FILE_ASSET_IMPORT_APPEND_REUSE,
     "APPEND_REUSE",
     ICON_APPEND_BLEND,
     "Append (Reuse Data)",
     "Import the asset as copied data-block while avoiding multiple copies of nested, "
     "typically heavy data. For example the textures of a material asset, or the mesh of an "
     "object asset, don't have to be copied every time this asset is imported. The instances of "
     "the asset share the data instead"},
    {FILE_ASSET_IMPORT_PACK,
     "PACK",
     ICON_PACKAGE,
     "Pack",
     "Import the asset as linked data-block, and pack it in the current file (ensures that it "
     "remains unchanged in case the library data is modified, is not available anymore, etc.)"},
};

static const EnumPropertyItem rna_enum_asset_access_items_data[] = {
    {int(AssetAccess::OnlineAndOffline),
     "ALL",
     0,
     "Online and Offline",
     "Show assets that are both hosted online (need downloading) and available on disk already"},
    {int(AssetAccess::OnlyOnline),
     "ONLY_ONLINE",
     0,
     "Online Only",
     "Show only assets that need downloading (requires internet access)"},
    {int(AssetAccess::OnlyOffline),
     "ONLY_OFFLINE",
     0,
     "Offline Only",
     "Show only assets that are available on disk already (no internet access needed)"},
};

const Span<EnumPropertyItem> rna_enum_asset_access_items = rna_enum_asset_access_items_data;

#ifndef RNA_RUNTIME
static const EnumPropertyItem stereo3d_eye_items[] = {
    {STEREO_LEFT_ID, "LEFT_EYE", ICON_NONE, "Left Eye"},
    {STEREO_RIGHT_ID, "RIGHT_EYE", ICON_NONE, "Right Eye"},
};
#endif

static const EnumPropertyItem display_channels_items[] = {
    {SI_USE_ALPHA,
     "COLOR_ALPHA",
     ICON_IMAGE_RGB_ALPHA,
     "Color & Alpha",
     "Display image with RGB colors and alpha transparency"},
    {0, "COLOR", ICON_IMAGE_RGB, "Color", "Display image with RGB colors"},
    {SI_SHOW_ALPHA, "ALPHA", ICON_IMAGE_ALPHA, "Alpha", "Display alpha transparency channel"},
    {SI_SHOW_ZBUF,
     "Z_BUFFER",
     ICON_IMAGE_ZDEPTH,
     "Z-Buffer",
     "Display Z-buffer associated with image (mapped from camera clip start to end)"},
    {SI_SHOW_R, "RED", ICON_RGB_RED, "Red", ""},
    {SI_SHOW_G, "GREEN", ICON_RGB_GREEN, "Green", ""},
    {SI_SHOW_B, "BLUE", ICON_RGB_BLUE, "Blue", ""},
};

static const EnumPropertyItem rna_enum_shading_type_items_data[] = {
    {OB_WIRE,
     "WIREFRAME",
     ICON_SHADING_WIRE,
     "Wireframe",
     "Display only edges of geometry without surface shading"},
    {OB_SOLID,
     "SOLID",
     ICON_SHADING_SOLID,
     "Solid",
     "Display objects with flat lighting and basic surface shading"},
    {OB_MATERIAL,
     "MATERIAL",
     ICON_SHADING_TEXTURE,
     "Material Preview",
     "Preview materials using predefined environment lights"},
    {OB_RENDER,
     "RENDERED",
     ICON_SHADING_RENDERED,
     "Rendered",
     "Preview the final scene using the active render engine"},
};

const Span<EnumPropertyItem> rna_enum_shading_type_items = rna_enum_shading_type_items_data;

static const EnumPropertyItem rna_enum_viewport_lighting_items[] = {
    {V3D_LIGHTING_STUDIO, "STUDIO", 0, "Studio", "Display using studio lighting"},
    {V3D_LIGHTING_MATCAP, "MATCAP", 0, "MatCap", "Display using matcap material and lighting"},
    {V3D_LIGHTING_FLAT, "FLAT", 0, "Flat", "Display using flat lighting"},
};

static const EnumPropertyItem rna_enum_shading_color_type_items[] = {
    {V3D_SHADING_MATERIAL_COLOR, "MATERIAL", 0, "Material", "Show material color"},
    {V3D_SHADING_OBJECT_COLOR, "OBJECT", 0, "Object", "Show object color"},
    {V3D_SHADING_RANDOM_COLOR, "RANDOM", 0, "Random", "Show random object color"},
    {V3D_SHADING_VERTEX_COLOR, "VERTEX", 0, "Attribute", "Show active color attribute"},
    {V3D_SHADING_TEXTURE_COLOR,
     "TEXTURE",
     0,
     "Texture",
     "Show the texture from the active image texture node using the active UV map coordinates"},
    {V3D_SHADING_SINGLE_COLOR, "SINGLE", 0, "Custom", "Show scene in a single custom color"},
};

static const EnumPropertyItem rna_enum_shading_wire_color_type_items[] = {
    {V3D_SHADING_SINGLE_COLOR,
     "THEME",
     0,
     "Theme",
     "Show scene wireframes with the theme's wire color"},
    {V3D_SHADING_OBJECT_COLOR, "OBJECT", 0, "Object", "Show object color on wireframe"},
    {V3D_SHADING_RANDOM_COLOR, "RANDOM", 0, "Random", "Show random object color on wireframe"},
};

static const EnumPropertyItem rna_enum_studio_light_items[] = {
    {0, "DEFAULT", 0, "Default", ""},
};

static const EnumPropertyItem rna_enum_view3dshading_render_pass_type_items[] = {
    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_RENDER_LAYER, "General"), nullptr),
    {EEVEE_RENDER_PASS_COMBINED, "COMBINED", 0, "Combined", ""},
    {EEVEE_RENDER_PASS_EMIT, "EMISSION", 0, "Emission", ""},
    {EEVEE_RENDER_PASS_ENVIRONMENT, "ENVIRONMENT", 0, "Environment", ""},
    {EEVEE_RENDER_PASS_AO, "AO", 0, "Ambient Occlusion", ""},
    {EEVEE_RENDER_PASS_SHADOW, "SHADOW", 0, "Shadow", ""},
    {EEVEE_RENDER_PASS_TRANSPARENT, "TRANSPARENT", 0, "Transparent", ""},

    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_RENDER_LAYER, "Light"), nullptr),
    {EEVEE_RENDER_PASS_DIFFUSE_LIGHT, "DIFFUSE_LIGHT", 0, "Diffuse Light", ""},
    {EEVEE_RENDER_PASS_DIFFUSE_COLOR, "DIFFUSE_COLOR", 0, "Diffuse Color", ""},
    {EEVEE_RENDER_PASS_SPECULAR_LIGHT, "SPECULAR_LIGHT", 0, "Specular Light", ""},
    {EEVEE_RENDER_PASS_SPECULAR_COLOR, "SPECULAR_COLOR", 0, "Specular Color", ""},
    {EEVEE_RENDER_PASS_TRANSMISSION_LIGHT, "TRANSMISSION_LIGHT", 0, "Transmission Light", ""},
    {EEVEE_RENDER_PASS_TRANSMISSION_COLOR, "TRANSMISSION_COLOR", 0, "Transmission Color", ""},
    {EEVEE_RENDER_PASS_VOLUME_LIGHT, "VOLUME_LIGHT", 0, "Volume Light", ""},

    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_RENDER_LAYER, "Data"), nullptr),
    {EEVEE_RENDER_PASS_POSITION, "POSITION", 0, "Position", ""},
    {EEVEE_RENDER_PASS_NORMAL, "NORMAL", 0, "Normal", ""},
    {EEVEE_RENDER_PASS_MIST, "MIST", 0, "Mist", ""},
    {EEVEE_RENDER_PASS_CRYPTOMATTE_OBJECT, "CryptoObject", 0, "CryptoObject", ""},
    {EEVEE_RENDER_PASS_CRYPTOMATTE_ASSET, "CryptoAsset", 0, "CryptoAsset", ""},
    {EEVEE_RENDER_PASS_CRYPTOMATTE_MATERIAL, "CryptoMaterial", 0, "CryptoMaterial", ""},

    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_RENDER_LAYER, "Denoising Data"), nullptr),
    {EEVEE_RENDER_PASS_DENOISING_DEPTH, "DENOISING_DEPTH", 0, "Denoising Depth", ""},
    {EEVEE_RENDER_PASS_DENOISING_NORMAL, "DENOISING_NORMAL", 0, "Denoising Normal", ""},
    {EEVEE_RENDER_PASS_DENOISING_ROUGHNESS, "DENOISING_ROUGHNESS", 0, "Denoising Roughness", ""},
    {EEVEE_RENDER_PASS_DENOISING_DIFFUSE_ALBEDO,
     "DIFFUSE_ALBEDO",
     0,
     "Denoising Diffuse Albedo",
     ""},
    {EEVEE_RENDER_PASS_DENOISING_SPECULAR_ALBEDO,
     "SPECULAR_ALBEDO",
     0,
     "Denoising Specular Albedo",
     ""},

    RNA_ENUM_ITEM_HEADING(CTX_N_(BLT_I18NCONTEXT_RENDER_LAYER, "Shader AOV"), nullptr),
    {EEVEE_RENDER_PASS_AOV, "AOV", 0, "AOV", ""},
};

static const EnumPropertyItem rna_enum_clip_editor_mode_items_data[] = {
    {SC_MODE_TRACKING, "TRACKING", ICON_ANIM_DATA, "Tracking", "Show tracking and solving tools"},
    {SC_MODE_MASKEDIT, "MASK", ICON_MOD_MASK, "Mask", "Show mask editing tools"},
};

const Span<EnumPropertyItem> rna_enum_clip_editor_mode_items =
    rna_enum_clip_editor_mode_items_data;

/**
 * Actually populated dynamically through a function,
 * but helps for contextless access (e.g. doc, i18n...).
 */
const EnumPropertyItem buttons_context_items[] = {
    {BCONTEXT_TOOL, "TOOL", ICON_TOOL_SETTINGS, "Tool", "Active Tool and Workspace settings"},
    {BCONTEXT_RENDER, "RENDER", ICON_SCENE, "Render", "Render Properties"},
    {BCONTEXT_OUTPUT, "OUTPUT", ICON_OUTPUT, "Output", "Output Properties"},
    {BCONTEXT_SCENE, "SCENE", ICON_SCENE_DATA, "Scene", "Scene Properties"},
    {BCONTEXT_VIEW_LAYER, "VIEW_LAYER", ICON_RENDER_RESULT, "View Layer", "View Layer Properties"},
    {BCONTEXT_COMPOSITOR,
     "COMPOSITOR",
     ICON_NODE_COMPOSITING,
     "Compositor & Effects",
     "Procedural scene post-processing"},
    {BCONTEXT_WORLD, "WORLD", ICON_WORLD, "World", "World Properties"},
    {BCONTEXT_COLLECTION, "COLLECTION", ICON_GROUP, "Collection", "Collection Properties"},
    {BCONTEXT_OBJECT, "OBJECT", ICON_OBJECT_DATA, "Object", "Object Properties"},
    {BCONTEXT_CONSTRAINT,
     "CONSTRAINT",
     ICON_CONSTRAINT,
     "Constraints",
     "Object Constraint Properties"},
    {BCONTEXT_MODIFIER, "MODIFIER", ICON_MODIFIER, "Modifiers", "Modifier Properties"},
    {BCONTEXT_DATA, "DATA", ICON_NONE, "Data", "Object Data Properties"},
    {BCONTEXT_BONE, "BONE", ICON_BONE_DATA, "Bone", "Bone Properties"},
    {BCONTEXT_BONE_CONSTRAINT,
     "BONE_CONSTRAINT",
     ICON_CONSTRAINT_BONE,
     "Bone Constraints",
     "Bone Constraint Properties"},
    {BCONTEXT_MATERIAL, "MATERIAL", ICON_MATERIAL, "Material", "Material Properties"},
    {BCONTEXT_TEXTURE, "TEXTURE", ICON_TEXTURE, "Texture", "Texture Properties"},
    {BCONTEXT_PARTICLE, "PARTICLES", ICON_PARTICLES, "Particles", "Particle Properties"},
    {BCONTEXT_PHYSICS, "PHYSICS", ICON_PHYSICS, "Physics", "Physics Properties"},
    {BCONTEXT_SHADERFX, "SHADERFX", ICON_SHADERFX, "Effects", "Visual Effects Properties"},
    {BCONTEXT_STRIP, "STRIP", ICON_SEQ_STRIP, "Strip", "Strip Properties"},
    {BCONTEXT_STRIP_MODIFIER,
     "STRIP_MODIFIER",
     ICON_SEQ_STRIP_MODIFIER,
     "Strip Modifiers",
     "Strip Modifier Properties"},
};

static const EnumPropertyItem fileselectparams_recursion_level_items[] = {
    {0, "NONE", 0, "None", "Only list current directory's content, with no recursion"},
    {1, "BLEND", 0, "Blend File", "List .blend files' content"},
    {2, "ALL_1", 0, "One Level", "List all sub-directories' content, one level of recursion"},
    {3, "ALL_2", 0, "Two Levels", "List all sub-directories' content, two levels of recursion"},
    {4,
     "ALL_3",
     0,
     "Three Levels",
     "List all sub-directories' content, three levels of recursion"},
};

static const EnumPropertyItem fileselectparams_display_type_items[] = {
    {FILE_VERTICALDISPLAY,
     "LIST_VERTICAL",
     ICON_LONGDISPLAY,
     "Vertical List",
     "Display files as a vertical list"},
    {FILE_HORIZONTALDISPLAY,
     "LIST_HORIZONTAL",
     ICON_SHORTDISPLAY,
     "Horizontal List",
     "Display files as a horizontal list"},
    {FILE_IMGDISPLAY, "THUMBNAIL", ICON_IMGDISPLAY, "Thumbnails", "Display files as thumbnails"},
};

static const EnumPropertyItem rna_enum_curve_display_handle_items[] = {
    {CURVE_HANDLE_NONE, "NONE", 0, "None", ""},
    {CURVE_HANDLE_SELECTED, "SELECTED", 0, "Selected", ""},
    {CURVE_HANDLE_ALL, "ALL", 0, "All", ""},
};

static const EnumPropertyItem spreadsheet_object_eval_state_items[] = {
    {SPREADSHEET_OBJECT_EVAL_STATE_EVALUATED,
     "EVALUATED",
     ICON_NONE,
     "Evaluated",
     "Use data from fully or partially evaluated object"},
    {SPREADSHEET_OBJECT_EVAL_STATE_ORIGINAL,
     "ORIGINAL",
     ICON_NONE,
     "Original",
     "Use data from original object without any modifiers applied"},
    {SPREADSHEET_OBJECT_EVAL_STATE_VIEWER_NODE,
     "VIEWER_NODE",
     ICON_NONE,
     "Viewer Node",
     "Use intermediate data from viewer node"},
};

static const EnumPropertyItem spreadsheet_table_id_type_items[] = {
    {SPREADSHEET_TABLE_ID_TYPE_GEOMETRY,
     "GEOMETRY",
     ICON_NONE,
     "Geometry",
     "Table contains geometry data"},

};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "AS_asset_representation.hh"

#  include "DNA_anim_types.h"
#  include "DNA_asset_types.h"
#  include "DNA_key_types.h"
#  include "DNA_scene_types.h"
#  include "DNA_screen_types.h"
#  include "DNA_sequence_types.h"
#  include "DNA_userdef_types.h"

#  include "BLI_index_range.hh"
#  include "BLI_math_matrix_c.hh"
#  include "BLI_math_rotation_c.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_path_utils.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_anim_data.hh"
#  include "BKE_brush.hh"
#  include "BKE_compositor.hh"
#  include "BKE_context.hh"
#  include "BKE_global.hh"
#  include "BKE_icons.hh"
#  include "BKE_idprop.hh"
#  include "BKE_image.hh"
#  include "BKE_key.hh"
#  include "BKE_layer.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_library.hh"
#  include "BKE_main.hh"
#  include "BKE_nla.hh"
#  include "BKE_node.hh"
#  include "BKE_paint.hh"
#  include "BKE_preferences.h"
#  include "BKE_render_slots.hh"
#  include "BKE_scene.hh"
#  include "BKE_scene_context.hh"
#  include "BKE_scene_runtime.hh"
#  include "BKE_screen.hh"
#  include "BKE_studiolight.h"
#  include "BKE_workspace.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"

#  include "ED_anim_api.hh"
#  include "ED_asset.hh"
#  include "ED_buttons.hh"
#  include "ED_clip.hh"
#  include "ED_fileselect.hh"
#  include "ED_image.hh"
#  include "ED_node.hh"
#  include "ED_render.hh"
#  include "ED_screen.hh"
#  include "ED_sequencer.hh"
#  include "ED_spreadsheet.hh"
#  include "ED_text.hh"
#  include "ED_transform.hh"
#  include "ED_view3d.hh"

#  include "GPU_material.hh"

#  include "IMB_imbuf_types.hh"

#  include "UI_interface.hh"
#  include "UI_view2d.hh"

#  include "SEQ_proxy.hh"
#  include "SEQ_relations.hh"

#  include "RE_engine.h"
#  include "RE_pipeline.h"

#  include "rna_screen_utils.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Private Utilities
 * \{ */

static StructRNA *rna_Space_refine(PointerRNA *ptr)
{
  SpaceLink *space = static_cast<SpaceLink *>(ptr->data);

  switch (eSpace_Type(space->spacetype)) {
    case SPACE_VIEW3D:
      return RNA_SpaceView3D;
    case SPACE_GRAPH:
      return RNA_SpaceGraphEditor;
    case SPACE_OUTLINER:
      return RNA_SpaceOutliner;
    case SPACE_PROPERTIES:
      return RNA_SpaceProperties;
    case SPACE_FILE:
      return RNA_SpaceFileBrowser;
    case SPACE_IMAGE:
      return RNA_SpaceImageEditor;
    case SPACE_INFO:
      return RNA_SpaceInfo;
    case SPACE_SEQ:
      return RNA_SpaceSequenceEditor;
    case SPACE_TEXT:
      return RNA_SpaceTextEditor;
    case SPACE_ACTION:
      return RNA_SpaceDopeSheetEditor;
    case SPACE_NLA:
      return RNA_SpaceNLA;
    case SPACE_NODE:
      return RNA_SpaceNodeEditor;
    case SPACE_CONSOLE:
      return RNA_SpaceConsole;
    case SPACE_USERPREF:
      return RNA_SpacePreferences;
    case SPACE_CLIP:
      return RNA_SpaceClipEditor;
    case SPACE_SPREADSHEET:
      return RNA_SpaceSpreadsheet;
    case SPACE_PROJECT:
      return RNA_SpaceProject;

      /* Currently no type info. */
    case SPACE_SCRIPT:
    case SPACE_EMPTY:
    case SPACE_TOPBAR:
    case SPACE_STATUSBAR:
      break;
  }

  return RNA_Space;
}

static ScrArea *rna_area_from_space(const PointerRNA *ptr)
{
  BLI_assert(RNA_struct_is_a(ptr->type, RNA_Space));
  SpaceLink *link = static_cast<SpaceLink *>(ptr->data);

  switch (GS(ptr->owner_id->name)) {
    case ID_WM: {
      const wmWindowManager *wm = id_cast<wmWindowManager *>(ptr->owner_id);
      for (const wmWindow &win : wm->windows) {
        for (ScrArea &area : win.global_areas.areabase) {
          if (BLI_findindex(&area.spacedata, link) != -1) {
            return &area;
          }
        }
      }
      break;
    }
    case ID_SCR: {
      const bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
      return BKE_screen_find_area_from_space(screen, link);
    }
    default:
      break;
  }
  BLI_assert_unreachable();
  return nullptr;
}

static void area_region_from_regiondata(bScreen *screen,
                                        void *regiondata,
                                        ScrArea **r_area,
                                        ARegion **r_region)
{
  *r_area = nullptr;
  *r_region = nullptr;

  for (ScrArea &area : screen->areabase) {
    for (ARegion &region : area.regionbase) {
      if (region.regiondata == regiondata) {
        *r_area = &area;
        *r_region = &region;
        return;
      }
    }
  }
}

static void rna_area_region_from_regiondata(PointerRNA *ptr, ScrArea **r_area, ARegion **r_region)
{
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  void *regiondata = (ptr->data);

  area_region_from_regiondata(screen, regiondata, r_area, r_region);
}

/**
 * Utility to run after a "space" property changes that determines the active tool.
 *
 * Needed when the tool is defined by a space type.
 */
static void rna_space_active_tool_reset(const PointerRNA *ptr)
{
  if (ScrArea *area = rna_area_from_space(ptr)) {
    area->runtime.tool = nullptr;
    area->runtime.is_tool_set = false;
    area->flag |= AREA_FLAG_ACTIVE_TOOL_UPDATE;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Generic Region Flag Access
 * \{ */

static bool rna_Space_bool_from_region_flag_get_by_type(PointerRNA *ptr,
                                                        const int region_type,
                                                        const eRegion_Flag region_flag)
{
  ScrArea *area = rna_area_from_space(ptr);
  ARegion *region = BKE_area_find_region_type(area, region_type);
  if (region) {
    return (region->flag & region_flag);
  }
  return false;
}

static void rna_Space_bool_from_region_flag_set_by_type(PointerRNA *ptr,
                                                        const int region_type,
                                                        const eRegion_Flag region_flag,
                                                        bool value)
{
  ScrArea *area = rna_area_from_space(ptr);
  ARegion *region = BKE_area_find_region_type(area, region_type);
  if (region && (region->alignment != RGN_ALIGN_NONE)) {
    SET_FLAG_FROM_TEST(region->flag, value, region_flag);
  }
  ED_region_tag_redraw(region);
}

static void rna_Space_bool_from_region_flag_update_by_type(bContext *C,
                                                           PointerRNA *ptr,
                                                           const int region_type,
                                                           const eRegion_Flag region_flag)
{
  ScrArea *area = rna_area_from_space(ptr);
  ARegion *region = BKE_area_find_region_type(area, region_type);
  if (region) {
    if (region_flag == RGN_FLAG_HIDDEN) {
      /* Only support animation when the area is in the current context. */
      if (region->overlap && (area == CTX_wm_area(C)) && !(U.uiflag & USER_REDUCE_MOTION) &&
          !(region->alignment & (RGN_SPLIT_SCALE_PREV | RGN_ALIGN_HIDE_WITH_PREV)))
      {
        ED_region_visibility_change_update_animated(C, area, region);
      }
      else {
        ED_region_visibility_change_update(C, area, region);
      }
    }
    else if (region_flag == RGN_FLAG_HIDDEN_BY_USER) {
      if (!(region->flag & RGN_FLAG_HIDDEN_BY_USER) != !(region->flag & RGN_FLAG_HIDDEN)) {
        ED_region_toggle_hidden(C, area, region);

        if ((region->flag & RGN_FLAG_HIDDEN_BY_USER) == 0) {
          ui::ED_area_type_hud_ensure(C, area);
        }
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Region Flag Access (Typed Callbacks)
 * \{ */

/* Header Region. */
static bool rna_Space_show_region_header_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_HEADER, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_header_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_HEADER, RGN_FLAG_HIDDEN, !value);

  /* Special case, never show the tool properties when the header is invisible. */
  bool value_for_tool_header = value;
  if (value == true) {
    ScrArea *area = rna_area_from_space(ptr);
    ARegion *region_tool_header = BKE_area_find_region_type(area, RGN_TYPE_TOOL_HEADER);
    if (region_tool_header != nullptr) {
      value_for_tool_header = !(region_tool_header->flag & RGN_FLAG_HIDDEN_BY_USER);
    }
  }
  rna_Space_bool_from_region_flag_set_by_type(
      ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN, !value_for_tool_header);
}
static void rna_Space_show_region_header_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_HEADER, RGN_FLAG_HIDDEN);
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN);
}

/* Footer Region. */
static bool rna_Space_show_region_footer_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_FOOTER, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_footer_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_FOOTER, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_footer_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_FOOTER, RGN_FLAG_HIDDEN);
}

/* Tool Header Region.
 *
 * This depends on the 'RGN_TYPE_TOOL_HEADER'
 */
static bool rna_Space_show_region_tool_header_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(
      ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN_BY_USER);
}
static void rna_Space_show_region_tool_header_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(
      ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN_BY_USER, !value);
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_tool_header_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_TOOL_HEADER, RGN_FLAG_HIDDEN);
}

/* Tools Region. */
static bool rna_Space_show_region_toolbar_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_TOOLS, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_toolbar_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_TOOLS, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_toolbar_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_TOOLS, RGN_FLAG_HIDDEN);
}

static bool rna_Space_show_region_tool_props_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_TOOL_PROPS, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_tool_props_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_TOOL_PROPS, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_tool_props_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_TOOL_PROPS, RGN_FLAG_HIDDEN);
}

/* Channels Region. */
static bool rna_Space_show_region_channels_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_CHANNELS, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_channels_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_CHANNELS, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_channels_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_CHANNELS, RGN_FLAG_HIDDEN);
}

/* UI Region */
static bool rna_Space_show_region_ui_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_UI, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_ui_set(PointerRNA *ptr, bool value)
{
  if (value) {
    ScrArea *area = rna_area_from_space(ptr);
    ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_UI);
    const float aspect = (region->v2d.flag & V2D_IS_INIT) ?
                             (BLI_rctf_size_x(&region->v2d.cur) /
                              (BLI_rcti_size_x(&region->v2d.mask) + 1)) :
                             1.0f;
    if (region->runtime->type && BKE_regiontype_uses_category_tabs(region->runtime->type) &&
        (float(region->sizex) <= (UI_PANEL_CATEGORY_MIN_WIDTH / aspect)))
    {
      /* If the region is showing only tabs, increase to full width. */
      const int new_width = region->runtime->type->prefsizex ? region->runtime->type->prefsizex :
                                                               250;
      region->sizex = short(new_width / aspect);
    }
  }
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_UI, RGN_FLAG_HIDDEN, !value);
}
static void rna_Space_show_region_ui_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_UI, RGN_FLAG_HIDDEN);
}

/* Redo (HUD) Region */
static bool rna_Space_show_region_hud_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_HUD, RGN_FLAG_HIDDEN_BY_USER);
}
static void rna_Space_show_region_hud_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_HUD, RGN_FLAG_HIDDEN_BY_USER, !value);
}
static void rna_Space_show_region_hud_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_HUD, RGN_FLAG_HIDDEN_BY_USER);
}

/* Asset Shelf Regions */
static bool rna_Space_show_region_asset_shelf_get(PointerRNA *ptr)
{
  return !rna_Space_bool_from_region_flag_get_by_type(ptr, RGN_TYPE_ASSET_SHELF, RGN_FLAG_HIDDEN);
}
static void rna_Space_show_region_asset_shelf_set(PointerRNA *ptr, bool value)
{
  rna_Space_bool_from_region_flag_set_by_type(ptr, RGN_TYPE_ASSET_SHELF, RGN_FLAG_HIDDEN, !value);
}
static int rna_Space_show_region_asset_shelf_editable(const PointerRNA *ptr, const char **r_info)
{
  ScrArea *area = rna_area_from_space(ptr);
  ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_ASSET_SHELF);

  if (!region) {
    return 0;
  }

  if (region->flag & RGN_FLAG_POLL_FAILED) {
    if (r_info) {
      *r_info = N_(
          "The asset shelf is not available in the current context (try changing the active mode "
          "or tool)");
    }
    return 0;
  }

  return PROP_EDITABLE;
}

static void rna_Space_show_region_asset_shelf_update(bContext *C, PointerRNA *ptr)
{
  rna_Space_bool_from_region_flag_update_by_type(C, ptr, RGN_TYPE_ASSET_SHELF, RGN_FLAG_HIDDEN);
  rna_Space_bool_from_region_flag_update_by_type(
      C, ptr, RGN_TYPE_ASSET_SHELF_HEADER, RGN_FLAG_HIDDEN);
}

/** \} */

static bool rna_Space_view2d_sync_get(PointerRNA *ptr)
{
  ScrArea *area;
  ARegion *region;

  area = rna_area_from_space(ptr); /* can be nullptr */
  if (area == nullptr) {
    return false;
  }

  if (area->spacetype == SPACE_CLIP) {
    region = BKE_area_find_region_type(area, RGN_TYPE_PREVIEW);
  }
  else {
    region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  }
  if (region) {
    View2D *v2d = &region->v2d;
    return (v2d->flag & V2D_VIEWSYNC_SCREEN_TIME) != 0;
  }

  return false;
}

static void rna_Space_view2d_sync_set(PointerRNA *ptr, bool value)
{
  ScrArea *area;
  ARegion *region;

  area = rna_area_from_space(ptr); /* can be nullptr */
  if (!area) {
    return;
  }

  if (!ui::view2d_area_supports_sync(area)) {
    BKE_reportf(nullptr,
                RPT_ERROR,
                "'show_locked_time' is not supported for the '%s' editor",
                area->type->name);
    return;
  }

  if (area->spacetype == SPACE_CLIP) {
    region = BKE_area_find_region_type(area, RGN_TYPE_PREVIEW);
  }
  else {
    region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  }
  if (region) {
    View2D *v2d = &region->v2d;
    if (value) {
      v2d->flag |= V2D_VIEWSYNC_SCREEN_TIME;
    }
    else {
      v2d->flag &= ~V2D_VIEWSYNC_SCREEN_TIME;
    }
  }
}

static void rna_Space_view2d_sync_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ScrArea *area;
  ARegion *region;

  area = rna_area_from_space(ptr); /* can be nullptr */
  if (area == nullptr) {
    return;
  }

  if (area->spacetype == SPACE_CLIP) {
    region = BKE_area_find_region_type(area, RGN_TYPE_PREVIEW);
  }
  else {
    region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  }

  if (region) {
    bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
    View2D *v2d = &region->v2d;

    ui::view2d_sync(screen, area, v2d, V2D_LOCK_SET);
  }
}

/* Space 3D View */
static void rna_SpaceView3D_camera_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  View3D *v3d = static_cast<View3D *>(ptr->data);
  if (v3d->scenelock && scene != nullptr) {
    wmWindowManager *wm = bmain->wm.first();

    scene->camera = v3d->camera;
    WM_windows_scene_data_sync(&wm->windows, scene);
  }
}

static void rna_SpaceView3D_use_local_camera_set(PointerRNA *ptr, bool value)
{
  View3D *v3d = static_cast<View3D *>(ptr->data);
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);

  v3d->scenelock = !value;

  if (!value) {
    const Main *bmain = screen->id.owner_bmain();
    if (!bmain) {
      return;
    }
    Scene *scene = ED_screen_scene_find(screen, bmain->wm.first());
    /* nullptr if the screen isn't in an active window (happens when setting from Python).
     * This could be moved to the update function, in that case the scene won't relate to the
     * screen so keep it working this way. */
    if (scene != nullptr) {
      v3d->camera = scene->camera;
    }
  }
}

/** The scene displayed in a window with the overlay's screen, if any. */
static Scene *rna_View3DOverlay_scene_find(const PointerRNA *ptr)
{
  const bScreen *screen = id_cast<const bScreen *>(ptr->owner_id);
  const Main *bmain = screen->id.owner_bmain();
  if (!bmain) {
    return nullptr;
  }
  return ED_screen_scene_find(screen, bmain->wm.first());
}

static float rna_View3DOverlay_wireframe_threshold_get(PointerRNA *ptr)
{
  const Scene *scene = rna_View3DOverlay_scene_find(ptr);
  return scene ? scene->display.wireframe_threshold : 1.0f;
}

static void rna_View3DOverlay_wireframe_threshold_set(PointerRNA *ptr, const float value)
{
  if (Scene *scene = rna_View3DOverlay_scene_find(ptr)) {
    if (ID_IS_EDITABLE(&scene->id)) {
      scene->display.wireframe_threshold = value;
    }
  }
}

static int rna_View3DOverlay_wireframe_threshold_editable(const PointerRNA *ptr,
                                                          const char **r_info)
{
  const Scene *scene = rna_View3DOverlay_scene_find(ptr);
  if (!scene) {
    if (r_info) {
      *r_info = N_("Scene not found");
    }
    return 0;
  }
  if (!ID_IS_EDITABLE(&scene->id)) {
    if (r_info) {
      *r_info = N_("The scene is linked from a library");
    }
    return 0;
  }
  return PROP_EDITABLE;
}

static void rna_View3DOverlay_wireframe_threshold_update(Main * /*bmain*/,
                                                         Scene * /*scene*/,
                                                         PointerRNA *ptr)
{
  if (Scene *scene = rna_View3DOverlay_scene_find(ptr)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
    WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, scene);
  }
}

static float rna_View3DOverlay_GridScaleUnit_get(PointerRNA *ptr)
{
  View3D *v3d = static_cast<View3D *>(ptr->data);
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  const Main *bmain = screen->id.owner_bmain();
  if (!bmain) {
    return 1.0f;
  }
  Scene *scene = ED_screen_scene_find(screen, bmain->wm.first());
  if (scene != nullptr) {
    return ED_view3d_grid_scale(scene, v3d, nullptr);
  }
  else {
    /* When accessed from non-active screen. */
    return 1.0f;
  }
}

static PointerRNA rna_SpaceView3D_region_3d_get(PointerRNA *ptr)
{
  View3D *v3d = static_cast<View3D *>(ptr->data);
  ScrArea *area = rna_area_from_space(ptr);
  void *regiondata = nullptr;
  if (area) {
    ARegion *region = ED_view3d_area_main_region(area, v3d);
    regiondata = region->regiondata;
  }

  return RNA_pointer_create_with_parent(*ptr, RNA_RegionView3D, regiondata);
}

static void rna_SpaceView3D_object_type_visibility_update(Main * /*bmain*/,
                                                          Scene *scene,
                                                          PointerRNA * /*ptr*/)
{
  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
}

static void rna_SpaceView3D_shading_use_compositor_update(Main * /*bmain*/,
                                                          Scene * /*scene*/,
                                                          PointerRNA * /*ptr*/)
{
  /* Nodes may display warnings when the compositor is enabled, so we need a redraw in that case,
   * and even when it gets disabled in order to potentially remove the warning. */
  WM_main_add_notifier(NC_SPACE | ND_SPACE_NODE, nullptr);
}

static void rna_SpaceView3D_retopology_update(Main * /*bmain*/, Scene *scene, PointerRNA * /*ptr*/)
{
  /* Retopology can change the visibility of active object.
   * There is no actual data change but we just notify the viewport engine to refresh and pickup
   * the new visibility. */
  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
}

static void rna_SpaceView3D_show_overlay_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  /* If Retopology is enabled, toggling overlays can change the visibility of active object. */
  const View3D *v3d = static_cast<View3D *>(ptr->data);
  if (v3d->overlay.edit_flag & V3D_OVERLAY_EDIT_RETOPOLOGY) {
    rna_SpaceView3D_retopology_update(bmain, scene, ptr);
  }
}

static void rna_SpaceView3D_region_quadviews_begin(CollectionPropertyIterator *iter,
                                                   PointerRNA *ptr)
{
  View3D *v3d = static_cast<View3D *>(ptr->data);
  ScrArea *area = rna_area_from_space(ptr);
  int i = 3;

  ARegion *region = ED_view3d_area_main_region(area, v3d);
  ListBaseT<ARegion> lb = {nullptr, nullptr};

  if (region && region->alignment == RGN_ALIGN_QSPLIT) {
    while (i-- && region) {
      region = region->prev;
    }

    if (i < 0) {
      lb.first_ = region;
    }
  }

  rna_iterator_listbase_begin(iter, ptr, &lb, nullptr);
}

static PointerRNA rna_SpaceView3D_region_quadviews_get(CollectionPropertyIterator *iter)
{
  void *regiondata = (static_cast<ARegion *>(rna_iterator_listbase_get(iter)))->regiondata;

  return RNA_pointer_create_with_parent(iter->parent, RNA_RegionView3D, regiondata);
}

static void rna_RegionView3D_quadview_update(Main * /*main*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ScrArea *area;
  ARegion *region;

  rna_area_region_from_regiondata(ptr, &area, &region);
  if (area && region && region->alignment == RGN_ALIGN_QSPLIT) {
    ED_view3d_quadview_update(area, region, false);
  }
}

/** Same as #rna_RegionView3D_quadview_update but call `clip == true`. */
static void rna_RegionView3D_quadview_clip_update(Main * /*main*/,
                                                  Scene * /*scene*/,
                                                  PointerRNA *ptr)
{
  ScrArea *area;
  ARegion *region;

  rna_area_region_from_regiondata(ptr, &area, &region);
  if (area && region && region->alignment == RGN_ALIGN_QSPLIT) {
    ED_view3d_quadview_update(area, region, true);
  }
}

static RenderEngine *rna_RegionView3D_engine_get(const PointerRNA *ptr)
{
  const RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  return rv3d->runtime->view_render ? RE_view_engine_get(rv3d->runtime->view_render) : nullptr;
}

static bool rna_RegionView3D_pause_render_get(PointerRNA *ptr)
{
  const RenderEngine *engine = rna_RegionView3D_engine_get(ptr);
  return engine && RE_engine_view_pause_get(engine);
}

static void rna_RegionView3D_pause_render_set(PointerRNA *ptr, const bool value)
{
  ScrArea *area;
  ARegion *region;
  rna_area_region_from_regiondata(ptr, &area, &region);

  if (area && region && region->alignment == RGN_ALIGN_QSPLIT) {
    /* Pause all regions in quad split. */
    for (ARegion &region_iter : area->regionbase) {
      if (region_iter.regiontype != RGN_TYPE_WINDOW) {
        continue;
      }
      const RegionView3D *rv3d = static_cast<RegionView3D *>(region_iter.regiondata);
      if (rv3d && rv3d->runtime->view_render) {
        if (RenderEngine *engine = RE_view_engine_get(rv3d->runtime->view_render)) {
          RE_engine_view_pause_set(engine, value);
        }
      }
    }
  }
  else {
    /* Pause single region. */
    if (RenderEngine *engine = rna_RegionView3D_engine_get(ptr)) {
      RE_engine_view_pause_set(engine, value);
    }
  }
}

static bool rna_RegionView3D_support_pause_render_get(PointerRNA *ptr)
{
  const RenderEngine *engine = rna_RegionView3D_engine_get(ptr);
  return engine && engine->type->view_pause && engine->type->view_resume;
}

static void rna_RegionView3D_pause_render_update(Main *bmain,
                                                 Scene * /*scene*/,
                                                 PointerRNA * /*ptr*/)
{
  ED_render_view3d_pause_notify(bmain);
}

/**
 * After the rotation changes, either clear the view axis
 * or update it not to be aligned to an axis, without this the viewport will show
 * text that doesn't match the rotation.
 */
static void rna_RegionView3D_view_rotation_set_validate_view_axis(RegionView3D *rv3d)
{
  /* Never rotate from a "User" view into an axis aligned view,
   * otherwise rotation could be aligned by accident - giving unexpected behavior. */
  if (!RV3D_VIEW_IS_AXIS(rv3d->view)) {
    return;
  }
  /* Keep this small as script authors wont expect the assigned value to change. */
  const float eps_quat = 1e-6f;
  ED_view3d_quat_to_axis_view_and_reset_quat(
      rv3d->viewquat, eps_quat, &rv3d->view, &rv3d->view_axis_roll);
}

static void rna_RegionView3D_view_location_get(PointerRNA *ptr, float *values)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  negate_v3_v3(values, rv3d->ofs);
}

static void rna_RegionView3D_view_location_set(PointerRNA *ptr, const float *values)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  negate_v3_v3(rv3d->ofs, values);
}

static void rna_RegionView3D_view_rotation_get(PointerRNA *ptr, float *values)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  invert_qt_qt(values, rv3d->viewquat);
}

static void rna_RegionView3D_view_rotation_set(PointerRNA *ptr, const float *values)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  invert_qt_qt(rv3d->viewquat, values);
  rna_RegionView3D_view_rotation_set_validate_view_axis(rv3d);
}

static void rna_RegionView3D_view_matrix_set(PointerRNA *ptr, const float *values)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  float mat[4][4];
  invert_m4_m4(mat, reinterpret_cast<float (*)[4]>(const_cast<float *>(values)));
  ED_view3d_from_m4(mat, rv3d->ofs, rv3d->viewquat, &rv3d->dist, 0.0f);
  rna_RegionView3D_view_rotation_set_validate_view_axis(rv3d);
}

static bool rna_RegionView3D_is_orthographic_side_view_get(PointerRNA *ptr)
{
  /* NOTE: only checks axis alignment, not orthographic,
   * we may deprecate the current name to reflect this. */
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  return RV3D_VIEW_IS_AXIS(rv3d->view);
}

static void rna_RegionView3D_is_orthographic_side_view_set(PointerRNA *ptr, bool value)
{
  RegionView3D *rv3d = static_cast<RegionView3D *>(ptr->data);
  const bool was_axis_view = RV3D_VIEW_IS_AXIS(rv3d->view);
  if (value) {
    /* Already axis aligned, nothing to do. */
    if (was_axis_view) {
      return;
    }
    /* Use a large value as we always want to set this to the closest axis. */
    const float eps_quat = FLT_MAX;
    ED_view3d_quat_to_axis_view_and_reset_quat(
        rv3d->viewquat, eps_quat, &rv3d->view, &rv3d->view_axis_roll);
  }
  else {
    /* Only allow changing from axis-views to user view as camera view for example
     * doesn't make sense to update. */
    if (!was_axis_view) {
      return;
    }
    rv3d->view = RV3D_VIEW_USER;
  }
}

static IDProperty **rna_View3DShading_idprops(PointerRNA *ptr)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  return &shading->prop;
}

static void rna_3DViewShading_type_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;
  if (GS(id->name) != ID_SCR) {
    return;
  }

  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  if (shading->type == OB_MATERIAL ||
      (shading->type == OB_RENDER && !BKE_scene_uses_blender_workbench(scene)))
  {
    /* When switching from workbench to render or material mode the geometry of any
     * active sculpt session needs to be recalculated. */
    for (Object &ob : bmain->objects) {
      if (ob.runtime->sculpt_session) {
        DEG_id_tag_update(&ob.id, ID_RECALC_GEOMETRY);
      }
    }
  }

  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  for (ScrArea &area : screen->areabase) {
    for (SpaceLink &sl : area.spacedata) {
      if (sl.spacetype == SPACE_VIEW3D) {
        View3D *v3d = (View3D *)&sl;
        if (&v3d->shading == shading) {
          ED_view3d_shade_update(bmain, v3d, &area);
          return;
        }
      }
    }
  }
}

static Scene *rna_3DViewShading_scene(PointerRNA *ptr)
{
  /* Get scene, depends if using 3D view or OpenGL render settings. */
  ID *id = ptr->owner_id;
  if (GS(id->name) == ID_SCE) {
    return id_cast<Scene *>(id);
  }
  else if (GS(id->name) == ID_WM) {
    /* For XR shading settings. */
    return nullptr;
  }
  else {
    bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
    const Main *bmain = screen->id.owner_bmain();
    if (!bmain) {
      return nullptr;
    }
    return WM_windows_scene_get_from_screen(bmain->wm.first(), screen);
  }
}

static ViewLayer *rna_3DViewShading_view_layer(PointerRNA *ptr)
{
  /* Get scene, depends if using 3D view or OpenGL render settings. */
  ID *id = ptr->owner_id;
  if (GS(id->name) == ID_SCE) {
    return nullptr;
  }
  else if (GS(id->name) == ID_WM) {
    /* For XR shading settings. */
    return nullptr;
  }
  else {
    bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
    const Main *bmain = screen->id.owner_bmain();
    if (!bmain) {
      return nullptr;
    }
    return WM_windows_view_layer_get_from_screen(bmain->wm.first(), screen);
  }
}

static int rna_3DViewShading_type_get(PointerRNA *ptr)
{
  /* Available shading types depend on render engine. */
  Scene *scene = rna_3DViewShading_scene(ptr);
  RenderEngineType *type = (scene) ? RE_engines_find(scene->r.engine) : nullptr;
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);

  if (scene == nullptr || BKE_scene_uses_blender_eevee(scene)) {
    return shading->type;
  }
  else if (BKE_scene_uses_blender_workbench(scene)) {
    return (shading->type == OB_MATERIAL) ? int(OB_SOLID) : shading->type;
  }
  else {
    if (shading->type == OB_RENDER && !(type && type->view_draw)) {
      return OB_MATERIAL;
    }
    else {
      return shading->type;
    }
  }
}

static void rna_3DViewShading_type_set(PointerRNA *ptr, int value)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  if (value != shading->type && value == OB_RENDER) {
    shading->prev_type = shading->type;
  }
  shading->type = eDrawType(value);
}

static Span<EnumPropertyItem> rna_3DViewShading_type_itemf(bContext * /*C*/,
                                                           PointerRNA *ptr,
                                                           PropertyRNA * /*prop*/,
                                                           Vector<EnumPropertyItem> &r_items)
{
  Scene *scene = rna_3DViewShading_scene(ptr);
  RenderEngineType *type = (scene) ? RE_engines_find(scene->r.engine) : nullptr;

  RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_WIRE);
  RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_SOLID);

  if (scene == nullptr || BKE_scene_uses_blender_eevee(scene)) {
    RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_MATERIAL);
    RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_RENDER);
  }
  else if (BKE_scene_uses_blender_workbench(scene)) {
    RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_RENDER);
  }
  else {
    RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_MATERIAL);
    if (type && type->view_draw) {
      RNA_enum_items_add_value(r_items, rna_enum_shading_type_items, OB_RENDER);
    }
  }

  return r_items;
}

/* Shading.selected_studio_light */
static PointerRNA rna_View3DShading_selected_studio_light_get(PointerRNA *ptr)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  StudioLight *sl;
  if (shading->type == OB_SOLID && shading->light == V3D_LIGHTING_MATCAP) {
    sl = BKE_studiolight_find(shading->matcap, STUDIOLIGHT_TYPE_MATCAP);
  }
  else if (shading->type == OB_SOLID && shading->light == V3D_LIGHTING_STUDIO) {
    sl = BKE_studiolight_find(shading->studio_light, STUDIOLIGHT_TYPE_STUDIO);
  }
  else {
    /* OB_MATERIAL and OB_RENDER */
    sl = BKE_studiolight_find(shading->lookdev_light, STUDIOLIGHT_TYPE_WORLD);
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_StudioLight, sl);
}

/* shading.light */
static void rna_View3DShading_studio_light_get_storage(View3DShading *shading,
                                                       char **dna_storage,
                                                       int *flag)
{
  *dna_storage = shading->studio_light;

  *flag = STUDIOLIGHT_TYPE_STUDIO;
  if (shading->type == OB_SOLID) {
    if (shading->light == V3D_LIGHTING_MATCAP) {
      *flag = STUDIOLIGHT_TYPE_MATCAP;
      *dna_storage = shading->matcap;
    }
  }
  else {
    *flag = STUDIOLIGHT_TYPE_WORLD;
    *dna_storage = shading->lookdev_light;
  }
}

static int rna_View3DShading_studio_light_get(PointerRNA *ptr)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  char *dna_storage;
  int flag;

  rna_View3DShading_studio_light_get_storage(shading, &dna_storage, &flag);
  StudioLight *sl = BKE_studiolight_find(dna_storage, flag);
  if (sl) {
    BLI_strncpy(dna_storage, sl->name, FILE_MAXFILE);
    return sl->index;
  }
  else {
    return 0;
  }
}

static void rna_View3DShading_studio_light_set(PointerRNA *ptr, int value)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  char *dna_storage;
  int flag;

  rna_View3DShading_studio_light_get_storage(shading, &dna_storage, &flag);
  StudioLight *sl = BKE_studiolight_findindex(value, flag);
  if (sl) {
    BLI_strncpy(dna_storage, sl->name, FILE_MAXFILE);
  }
}

static Span<EnumPropertyItem> rna_View3DShading_studio_light_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);

  if (shading->type == OB_SOLID && shading->light == V3D_LIGHTING_MATCAP) {
    const int flags = (STUDIOLIGHT_EXTERNAL_FILE | STUDIOLIGHT_TYPE_MATCAP);

    const ListBaseT<StudioLight> &studio_lights = BKE_studiolight_listbase();
    for (const StudioLight &sl : studio_lights) {
      int icon_id = (shading->flag & V3D_SHADING_MATCAP_FLIP_X) ? sl.icon_id_matcap_flipped :
                                                                  sl.icon_id_matcap;
      if ((sl.flag & flags) == flags) {
        EnumPropertyItem tmp = {sl.index, sl.name, icon_id, sl.name, ""};
        r_items.append(tmp);
      }
    }
  }
  else {
    const ListBaseT<StudioLight> &studio_lights = BKE_studiolight_listbase();
    for (const StudioLight &sl : studio_lights) {
      int icon_id = sl.icon_id_irradiance;
      bool show_studiolight = false;

      if (sl.flag & STUDIOLIGHT_INTERNAL) {
        /* always show internal lights for solid */
        if (shading->type == OB_SOLID) {
          show_studiolight = true;
        }
      }
      else {
        switch (shading->type) {
          case OB_SOLID:
          case OB_TEXTURE:
            show_studiolight = ((sl.flag & STUDIOLIGHT_TYPE_STUDIO) != 0);
            break;

          case OB_MATERIAL:
          case OB_RENDER:
            show_studiolight = ((sl.flag & STUDIOLIGHT_TYPE_WORLD) != 0);
            icon_id = sl.icon_id_radiance;
            break;

          case OB_BOUNDBOX:
          case OB_WIRE:
            break;
        }
      }

      if (show_studiolight) {
        EnumPropertyItem tmp = {sl.index, sl.name, icon_id, sl.name, ""};
        r_items.append(tmp);
      }
    }
  }

  return r_items;
}

static Span<EnumPropertyItem> rna_3DViewShading_render_pass_itemf(
    bContext *C, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  if (C == nullptr) {
    return rna_enum_dummy_NULL_items;
  }

  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);

  const bool aov_available = BKE_view_layer_has_valid_aov(view_layer);
  const bool eevee_active = STREQ(scene->r.engine, "BLENDER_EEVEE");

  EnumPropertyItem aov_template;
  for (const EnumPropertyItem &item_ref : rna_enum_view3dshading_render_pass_type_items) {
    const EnumPropertyItem *item = &item_ref;
    if (item->value == EEVEE_RENDER_PASS_AOV) {
      aov_template.value = item->value;
      aov_template.icon = 0;
      aov_template.description = item->description;
      for (ViewLayerAOV &aov : view_layer->aovs) {
        if ((aov.flag & AOV_CONFLICT) != 0) {
          continue;
        }
        aov_template.name = aov.name;
        aov_template.identifier = aov.name;
        r_items.append(aov_template);
        aov_template.value++;
      }
    }
    else if (ELEM(item->value,
                  EEVEE_RENDER_PASS_CRYPTOMATTE_OBJECT,
                  EEVEE_RENDER_PASS_CRYPTOMATTE_ASSET,
                  EEVEE_RENDER_PASS_CRYPTOMATTE_MATERIAL) &&
             !eevee_active)
    {
    }
    else if (!aov_available && STREQ(item->name, "Shader AOV")) {
      /* Don't add Shader AOV submenu when there are no AOVs defined. */
    }
    else {
      r_items.append(*item);
    }
  }

  return r_items;
}
static int rna_3DViewShading_render_pass_get(PointerRNA *ptr)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  eViewLayerEEVEEPassType result = eViewLayerEEVEEPassType(shading->render_pass);
  ViewLayer *view_layer = rna_3DViewShading_view_layer(ptr);

  if (result == EEVEE_RENDER_PASS_AOV) {
    if (!view_layer) {
      return EEVEE_RENDER_PASS_COMBINED;
    }
    const int aov_index = BLI_findstringindex(
        &view_layer->aovs, shading->aov_name, offsetof(ViewLayerAOV, name));
    if (aov_index == -1) {
      return EEVEE_RENDER_PASS_COMBINED;
    }
    return result + aov_index;
  }

  return result;
}

static void rna_3DViewShading_render_pass_set(PointerRNA *ptr, int value)
{
  View3DShading *shading = static_cast<View3DShading *>(ptr->data);
  ViewLayer *view_layer = rna_3DViewShading_view_layer(ptr);
  shading->aov_name[0] = 0;

  if ((value & EEVEE_RENDER_PASS_AOV) != 0) {
    if (!view_layer) {
      shading->render_pass = EEVEE_RENDER_PASS_COMBINED;
      return;
    }
    const int aov_index = value & ~EEVEE_RENDER_PASS_AOV;
    ViewLayerAOV *aov = static_cast<ViewLayerAOV *>(BLI_findlink(&view_layer->aovs, aov_index));
    if (!aov) {
      /* AOV not found, cannot select AOV. */
      shading->render_pass = EEVEE_RENDER_PASS_COMBINED;
      return;
    }

    shading->render_pass = EEVEE_RENDER_PASS_AOV;
    STRNCPY(shading->aov_name, aov->name);
  }
  else {
    shading->render_pass = value;
  }
}

static void rna_SpaceView3D_use_local_collections_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  View3D *v3d = static_cast<View3D *>(ptr->data);

  if (ED_view3d_local_collections_set(bmain, v3d)) {
    BKE_layer_collection_local_sync(*bmain, scene, view_layer, v3d);
    DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  }
}

static Span<EnumPropertyItem> rna_SpaceView3D_stereo3d_camera_itemf(
    bContext *C,
    PointerRNA * /*ptr*/,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  Scene *scene = (C) ? CTX_data_scene(C) : nullptr;

  if (scene && scene->r.views_format == SCE_VIEWS_FORMAT_MULTIVIEW) {
    return multiview_camera_items;
  }
  else {
    return stereo3d_camera_items;
  }
}

static void rna_SpaceView3D_mirror_xr_session_update(Main *main,
                                                     Scene * /*scene*/,
                                                     PointerRNA *ptr)
{
#  ifdef WITH_XR_OPENXR
  const wmWindowManager *wm = main->wm.first();

  /* Handle mirror toggling while there is a session already. */
  if (WM_xr_session_exists(&wm->xr)) {
    const View3D *v3d = static_cast<const View3D *>(ptr->data);
    const ScrArea *area = rna_area_from_space(ptr);
    ED_view3d_xr_mirror_update(area, v3d, v3d->flag & V3D_XR_SESSION_MIRROR);
  }

#  else
  UNUSED_VARS(main, ptr);
#  endif
}

static int rna_SpaceView3D_icon_from_show_object_viewport_get(PointerRNA *ptr)
{
  const View3D *v3d = static_cast<View3D *>(ptr->data);
  return rna_object_type_visibility_icon_get_common(v3d->object_type_exclude_viewport,
                                                    &v3d->object_type_exclude_select);
}

static std::optional<std::string> rna_View3DShading_path(const PointerRNA *ptr)
{
  if (GS(ptr->owner_id->name) == ID_SCE) {
    return "display.shading";
  }
  else if (GS(ptr->owner_id->name) == ID_SCR) {
    const bScreen *screen = reinterpret_cast<bScreen *>(ptr->owner_id);
    const View3DShading *shading = static_cast<View3DShading *>(ptr->data);

    for (const auto [area_index, area] : screen->areabase.enumerate()) {
      for (const auto [space_index, sl] : area.spacedata.enumerate()) {
        if (sl.spacetype == SPACE_VIEW3D) {
          const View3D *v3d = reinterpret_cast<const View3D *>(&sl);
          if (&v3d->shading == shading) {
            return fmt::format("areas[{}].spaces[{}].shading", area_index, space_index);
          }
        }
      }
    }
  }

  return "shading";
}

static PointerRNA rna_SpaceView3D_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_View3DOverlay, ptr->data);
}

static std::optional<std::string> rna_View3DOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "overlay");
}

/* Space Image Editor */

static PointerRNA rna_SpaceImage_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SpaceImageOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceImageOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "overlay");
}

static std::optional<std::string> rna_SpaceUVEditor_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "uv_editor");
}

static PointerRNA rna_SpaceImageEditor_uvedit_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SpaceUVEditor, ptr->data);
}

static void rna_SpaceImageEditor_viewer_tag_update(SpaceImage *sima)
{
  /* Run the compositor when the viewer becomes visible, to create and fill the viewer image. */
  if ((sima->flag & SI_RENDER_VIEWER) && sima->iuser.render_stage == IMA_RENDER_STAGE_COMPOSITOR &&
      sima->render_display_compositor == SI_RENDER_DISPLAY_COMPOSITOR_ACTIVE_VIEWER &&
      sima->iuser_scene)
  {
    DEG_id_tag_update(&sima->iuser_scene->id, ID_RECALC_COMPOSITOR);
  }
}

static void rna_SpaceImageEditor_mode_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (sima->iuser_scene == nullptr) {
    sima->iuser_scene = scene;
  }
  rna_SpaceImageEditor_viewer_tag_update(sima);

  if (scene != nullptr) {
    ED_space_image_paint_update(bmain, bmain->wm.first(), scene);
  }

  /* The mode defines the tool. */
  rna_space_active_tool_reset(ptr);
}

static Span<EnumPropertyItem> rna_SpaceImageEditor_ui_mode_itemf(bContext * /*C*/,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 Vector<EnumPropertyItem> &r_items)
{
  const SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (!(sima->flag & SI_RENDER_VIEWER)) {
    return rna_enum_space_image_mode_ui_items;
  }

  /* Painting is not supported in the Render Viewer. */
  RNA_enum_items_add_value(r_items, rna_enum_space_image_mode_ui_items, SI_MODE_VIEW);
  RNA_enum_items_add_value(r_items, rna_enum_space_image_mode_ui_items, SI_MODE_MASK);
  return r_items;
}

static void rna_SpaceImageEditor_render_viewer_update(Main * /*bmain*/,
                                                      Scene *scene,
                                                      PointerRNA *ptr)
{
  SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (sima->iuser_scene == nullptr) {
    sima->iuser_scene = scene;
  }
  rna_SpaceImageEditor_viewer_tag_update(sima);
}

static bool rna_SpaceImageEditor_has_composite(const Scene *scene)
{
  return scene && (bke::compositor::is_enabled(*scene, bke::compositor::ExecutionMode::Render) ||
                   bke::compositor::is_enabled(*scene, bke::compositor::ExecutionMode::Preview));
}

static bool rna_SpaceImageEditor_has_sequencer(const Scene *sequencer_scene)
{
  return sequencer_scene && sequencer_scene->ed && sequencer_scene->ed->seqbase.first();
}

/* Rendering a scene that uses the sequencer renders only its strips, so it has no other stages. */
static bool rna_SpaceImageEditor_uses_sequencer(Scene *scene)
{
  return scene && RE_seq_render_active(scene, &scene->r);
}

static int rna_SpaceImageEditor_render_stage_get(PointerRNA *ptr)
{
  return BKE_image_space_render_stage(ptr->data_as<SpaceImage>());
}

static void rna_SpaceImageEditor_render_stage_set(PointerRNA *ptr, const int value)
{
  ptr->data_as<SpaceImage>()->iuser.render_stage = eImageRenderStage(value);
}

static bool rna_SpaceImageEditor_has_render_stages_get(PointerRNA *ptr)
{
  /* The stage menu is shown unless render layers are the only stage. */
  const SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (sima->iuser.render_stage == IMA_RENDER_STAGE_SEQUENCER) {
    return true;
  }

  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  const Main *bmain = screen->id.owner_bmain();
  const wmWindow *win = bmain ? ED_screen_window_find(screen, bmain->wm.first()) : nullptr;
  if (win == nullptr) {
    return false;
  }

  Scene *scene = WM_window_get_active_scene(win);
  const WorkSpace *workspace = WM_window_get_active_workspace(win);
  return rna_SpaceImageEditor_uses_sequencer(scene) || rna_SpaceImageEditor_has_composite(scene) ||
         rna_SpaceImageEditor_has_sequencer(workspace ? workspace->sequencer_scene : nullptr);
}

static Span<EnumPropertyItem> rna_SpaceImageEditor_render_stage_itemf(
    bContext *C, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  if (C == nullptr) {
    return rna_enum_space_image_render_stage_items;
  }

  const SpaceImage *sima = ptr->data_as<SpaceImage>();

  if (rna_SpaceImageEditor_uses_sequencer(CTX_data_scene(C))) {
    RNA_enum_items_add_value(
        r_items, rna_enum_space_image_render_stage_items, IMA_RENDER_STAGE_SEQUENCER);
    return r_items;
  }

  RNA_enum_items_add_value(
      r_items, rna_enum_space_image_render_stage_items, IMA_RENDER_STAGE_LAYERS);

  /* Only offer the composite when the scene has compositing. */
  if (rna_SpaceImageEditor_has_composite(CTX_data_scene(C)) ||
      BKE_image_space_render_stage(sima) == IMA_RENDER_STAGE_COMPOSITOR)
  {
    RNA_enum_items_add_value(
        r_items, rna_enum_space_image_render_stage_items, IMA_RENDER_STAGE_COMPOSITOR);
  }

  /* Only offer the sequencer output when there is a sequencer scene with strips. */
  if (rna_SpaceImageEditor_has_sequencer(CTX_data_sequencer_scene(C)) ||
      sima->iuser.render_stage == IMA_RENDER_STAGE_SEQUENCER)
  {
    RNA_enum_items_add_value(
        r_items, rna_enum_space_image_render_stage_items, IMA_RENDER_STAGE_SEQUENCER);
  }

  return r_items;
}

static int rna_SpaceImageEditor_render_display_compositor_get(PointerRNA *ptr)
{
  const SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (sima->iuser_scene && !BKE_render_slot_active_in_renderer(sima->iuser_scene)) {
    return SI_RENDER_DISPLAY_COMPOSITOR_OUTPUT;
  }
  return sima->render_display_compositor;
}

static void rna_SpaceImageEditor_render_display_compositor_set(PointerRNA *ptr, const int value)
{
  ptr->data_as<SpaceImage>()->render_display_compositor = eSpaceImage_RenderDisplayCompositor(
      value);
}

static Image *rna_SpaceImageEditor_render_image_get(const SpaceImage *sima)
{
  if (!(sima->flag & SI_RENDER_VIEWER) || sima->iuser_scene == nullptr) {
    return nullptr;
  }
  return BKE_image_scene_render_get(sima->iuser_scene);
}

/* Scene with the render slots shown in the Render Viewer. */
static Scene *rna_SpaceImageEditor_render_slot_scene_get(const SpaceImage *sima)
{
  return (sima->flag & SI_RENDER_VIEWER) ? sima->iuser_scene : nullptr;
}

static int rna_SpaceImageEditor_render_slot_get(PointerRNA *ptr)
{
  const Scene *scene = rna_SpaceImageEditor_render_slot_scene_get(ptr->data_as<SpaceImage>());
  return (scene) ? BKE_render_slot_active_index(scene) : 0;
}

static void rna_SpaceImageEditor_render_slot_set(PointerRNA *ptr, const int value)
{
  Scene *scene = rna_SpaceImageEditor_render_slot_scene_get(ptr->data_as<SpaceImage>());
  if (scene && value >= 0 && value < BKE_render_slots_num(scene)) {
    BKE_render_slot_set_active(scene, value);
  }
}

static void rna_SpaceImageEditor_render_slot_update(Main * /*bmain*/,
                                                    Scene * /*scene*/,
                                                    PointerRNA *ptr)
{
  Image *ima = rna_SpaceImageEditor_render_image_get(ptr->data_as<SpaceImage>());
  if (ima) {
    WM_main_add_notifier(NC_IMAGE | ND_DRAW, ima);
  }
}

static Span<EnumPropertyItem> rna_SpaceImageEditor_render_slot_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  Scene *scene = rna_SpaceImageEditor_render_slot_scene_get(ptr->data_as<SpaceImage>());
  if (scene == nullptr) {
    return rna_enum_dummy_NULL_items;
  }

  /* Separators between still renders, snapshots and the animation slot. */
  int prev_group = -1;
  for (const auto [index, slot] : scene->runtime->render_slots.list.enumerate()) {
    const int group = (slot.flag & RENDER_SLOT_ANIMATION) ? 2 :
                      (slot.flag & RENDER_SLOT_SNAPSHOT)  ? 1 :
                                                            0;
    if (prev_group != -1 && group != prev_group) {
      r_items.append(RNA_ENUM_ITEM_SEPR);
    }
    prev_group = group;

    EnumPropertyItem item = {};
    item.value = int(index);
    item.identifier = slot.name;
    item.name = slot.name;
    item.icon = (group == 2) ? ICON_RENDER_ANIMATION :
                (group == 1) ? ICON_RENDER_SNAPSHOT :
                (index == 0) ? ICON_RENDER_STILL :
                               ICON_BLANK1;
    r_items.append(item);
  }

  return r_items;
}

static void rna_SpaceImageEditor_show_stereo_set(PointerRNA *ptr, bool value)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);

  if (value) {
    sima->iuser.flag |= IMA_SHOW_STEREO;
  }
  else {
    sima->iuser.flag &= ~IMA_SHOW_STEREO;
  }
}

static bool rna_SpaceImageEditor_show_stereo_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  return (sima->iuser.flag & IMA_SHOW_STEREO) != 0;
}

static void rna_SpaceImageEditor_show_sequencer_scene_set(PointerRNA *ptr, bool value)
{
  /* The sequencer scene is shown in the sequence stage of the Render Viewer. */
  SpaceImage *sima = ptr->data_as<SpaceImage>();
  if (value) {
    sima->iuser.render_stage = IMA_RENDER_STAGE_SEQUENCER;
  }
  else if (sima->iuser.render_stage == IMA_RENDER_STAGE_SEQUENCER) {
    sima->iuser.render_stage = IMA_RENDER_STAGE_COMPOSITOR;
  }
}

static bool rna_SpaceImageEditor_show_sequencer_scene_get(PointerRNA *ptr)
{
  SpaceImage *sima = ptr->data_as<SpaceImage>();
  return sima->iuser.render_stage == IMA_RENDER_STAGE_SEQUENCER;
}

static bool rna_SpaceImageEditor_show_paint_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  return ED_space_image_show_paint(sima);
}

static bool rna_SpaceImageEditor_show_uvedit_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  const Main *bmain = screen->id.owner_bmain();
  if (!bmain) {
    return false;
  }
  Object *obedit = nullptr;
  wmWindow *win = ED_screen_window_find(screen, bmain->wm.first());
  if (win != nullptr) {
    Scene *scene = WM_window_get_active_scene(win);
    ViewLayer *view_layer = WM_window_get_active_view_layer(win);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    obedit = BKE_view_layer_edit_object_get(view_layer);
  }
  return ED_space_image_show_uvedit(sima, obedit);
}

static bool rna_SpaceImageEditor_show_maskedit_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);
  const Main *bmain = screen->id.owner_bmain();
  if (!bmain) {
    return false;
  }
  Object *obedit = nullptr;
  wmWindow *win = ED_screen_window_find(screen, bmain->wm.first());
  if (win != nullptr) {
    Scene *scene = WM_window_get_active_scene(win);
    ViewLayer *view_layer = WM_window_get_active_view_layer(win);
    BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
    obedit = BKE_view_layer_edit_object_get(view_layer);
  }
  return ED_space_image_check_show_maskedit(sima, obedit);
}

static PointerRNA rna_SpaceImageEditor_image_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  Image *ima = ED_space_image(sima);
  return RNA_id_pointer_create(ima ? &ima->id : nullptr);
}

static void rna_SpaceImageEditor_image_set(PointerRNA *ptr,
                                           PointerRNA value,
                                           ReportList * /*reports*/)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  const eSpaceImage_Mode mode_prev = sima->mode;
  ED_space_image_set(
      ptr->owner_id->owner_bmain_for_write(), sima, static_cast<Image *>(value.data), false);

  /* Assigning a render result, viewer or regular image switches between Render Viewer and Image
   * Editor, which can change the mode and thereby the tool. */
  if (sima->mode != mode_prev) {
    rna_space_active_tool_reset(ptr);
  }
}

static void rna_SpaceImageEditor_mask_set(PointerRNA *ptr,
                                          PointerRNA value,
                                          ReportList * /*reports*/)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);

  ED_space_image_set_mask(nullptr, sima, static_cast<Mask *>(value.data));
}

static Span<EnumPropertyItem> rna_SpaceImageEditor_display_channels_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  ibuf = ED_space_image_acquire_buffer(sima, &lock, 0, false);
  int mask = ED_space_image_get_display_channel_mask(ibuf);
  ED_space_image_release_buffer(sima, ibuf, lock);

  if (mask & SI_USE_ALPHA) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_USE_ALPHA);
  }
  RNA_enum_items_add_value(r_items, display_channels_items, 0);
  if (mask & SI_SHOW_ALPHA) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_SHOW_ALPHA);
  }
  if (mask & SI_SHOW_ZBUF) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_SHOW_ZBUF);
  }
  if (mask & SI_SHOW_R) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_SHOW_R);
  }
  if (mask & SI_SHOW_G) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_SHOW_G);
  }
  if (mask & SI_SHOW_B) {
    RNA_enum_items_add_value(r_items, display_channels_items, SI_SHOW_B);
  }

  return r_items;
}

static int rna_SpaceImageEditor_display_channels_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  ibuf = ED_space_image_acquire_buffer(sima, &lock, 0, false);
  int mask = ED_space_image_get_display_channel_mask(ibuf);
  ED_space_image_release_buffer(sima, ibuf, lock);

  return sima->flag & mask;
}

static void rna_SpaceImageEditor_zoom_get(PointerRNA *ptr, float *values)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  ScrArea *area;
  ARegion *region;

  values[0] = values[1] = 1;

  /* Find #ARegion. */
  area = rna_area_from_space(ptr); /* can be nullptr */
  region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  if (region) {
    ED_space_image_get_zoom(sima, region, &values[0], &values[1]);
  }
}

static float rna_SpaceImageEditor_zoom_percentage_get(PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  return sima->zoom * 100.0f;
}

static void rna_SpaceImageEditor_zoom_percentage_set(PointerRNA *ptr, const float value)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  sima->zoom = value / 100.0f;
}

static void rna_SpaceImageEditor_cursor_location_get(PointerRNA *ptr, float *values)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);

  if (sima->flag & SI_COORDFLOATS) {
    copy_v2_v2(values, sima->cursor);
  }
  else {
    int w, h;
    ED_space_image_get_size(sima, &w, &h);

    values[0] = sima->cursor[0] * w;
    values[1] = sima->cursor[1] * h;
  }
}

static void rna_SpaceImageEditor_cursor_location_set(PointerRNA *ptr, const float *values)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);

  if (sima->flag & SI_COORDFLOATS) {
    copy_v2_v2(sima->cursor, values);
  }
  else {
    int w, h;
    ED_space_image_get_size(sima, &w, &h);

    sima->cursor[0] = values[0] / w;
    sima->cursor[1] = values[1] / h;
  }
}

static void rna_SpaceImageEditor_image_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  rna_SpaceImageEditor_viewer_tag_update(sima);
}

static void rna_SpaceImageEditor_scopes_update(bContext *C, PointerRNA *ptr)
{
  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);
  ImBuf *ibuf;
  void *lock;

  /* TODO(lukas): Support tiles in scopes? */
  ibuf = ED_space_image_acquire_buffer(sima, &lock, 0, true);
  if (ibuf) {
    ED_space_image_scopes_update(C, sima, ibuf, true);
    WM_main_add_notifier(NC_IMAGE, ED_space_image(sima));
  }
  ED_space_image_release_buffer(sima, ibuf, lock);
}

static Span<EnumPropertyItem> rna_SpaceImageEditor_pivot_itemf(
    bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  static const EnumPropertyItem pivot_items[] = {
      {V3D_AROUND_CENTER_BOUNDS,
       "BOUNDING_BOX_CENTER",
       ICON_PIVOT_BOUNDBOX,
       "Bounding Box Center",
       ""},
      {V3D_AROUND_CENTER_MEDIAN, "MEDIAN_POINT", ICON_PIVOT_MEDIAN, "Median Point", ""},
      {V3D_AROUND_CURSOR, "CURSOR", ICON_PIVOT_CURSOR, "2D Cursor", ""},
      {V3D_AROUND_LOCAL_ORIGINS,
       "INDIVIDUAL_ORIGINS",
       ICON_PIVOT_INDIVIDUAL,
       "Individual Origins",
       "Pivot around each selected island's own median point"},
  };

  SpaceImage *sima = static_cast<SpaceImage *>(ptr->data);

  if (sima->mode == SI_MODE_PAINT) {
    return rna_enum_transform_pivot_full_items;
  }
  else {
    return pivot_items;
  }
}

static void rna_SpaceUVEditor_tile_grid_shape_set(PointerRNA *ptr, const int *values)
{
  SpaceImage *data = static_cast<SpaceImage *>(ptr->data);

  int clamp[2] = {10, 100};
  for (int i = 0; i < 2; i++) {
    data->tile_grid_shape[i] = std::clamp(values[i], 1, clamp[i]);
  }
}

static void rna_SpaceUVEditor_custom_grid_subdiv_set(PointerRNA *ptr, const int *values)
{
  SpaceImage *data = static_cast<SpaceImage *>(ptr->data);

  for (int i = 0; i < 2; i++) {
    data->custom_grid_subdiv[i] = std::clamp(values[i], 1, 5000);
  }
}

/* Space Text Editor */

static void rna_SpaceTextEditor_word_wrap_set(PointerRNA *ptr, bool value)
{
  SpaceText *st = static_cast<SpaceText *>(ptr->data);

  st->wordwrap = value;
  st->left = 0;
}

static void rna_SpaceTextEditor_text_set(PointerRNA *ptr,
                                         PointerRNA value,
                                         ReportList * /*reports*/)
{
  SpaceText *st = static_cast<SpaceText *>(ptr->data);

  st->text = static_cast<Text *>(value.data);
  if (st->text != nullptr) {
    id_us_ensure_real(reinterpret_cast<ID *>(st->text));
  }

  ScrArea *area = rna_area_from_space(ptr);
  if (area) {
    ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
    if (region) {
      ED_space_text_scroll_to_cursor(st, region, true);
    }
  }
}

static bool rna_SpaceTextEditor_text_is_syntax_highlight_supported(SpaceText *space)
{
  return ED_text_is_syntax_highlight_supported(space->text);
}

static void rna_SpaceTextEditor_updateEdited(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  SpaceText *st = static_cast<SpaceText *>(ptr->data);

  if (st->text) {
    WM_main_add_notifier(NC_TEXT | NA_EDITED, st->text);
  }
}

static int rna_SpaceTextEditor_visible_lines_get(PointerRNA *ptr)
{
  const SpaceText *st = static_cast<SpaceText *>(ptr->data);
  return ED_space_text_visible_lines_get(st);
}

/* Space Properties */

static StructRNA *rna_SpaceProperties_pin_id_typef(PointerRNA *ptr)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  if (sbuts->pinid) {
    return ID_code_to_RNA_type(GS(sbuts->pinid->name));
  }

  return RNA_ID;
}

static void rna_SpaceProperties_pin_id_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);
  ID *id = sbuts->pinid;

  if (id == nullptr) {
    sbuts->flag &= ~SB_PIN_CONTEXT;
    return;
  }

  switch (GS(id->name)) {
    case ID_MA:
      WM_main_add_notifier(NC_MATERIAL | ND_SHADING, nullptr);
      break;
    case ID_TE:
      WM_main_add_notifier(NC_TEXTURE, nullptr);
      break;
    case ID_WO:
      WM_main_add_notifier(NC_WORLD, nullptr);
      break;
    case ID_LA:
      WM_main_add_notifier(NC_LAMP, nullptr);
      break;
    default:
      break;
  }
}

static void rna_SpaceProperties_context_set(PointerRNA *ptr, int value)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  sbuts->mainb = eSpaceButtons_Context(value);
  sbuts->mainbuser = eSpaceButtons_Context(value);
}

static Span<EnumPropertyItem> rna_SpaceProperties_context_itemf(bContext * /*C*/,
                                                                PointerRNA *ptr,
                                                                PropertyRNA * /*prop*/,
                                                                Vector<EnumPropertyItem> &r_items)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  /* Although it would never reach this amount, a theoretical maximum number of tabs
   * is BCONTEXT_TOT * 2, with every tab displayed and a spacer in every other item. */
  const Vector<eSpaceButtons_Context> context_tabs_array = ED_buttons_tabs_list(sbuts);

  bool add_separator = true;
  for (const eSpaceButtons_Context tab : context_tabs_array) {
    if (tab == -1) {
      if (add_separator) {
        RNA_enum_item_add_separator(r_items);
        add_separator = false;
      }
      continue;
    }

    RNA_enum_items_add_value(r_items, buttons_context_items, tab);
    add_separator = true;

    /* Add the object data icon dynamically for the data tab. */
    if (tab == BCONTEXT_DATA) {
      r_items.last().icon = sbuts->dataicon;
    }
  }

  return r_items;
}

static void rna_SpaceProperties_context_update(Main * /*bmain*/,
                                               Scene * /*scene*/,
                                               PointerRNA *ptr)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);
  /* XXX BCONTEXT_DATA is ugly, but required for lights... See #51318. */
  if (ELEM(sbuts->mainb, BCONTEXT_WORLD, BCONTEXT_MATERIAL, BCONTEXT_TEXTURE, BCONTEXT_DATA)) {
    sbuts->preview = 1;
  }
}

static int rna_SpaceProperties_tab_search_results_getlength(const PointerRNA *ptr,
                                                            int length[RNA_MAX_ARRAY_DIMENSION])
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  const Vector<eSpaceButtons_Context> context_tabs_array = ED_buttons_tabs_list(sbuts);

  length[0] = context_tabs_array.size();

  return length[0];
}

static void rna_SpaceProperties_tab_search_results_get(PointerRNA *ptr, bool *values)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  const Vector<eSpaceButtons_Context> context_tabs_array = ED_buttons_tabs_list(sbuts);

  for (const int i : context_tabs_array.index_range()) {
    values[i] = ED_buttons_tab_has_search_result(sbuts, i);
  }
}

static void rna_SpaceProperties_search_filter_get(PointerRNA *ptr, char *value)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);
  const char *search_filter = ED_buttons_search_string_get(sbuts);

  strcpy(value, search_filter);
}

static int rna_SpaceProperties_search_filter_length(PointerRNA *ptr)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  return ED_buttons_search_string_length(sbuts);
}

static void rna_SpaceProperties_search_filter_set(PointerRNA *ptr, const char *value)
{
  SpaceProperties *sbuts = static_cast<SpaceProperties *>(ptr->data);

  ED_buttons_search_string_set(sbuts, value);
}

static void rna_SpaceProperties_search_filter_update(Main * /*bmain*/,
                                                     Scene * /*scene*/,
                                                     PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);

  /* Update the search filter flag for the main region with the panels. */
  ARegion *main_region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  BLI_assert(main_region != nullptr);
  ED_region_search_filter_update(area, main_region);
}

/* Space Userpref */
static int rna_SpaceUserPref_tab_search_results_getlength(const PointerRNA *ptr,
                                                          int length[RNA_MAX_ARRAY_DIMENSION])
{
  SpaceUserPref *sprefs = static_cast<SpaceUserPref *>(ptr->data);
  Vector<int> tabs = ED_userpref_tabs_list(sprefs);
  length[0] = tabs.size();
  return tabs.size();
}
static void rna_SpaceUserPref_tab_search_results_get(PointerRNA *ptr, bool *values)
{
  SpaceUserPref *sprefs = static_cast<SpaceUserPref *>(ptr->data);
  Vector<int> tabs = ED_userpref_tabs_list(sprefs);
  for (const int i : tabs.index_range()) {
    values[i] = ED_userpref_tab_has_search_result(sprefs, i);
  }
}
static void rna_SpaceUserPref_search_filter_get(PointerRNA *ptr, char *value)
{
  SpaceUserPref *sprefs = static_cast<SpaceUserPref *>(ptr->data);
  const char *search_filter = ED_userpref_search_string_get(sprefs);
  strcpy(value, search_filter);
}
static int rna_SpaceUserPref_search_filter_length(PointerRNA *ptr)
{
  SpaceUserPref *sprefs = static_cast<SpaceUserPref *>(ptr->data);
  return ED_userpref_search_string_length(sprefs);
}
static void rna_SpaceUserPref_search_filter_set(PointerRNA *ptr, const char *value)
{
  SpaceUserPref *sprefs = static_cast<SpaceUserPref *>(ptr->data);
  ED_userpref_search_string_set(sprefs, value);
}
static void rna_SpaceUserPref_search_filter_update(Main * /*bmain*/,
                                                   Scene * /*scene*/,
                                                   PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  /* Update the search filter flag for the main region with the panels. */
  ARegion *main_region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  BLI_assert(main_region != nullptr);
  ED_region_search_filter_update(area, main_region);
}

static int rna_SpaceUserPref_search_filter_editable(const PointerRNA * /*ptr*/,
                                                    const char **r_info)
{
  if (U.space_data.section_active == USER_SECTION_EXTENSIONS) {
    *r_info = N_("Use the search in Extensions.");
    return 0;
  }
  if (U.space_data.section_active == USER_SECTION_ADDONS) {
    *r_info = N_("Use the search in Add-ons.");
    return 0;
  }
  return PROP_EDITABLE;
}

/* Space Console */
static void rna_ConsoleLine_body_get(PointerRNA *ptr, char *value)
{
  ConsoleLine *ci = static_cast<ConsoleLine *>(ptr->data);
  memcpy(value, ci->line, ci->len + 1);
}

static int rna_ConsoleLine_body_length(PointerRNA *ptr)
{
  ConsoleLine *ci = static_cast<ConsoleLine *>(ptr->data);
  return ci->len;
}

static void rna_ConsoleLine_body_set(PointerRNA *ptr, const char *value)
{
  ConsoleLine *ci = static_cast<ConsoleLine *>(ptr->data);
  size_t len = strlen(value);

  if ((len >= size_t(ci->len_alloc)) ||
      (len * 2 < size_t(ci->len_alloc))) { /* allocate a new string */
    MEM_delete(ci->line);
    ci->line = MEM_new_array_uninitialized<char>(len + 1, "rna_consoleline");
    ci->len_alloc = int(len + 1);
  }
  memcpy(ci->line, value, len + 1);
  ci->len = int(len);

  if (size_t(ci->cursor) > len) {
    /* clamp the cursor */
    ci->cursor = int(len);
  }
}

static int rna_ConsoleLine_current_character_get(PointerRNA *ptr)
{
  const ConsoleLine *ci = static_cast<ConsoleLine *>(ptr->data);
  return BLI_str_utf8_offset_to_index(ci->line, ci->len, ci->cursor);
}

static void rna_ConsoleLine_current_character_set(PointerRNA *ptr, const int index)
{
  ConsoleLine *ci = static_cast<ConsoleLine *>(ptr->data);
  ci->cursor = BLI_str_utf8_offset_from_index(ci->line, ci->len, index);
}

/* Space Dope-sheet */

static void rna_SpaceDopeSheetEditor_mode_update(bContext *C, PointerRNA *ptr)
{
  SpaceAction *saction = static_cast<SpaceAction *>(ptr->data);
  ScrArea *area = CTX_wm_area(C);

  if (area && area->spacedata.first_as<SpaceAction>() == saction) {
    ARegion *channels_region = BKE_area_find_region_type(area, RGN_TYPE_CHANNELS);
    if (channels_region) {
      channels_region->flag &= ~RGN_FLAG_HIDDEN;
      ED_region_visibility_change_update(C, area, channels_region);
    }
  }

  /* recalculate extents of channel list */
  saction->runtime->flag |= SACTION_RUNTIME_FLAG_NEED_CHAN_SYNC;

  /* store current mode as "old mode",
   * so that returning from other editors doesn't always reset to "Action Editor" */
  saction->mode_prev = saction->mode;
}

/* Space Graph Editor */

static void rna_SpaceGraphEditor_display_mode_update(bContext *C, PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  SpaceGraph *sipo = static_cast<SpaceGraph *>(ptr->data);

  /* for "Drivers" mode, enable all the necessary bits and pieces */
  if (sipo->mode == SIPO_MODE_DRIVERS) {
    ED_drivers_editor_init(C, area);
    ED_area_tag_redraw(area);
  }

  /* after changing view mode, must force recalculation of F-Curve colors
   * which can only be achieved using refresh as opposed to redraw
   */
  ED_area_tag_refresh(area);
}

static void rna_SpaceGraphEditor_normalize_update(bContext *C, PointerRNA * /*ptr*/)
{
  bAnimContext ac;

  if (ANIM_animdata_get_context(C, &ac) == 0) {
    return;
  }

  ListBaseT<bAnimListElem> anim_data = {nullptr, nullptr};
  /* This has to use the same filters as the graph editor uses to get its FCurves. */
  const eAnimFilter_Flags filter = (ANIMFILTER_DATA_VISIBLE | ANIMFILTER_LIST_VISIBLE |
                                    ANIMFILTER_NODUPLIS | ANIMFILTER_FCURVESONLY |
                                    ANIMFILTER_CURVE_VISIBLE);
  ANIM_animdata_filter(&ac, &anim_data, filter, ac.data, eAnimCont_Types(ac.datatype));
  for (bAnimListElem &ale : anim_data) {
    FCurve *fcu = static_cast<FCurve *>(ale.key_data);
    /* Calling this function updates the cached values in the `FCurve`. Doing so makes it so that
     * the normalization will be correct after enabling the normalization, even with auto normalize
     * disabled. */
    ANIM_unit_mapping_get(ac.scene, ale.id, fcu, ANIM_UNITCONV_NORMALIZE);
  }
  ANIM_animdata_freelist(&anim_data);

  ANIM_frame_channel_y_extents(C, &ac);
  ED_area_tag_refresh(ac.area);
}

static bool rna_SpaceGraphEditor_has_ghost_curves_get(PointerRNA *ptr)
{
  SpaceGraph *sipo = static_cast<SpaceGraph *>(ptr->data);
  return (sipo->runtime->ghost_curves.is_empty() == false);
}

static void rna_SpaceConsole_rect_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  SpaceConsole *sc = static_cast<SpaceConsole *>(ptr->data);
  WM_main_add_notifier(NC_SPACE | ND_SPACE_CONSOLE | NA_EDITED, sc);
}

static void rna_SequenceEditor_update_cache(bContext *C, PointerRNA * /*ptr*/)
{
  Scene *scene = CTX_data_sequencer_scene(C);
  if (scene == nullptr) {
    return;
  }

  seq::cache_cleanup(scene, seq::CacheCleanup::FinalAndIntra);
}

static void seq_build_proxy(bContext *C, PointerRNA *ptr)
{
  if (U.sequencer_proxy_setup != USER_SEQ_PROXY_SETUP_AUTOMATIC) {
    return;
  }

  SpaceSeq *sseq = static_cast<SpaceSeq *>(ptr->data);
  Scene *scene = CTX_data_sequencer_scene(C);
  ListBaseT<Strip> *seqbase = seq::active_seqbase_get(seq::editing_get(scene));

  Set<std::string> processed_paths;
  wmJob *wm_job = seq::ED_seq_proxy_wm_job_get(C);
  seq::ProxyJob *pj = seq::ED_seq_proxy_job_get(C, wm_job);

  for (Strip &strip : *seqbase) {
    if (strip.type != STRIP_TYPE_MOVIE || strip.data == nullptr || strip.data->proxy == nullptr) {
      continue;
    }

    /* Add new proxy size. */
    strip.data->proxy->build_size_flags |= eStripProxyBuildSize(
        seq::rendersize_to_proxysize(eSpaceSeq_Proxy_RenderSize(sseq->render_size)));

    /* Build proxy. */
    seq::proxy_build_start(pj->main, pj->scene, &strip, &processed_paths, true, pj->queue);
  }

  if (!WM_jobs_is_running(wm_job)) {
    G.is_break = false;
    WM_jobs_start(CTX_wm_manager(C), wm_job);
  }

  ED_area_tag_redraw(CTX_wm_area(C));
}

static void rna_SequenceEditor_render_size_update(bContext *C, PointerRNA *ptr)
{
  Scene *scene = bke::scene_or_sequencer_scene_from_context(*C);
  if (scene == nullptr) {
    return;
  }

  seq_build_proxy(C, ptr);
  seq::cache_cleanup(scene, seq::CacheCleanup::All);
}

static void rna_Sequencer_view_type_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  ED_area_tag_refresh(area);
}

static PointerRNA rna_SpaceSequenceEditor_preview_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SequencerPreviewOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceSequencerPreviewOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format(
      "{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "preview_overlay");
}

static PointerRNA rna_SpaceSequenceEditor_timeline_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SequencerTimelineOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceSequencerTimelineOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format(
      "{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "timeline_overlay");
}

static PointerRNA rna_SpaceSequenceEditor_cache_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SequencerCacheOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceSequencerCacheOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "cache_overlay");
}

static float rna_SpaceSequenceEditor_zoom_percentage_get(PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  if (area == nullptr) {
    return 100.0f;
  }
  ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_PREVIEW);
  if (region == nullptr) {
    return 100.0f;
  }

  View2D *v2d = &region->v2d;
  const float zoom = 1.0f / (BLI_rctf_size_x(&v2d->cur) / float(BLI_rcti_size_x(&v2d->mask))) *
                     +100.0f;
  return zoom;
}

static void rna_SpaceSequenceEditor_zoom_percentage_set(PointerRNA *ptr, const float value)
{
  ScrArea *area = rna_area_from_space(ptr);
  if (area == nullptr) {
    return;
  }
  ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_PREVIEW);
  if (region == nullptr) {
    return;
  }

  View2D *v2d = &region->v2d;
  BLI_rctf_resize(&v2d->cur,
                  float(BLI_rcti_size_x(&v2d->mask)) / (value / 100.0f),
                  float(BLI_rcti_size_y(&v2d->mask)) / (value / 100.0f));
  ED_region_tag_redraw(region);
}

static PointerRNA rna_SpaceDopeSheet_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SpaceDopeSheetOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceDopeSheetOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  if (!editor_path) {
    return std::nullopt;
  }
  return editor_path.value() + ".overlays";
}

/* Space Node Editor */
static PointerRNA rna_SpaceNode_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SpaceNodeOverlay, ptr->data);
}

static bool rna_SpaceNode_supports_previews(PointerRNA *ptr)
{
  return ED_node_supports_preview(static_cast<SpaceNode *>(ptr->data));
}

static std::optional<std::string> rna_SpaceNodeOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "overlay");
}

static void rna_SpaceNodeEditor_node_tree_set(PointerRNA *ptr,
                                              const PointerRNA value,
                                              ReportList * /*reports*/)
{
  SpaceNode *snode = ptr->data_as<SpaceNode>();
  ScrArea *area = BKE_screen_find_area_from_space(reinterpret_cast<const bScreen *>(ptr->owner_id),
                                                  reinterpret_cast<const SpaceLink *>(snode));
  ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW);
  ED_node_tree_start(region, snode, static_cast<bNodeTree *>(value.data), nullptr, nullptr);
}

static bool rna_SpaceNodeEditor_selected_node_group_poll(PointerRNA *space_node_pointer,
                                                         const PointerRNA value)
{
  SpaceNode *space_node = space_node_pointer->data_as<SpaceNode>();
  const bNodeTree &ntree = *static_cast<const bNodeTree *>(value.data);
  if (ED_node_is_compositor(space_node)) {
    return ntree.type == NTREE_COMPOSIT;
  }

  if (ntree.type != NTREE_GEOMETRY) {
    return false;
  }
  if (!ntree.geometry_node_asset_traits) {
    return false;
  }
  if ((ntree.geometry_node_asset_traits->flag & GEO_NODE_ASSET_TOOL) == 0) {
    return false;
  }
  return true;
}

static bool space_node_node_geometry_nodes_poll(const SpaceNode &snode, const bNodeTree &ntree)
{
  switch (SpaceNodeGeometryNodesType(snode.node_tree_sub_type)) {
    case SNODE_GEOMETRY_MODIFIER:
      if (!ntree.geometry_node_asset_traits) {
        return false;
      }
      if ((ntree.geometry_node_asset_traits->flag & GEO_NODE_ASSET_MODIFIER) == 0) {
        return false;
      }
      return true;
    case SNODE_GEOMETRY_TOOL:
      if (!ntree.geometry_node_asset_traits) {
        return false;
      }
      if ((ntree.geometry_node_asset_traits->flag & GEO_NODE_ASSET_TOOL) == 0) {
        return false;
      }
      return true;
  }
  return false;
}

static bool rna_SpaceNodeEditor_node_tree_poll(PointerRNA *ptr, const PointerRNA value)
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);
  bNodeTree *ntree = static_cast<bNodeTree *>(value.data);

  /* node tree type must match the selected type in node editor */
  if (!STREQ(snode->tree_idname, ntree->idname)) {
    return false;
  }
  if (ntree->type == NTREE_GEOMETRY) {
    if (!space_node_node_geometry_nodes_poll(*snode, *ntree)) {
      return false;
    }
  }
  return true;
}

static void rna_SpaceNodeEditor_node_tree_update(bContext *C, PointerRNA * /*ptr*/)
{
  ed::space_node::tree_update(C);
}

static Span<EnumPropertyItem> rna_SpaceNodeEditor_node_tree_sub_type_itemf(
    bContext * /*context*/,
    PointerRNA *space_node_pointer,
    PropertyRNA * /*property*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  static const EnumPropertyItem geometry_nodes_sub_type_items[] = {
      {SNODE_GEOMETRY_MODIFIER,
       "MODIFIER",
       ICON_MODIFIER_DATA,
       N_("Modifier"),
       N_("Edit node group from active object's active modifier")},
      {SNODE_GEOMETRY_TOOL,
       "TOOL",
       ICON_TOOL_SETTINGS,
       N_("Tool"),
       N_("Edit any geometry node group for use as an operator")},
  };

  static const EnumPropertyItem compositor_sub_type_items[] = {
      {SNODE_COMPOSITOR_SCENE,
       "SCENE",
       ICON_SCENE_DATA,
       N_("Scene"),
       N_("Edit compositor node group for the active scene compositor effect")},
      {SNODE_COMPOSITOR_SEQUENCER,
       "SEQUENCER",
       ICON_SEQUENCE,
       N_("Sequencer"),
       N_("Edit compositing node group for Sequencer strip modifiers")},
  };

  SpaceNode *space_node = space_node_pointer->data_as<SpaceNode>();
  if (ED_node_is_geometry(space_node)) {
    return geometry_nodes_sub_type_items;
  }
  else {
    return compositor_sub_type_items;
  }
}

static void rna_SpaceNodeEditor_node_tree_sub_type_update(Main * /*main*/,
                                                          Scene * /*scene*/,
                                                          PointerRNA *space_node_pointer)
{
  SpaceNode *space_node = space_node_pointer->data_as<SpaceNode>();
  if (ED_node_is_geometry(space_node)) {
    if (space_node->node_tree_sub_type == SNODE_GEOMETRY_TOOL) {
      space_node->flag &= ~SNODE_PIN;
    }
  }
  else {
    if (space_node->node_tree_sub_type == SNODE_COMPOSITOR_SEQUENCER) {
      space_node->flag &= ~SNODE_PIN;
    }
  }
}

static int rna_SpaceNodeEditor_tree_type_get(PointerRNA *ptr)
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);
  return rna_node_tree_idname_to_enum(snode->tree_idname);
}
static void rna_SpaceNodeEditor_tree_type_set(PointerRNA *ptr, int value)
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);
  ED_node_set_tree_type(snode, rna_node_tree_type_from_enum(value));
}
static bool rna_SpaceNodeEditor_tree_type_poll(void *Cv, bke::bNodeTreeType *type)
{
  bContext *C = static_cast<bContext *>(Cv);
  if (type->poll) {
    return type->poll(C, type);
  }
  else {
    return true;
  }
}

static void rna_SpaceNodeEditor_cursor_location_get(PointerRNA *ptr, float value[2])
{
  const SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);

  ED_node_cursor_location_get(snode, value);
}

static void rna_SpaceNodeEditor_cursor_location_set(PointerRNA *ptr, const float value[2])
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);

  ED_node_cursor_location_set(snode, value);
}

Span<EnumPropertyItem> RNA_enum_node_tree_types_itemf_impl(bContext *C,
                                                           Vector<EnumPropertyItem> &r_items)
{
  return rna_node_tree_type_itemf(C, C ? rna_SpaceNodeEditor_tree_type_poll : nullptr, r_items);
}

static Span<EnumPropertyItem> rna_SpaceNodeEditor_tree_type_itemf(
    bContext *C, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  return RNA_enum_node_tree_types_itemf_impl(C, r_items);
}

static void rna_SpaceNodeEditor_path_get(PointerRNA *ptr, char *value)
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);
  ED_node_tree_path_get(snode, value);
}

static int rna_SpaceNodeEditor_path_length(PointerRNA *ptr)
{
  SpaceNode *snode = static_cast<SpaceNode *>(ptr->data);
  return ED_node_tree_path_length(snode);
}

static void rna_SpaceNodeEditor_path_clear(SpaceNode *snode, bContext *C)
{
  ED_node_tree_start(nullptr, snode, nullptr, nullptr, nullptr);
  ed::space_node::tree_update(C);
}

static ARegion *find_snode_region(SpaceNode *snode, bContext *C)
{
  if (wmWindowManager *wm = CTX_wm_manager(C)) {
    for (wmWindow &win : wm->windows) {
      bScreen *screen = WM_window_get_active_screen(&win);
      ScrArea *area = BKE_screen_find_area_from_space(screen,
                                                      reinterpret_cast<const SpaceLink *>(snode));
      if (ARegion *region = BKE_area_find_region_type(area, RGN_TYPE_WINDOW)) {
        return region;
      }
    }
  }
  return nullptr;
}

static void rna_SpaceNodeEditor_path_start(SpaceNode *snode, bContext *C, PointerRNA *node_tree)
{
  ARegion *region = find_snode_region(snode, C);
  ED_node_tree_start(region, snode, static_cast<bNodeTree *>(node_tree->data), nullptr, nullptr);
  ed::space_node::tree_update(C);
}

static void rna_SpaceNodeEditor_path_append(SpaceNode *snode,
                                            bContext *C,
                                            PointerRNA *node_tree,
                                            PointerRNA *node)
{
  ARegion *region = find_snode_region(snode, C);
  ED_node_tree_push(
      region, snode, static_cast<bNodeTree *>(node_tree->data), static_cast<bNode *>(node->data));
  ed::space_node::tree_update(C);
}

static void rna_SpaceNodeEditor_path_pop(SpaceNode *snode, bContext *C)
{
  ARegion *region = find_snode_region(snode, C);
  ED_node_tree_pop(region, snode);
  ed::space_node::tree_update(C);
}

static void rna_SpaceNodeEditor_show_backdrop_update(Main * /*bmain*/,
                                                     Scene *scene,
                                                     PointerRNA * /*space_node_ptr*/)
{
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  WM_main_add_notifier(NC_SCENE | ND_NODES, nullptr);
}

static void rna_SpaceNodeEditor_cursor_location_from_region(SpaceNode *snode,
                                                            bContext *C,
                                                            int x,
                                                            int y)
{
  ARegion *region = CTX_wm_region(C);

  float cursor_location[2];

  ui::view2d_region_to_view(&region->v2d, x, y, &cursor_location[0], &cursor_location[1]);
  cursor_location[0] /= UI_SCALE_FAC;
  cursor_location[1] /= UI_SCALE_FAC;

  ED_node_cursor_location_set(snode, cursor_location);
}

static void rna_SpaceClipEditor_clip_set(PointerRNA *ptr,
                                         PointerRNA value,
                                         ReportList * /*reports*/)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);
  bScreen *screen = id_cast<bScreen *>(ptr->owner_id);

  ED_space_clip_set_clip(nullptr, screen, sc, static_cast<MovieClip *>(value.data));
}

static void rna_SpaceClipEditor_mask_set(PointerRNA *ptr,
                                         PointerRNA value,
                                         ReportList * /*reports*/)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);

  ED_space_clip_set_mask(nullptr, sc, static_cast<Mask *>(value.data));
}

static void rna_SpaceClipEditor_clip_mode_update(Main * /*bmain*/,
                                                 Scene * /*scene*/,
                                                 PointerRNA *ptr)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);

  if (sc->mode == SC_MODE_MASKEDIT && sc->view != SC_VIEW_CLIP) {
    /* Make sure we are in the right view for mask editing */
    sc->view = SC_VIEW_CLIP;
    ScrArea *area = rna_area_from_space(ptr);
    ED_area_tag_refresh(area);
  }

  sc->scopes.ok = 0;
}

static void rna_SpaceClipEditor_lock_selection_update(Main * /*bmain*/,
                                                      Scene * /*scene*/,
                                                      PointerRNA *ptr)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);

  sc->xlockof = 0.0f;
  sc->ylockof = 0.0f;
}

static void rna_SpaceClipEditor_view_type_update(Main * /*bmain*/,
                                                 Scene * /*scene*/,
                                                 PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  ED_area_tag_refresh(area);
}

static float rna_SpaceClipEditor_zoom_percentage_get(PointerRNA *ptr)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);
  return sc->zoom * 100.0f;
}

static void rna_SpaceClipEditor_zoom_percentage_set(PointerRNA *ptr, const float value)
{
  SpaceClip *sc = static_cast<SpaceClip *>(ptr->data);
  sc->zoom = value / 100.0f;
}

static PointerRNA rna_SpaceClip_overlay_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_SpaceClipOverlay, ptr->data);
}

static std::optional<std::string> rna_SpaceClipOverlay_path(const PointerRNA *ptr)
{
  std::optional<std::string> editor_path = BKE_screen_path_to_space(ptr);
  return fmt::format("{}{}{}", editor_path.value_or(""), editor_path ? "." : "", "overlay");
}

/* File browser. */

static std::optional<std::string> rna_FileSelectParams_path(const PointerRNA *ptr)
{
  const PointerRNA space_ptr = ptr->parent();
  if (!space_ptr.owner_id) {
    return std::nullopt;
  }

  std::optional<std::string> editor_path = BKE_screen_path_to_space(&space_ptr);
  if (!editor_path) {
    return std::nullopt;
  }
  return fmt::format("{}.params", *editor_path);
}

int rna_FileSelectParams_filename_editable(const PointerRNA *ptr, const char **r_info)
{
  FileSelectParams *params = static_cast<FileSelectParams *>(ptr->data);

  if (params && (params->flag & FILE_DIRSEL_ONLY)) {
    *r_info = N_("Only directories can be chosen for the current operation.");
    return 0;
  }

  return params ? int(PROP_EDITABLE) : 0;
}

static bool rna_FileSelectParams_use_lib_get(PointerRNA *ptr)
{
  FileSelectParams *params = static_cast<FileSelectParams *>(ptr->data);

  return params && (params->type == FILE_LOADLIB);
}

static Span<EnumPropertyItem> rna_FileSelectParams_display_type_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  if (RNA_struct_is_a(ptr->type, RNA_FileAssetSelectParams)) {
    /* Only expose preview and column view for asset browsing. */
    RNA_enum_items_add_value(r_items, fileselectparams_display_type_items, FILE_HORIZONTALDISPLAY);
    RNA_enum_items_add_value(r_items, fileselectparams_display_type_items, FILE_IMGDISPLAY);

    return r_items;
  }

  return fileselectparams_display_type_items;
}

static int rna_FileSelectParams_display_type_default(PointerRNA *ptr, PropertyRNA *prop)
{
  if (RNA_struct_is_a(ptr->type, RNA_FileAssetSelectParams)) {
    return FILE_IMGDISPLAY;
  }

  EnumPropertyRNA *eprop = reinterpret_cast<EnumPropertyRNA *>(prop);
  return eprop->defaultvalue;
}

static Span<EnumPropertyItem> rna_FileSelectParams_recursion_level_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  FileSelectParams *params = static_cast<FileSelectParams *>(ptr->data);

  if (params && params->type != FILE_LOADLIB) {
    RNA_enum_items_add_value(r_items, fileselectparams_recursion_level_items, 0);
    RNA_enum_items_add_value(r_items, fileselectparams_recursion_level_items, 2);
    RNA_enum_items_add_value(r_items, fileselectparams_recursion_level_items, 3);
    RNA_enum_items_add_value(r_items, fileselectparams_recursion_level_items, 4);

    return r_items;
  }

  return fileselectparams_recursion_level_items;
}

static Span<EnumPropertyItem> rna_FileSelectParams_sort_method_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  if (RNA_struct_is_a(ptr->type, RNA_FileAssetSelectParams)) {
    /* Only expose sorting by name and asset catalog for asset browsing. */

    RNA_enum_items_add_value(r_items, rna_enum_fileselect_params_sort_items, FILE_SORT_ALPHA);
    /* Address small annoyance: Tooltip talks about "file list", override to be "asset list"
     * instead. */
    r_items[0].description = N_("Sort the asset list alphabetically");

    RNA_enum_items_add_value(
        r_items, rna_enum_fileselect_params_sort_items, FILE_SORT_ASSET_CATALOG);
  }
  else {
    /* Remove asset catalog from the items. */
    for (const EnumPropertyItem &item : rna_enum_fileselect_params_sort_items) {
      if (item.value != FILE_SORT_ASSET_CATALOG) {
        r_items.append(item);
      }
    }
  }

  return r_items;
}

static void rna_FileSelectParams_filter_glob_set(PointerRNA *ptr, const char *value)
{
  FileSelectParams *params = static_cast<FileSelectParams *>(ptr->data);

  STRNCPY(params->filter_glob, value);

  /* Remove stupid things like last group being a wildcard-only one. */
  BLI_path_extension_glob_validate(params->filter_glob);
}

static PointerRNA rna_FileSelectParams_filter_id_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_FileSelectIDFilter, ptr->data);
}

static int rna_FileAssetSelectParams_asset_library_get(PointerRNA *ptr)
{
  FileAssetSelectParams *params = static_cast<FileAssetSelectParams *>(ptr->data);
  /* Just an extra sanity check to ensure this isn't somehow called for RNA_FileSelectParams. */
  BLI_assert(ptr->type == RNA_FileAssetSelectParams);

  return ed::asset::library_reference_to_enum_value(&params->asset_library_ref);
}

static void rna_FileAssetSelectParams_asset_library_set(PointerRNA *ptr, int value)
{
  FileAssetSelectParams *params = static_cast<FileAssetSelectParams *>(ptr->data);
  params->asset_library_ref = ed::asset::library_reference_from_enum_value(value);
}

static PointerRNA rna_FileAssetSelectParams_filter_id_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_FileAssetSelectIDFilter, ptr->data);
}

static PointerRNA rna_FileBrowser_FileSelectEntry_asset_data_get_impl(const PointerRNA *ptr)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);

  if (!entry->asset) {
    return {};
  }

  AssetMetaData *asset_data = &entry->asset->get_metadata();

  /* Note that the owning ID of the RNA pointer (`ptr->owner_id`) has to be set carefully:
   * Local IDs (`entry->id`) own their asset metadata themselves. Asset metadata from other blend
   * files are owned by the file browser (`entry`). Only if this is set correctly, we can tell from
   * the metadata RNA pointer if the metadata is stored locally and can thus be edited or not. */

  if (entry->asset->is_local_id()) {
    PointerRNA id_ptr = RNA_id_pointer_create(entry->id);
    return RNA_pointer_create_with_parent(id_ptr, RNA_AssetMetaData, asset_data);
  }

  return RNA_pointer_create_with_parent(*ptr, RNA_AssetMetaData, asset_data);
}

static int rna_FileBrowser_FileSelectEntry_name_editable(const PointerRNA *ptr,
                                                         const char **r_info)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);

  /* This actually always returns 0 (the name is never editable) but we want to get a disabled
   * message returned to `r_info` in some cases. */

  if (entry->asset) {
    PointerRNA asset_data_ptr = rna_FileBrowser_FileSelectEntry_asset_data_get_impl(ptr);
    /* Get disabled hint from asset metadata polling. */
    rna_AssetMetaData_editable(&asset_data_ptr, r_info);
  }

  return 0;
}

static PointerRNA rna_FileBrowser_FileSelectEntry_asset_data_get(PointerRNA *ptr)
{
  return rna_FileBrowser_FileSelectEntry_asset_data_get_impl(ptr);
}

static void rna_FileBrowser_FileSelectEntry_name_get(PointerRNA *ptr, char *value)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);
  strcpy(value, entry->name);
}

static int rna_FileBrowser_FileSelectEntry_name_length(PointerRNA *ptr)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);
  return int(strlen(entry->name));
}

static void rna_FileBrowser_FileSelectEntry_relative_path_get(PointerRNA *ptr, char *value)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);
  strcpy(value, entry->relpath);
}

static int rna_FileBrowser_FileSelectEntry_relative_path_length(PointerRNA *ptr)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);
  return int(strlen(entry->relpath));
}

static int rna_FileBrowser_FileSelectEntry_preview_icon_id_get(PointerRNA *ptr)
{
  const FileDirEntry *entry = static_cast<const FileDirEntry *>(ptr->data);
  return ED_file_icon(entry);
}

static StructRNA *rna_FileBrowser_params_typef(PointerRNA *ptr)
{
  SpaceFile *sfile = static_cast<SpaceFile *>(ptr->data);
  FileSelectParams *params = ED_fileselect_get_active_params(sfile);

  if (params == ED_fileselect_get_file_params(sfile)) {
    return RNA_FileSelectParams;
  }
  if (params == static_cast<void *>(ED_fileselect_get_asset_params(sfile))) {
    return RNA_FileAssetSelectParams;
  }

  BLI_assert_msg(0, "Could not identify file select parameters");
  return nullptr;
}

static PointerRNA rna_FileBrowser_params_get(PointerRNA *ptr)
{
  SpaceFile *sfile = static_cast<SpaceFile *>(ptr->data);
  FileSelectParams *params = ED_fileselect_get_active_params(sfile);
  StructRNA *params_struct = rna_FileBrowser_params_typef(ptr);

  if (params && params_struct) {
    return RNA_pointer_create_with_parent(*ptr, params_struct, params);
  }

  return {};
}

static void rna_FileBrowser_FSMenuEntry_path_get(PointerRNA *ptr, char *value)
{
  char *path = ED_fsmenu_entry_get_path(static_cast<FSMenuEntry *>(ptr->data));

  strcpy(value, path ? path : "");
}

static int rna_FileBrowser_FSMenuEntry_path_length(PointerRNA *ptr)
{
  char *path = ED_fsmenu_entry_get_path(static_cast<FSMenuEntry *>(ptr->data));

  return int(path ? strlen(path) : 0);
}

static void rna_FileBrowser_FSMenuEntry_path_set(PointerRNA *ptr, const char *value)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);

  /* NOTE: this will write to file immediately.
   * Not nice (and to be fixed ultimately), but acceptable in this case for now. */
  ED_fsmenu_entry_set_path(fsm, value);
}

static void rna_FileBrowser_FSMenuEntry_name_get(PointerRNA *ptr, char *value)
{
  strcpy(value, ED_fsmenu_entry_get_name(static_cast<FSMenuEntry *>(ptr->data)));
}

static int rna_FileBrowser_FSMenuEntry_name_length(PointerRNA *ptr)
{
  return int(strlen(ED_fsmenu_entry_get_name(static_cast<FSMenuEntry *>(ptr->data))));
}

static void rna_FileBrowser_FSMenuEntry_name_set(PointerRNA *ptr, const char *value)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);

  /* NOTE: this will write to file immediately.
   * Not nice (and to be fixed ultimately), but acceptable in this case for now. */
  ED_fsmenu_entry_set_name(fsm, value);
}

static int rna_FileBrowser_FSMenuEntry_name_get_editable(const PointerRNA *ptr,
                                                         const char ** /*r_info*/)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);

  return fsm->save ? int(PROP_EDITABLE) : 0;
}

static int rna_FileBrowser_FSMenuEntry_icon_get(PointerRNA *ptr)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);
  return ED_fsmenu_entry_get_icon(fsm);
}

static void rna_FileBrowser_FSMenuEntry_icon_set(PointerRNA *ptr, int value)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);
  ED_fsmenu_entry_set_icon(fsm, value);
}

static bool rna_FileBrowser_FSMenuEntry_use_save_get(PointerRNA *ptr)
{
  FSMenuEntry *fsm = static_cast<FSMenuEntry *>(ptr->data);
  return fsm->save;
}

static void rna_FileBrowser_FSMenu_next(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  if (internal->skip) {
    do {
      internal->link = reinterpret_cast<Link *>(
          (reinterpret_cast<FSMenuEntry *>(internal->link))->next);
      iter->valid = (internal->link != nullptr);
    } while (iter->valid && internal->skip(iter, internal->link));
  }
  else {
    internal->link = reinterpret_cast<Link *>(
        (reinterpret_cast<FSMenuEntry *>(internal->link))->next);
    iter->valid = (internal->link != nullptr);
  }
}

static void rna_FileBrowser_FSMenu_begin(CollectionPropertyIterator *iter, FSMenuCategory category)
{
  ListBaseIterator *internal = &iter->internal.listbase;

  FSMenu *fsmenu = ED_fsmenu_get();
  FSMenuEntry *fsmentry = ED_fsmenu_get_category(fsmenu, category);

  internal->link = (fsmentry) ? reinterpret_cast<Link *>(fsmentry) : nullptr;
  internal->skip = nullptr;

  iter->valid = (internal->link != nullptr);
}

static PointerRNA rna_FileBrowser_FSMenu_get(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;
  PointerRNA ptr_result = RNA_pointer_create_with_parent(
      iter->parent, RNA_FileBrowserFSMenuEntry, internal->link);
  return ptr_result;
}

static void rna_FileBrowser_FSMenu_end(CollectionPropertyIterator * /*iter*/) {}

static void rna_FileBrowser_FSMenuSystem_data_begin(CollectionPropertyIterator *iter,
                                                    PointerRNA * /*ptr*/)
{
  rna_FileBrowser_FSMenu_begin(iter, FS_CATEGORY_SYSTEM);
}

static int rna_FileBrowser_FSMenuSystem_data_length(PointerRNA * /*ptr*/)
{
  FSMenu *fsmenu = ED_fsmenu_get();

  return ED_fsmenu_get_nentries(fsmenu, FS_CATEGORY_SYSTEM);
}

static void rna_FileBrowser_FSMenuSystemBookmark_data_begin(CollectionPropertyIterator *iter,
                                                            PointerRNA * /*ptr*/)
{
  rna_FileBrowser_FSMenu_begin(iter, FS_CATEGORY_SYSTEM_BOOKMARKS);
}

static int rna_FileBrowser_FSMenuSystemBookmark_data_length(PointerRNA * /*ptr*/)
{
  FSMenu *fsmenu = ED_fsmenu_get();

  return ED_fsmenu_get_nentries(fsmenu, FS_CATEGORY_SYSTEM_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuBookmark_data_begin(CollectionPropertyIterator *iter,
                                                      PointerRNA * /*ptr*/)
{
  rna_FileBrowser_FSMenu_begin(iter, FS_CATEGORY_BOOKMARKS);
}

static int rna_FileBrowser_FSMenuBookmark_data_length(PointerRNA * /*ptr*/)
{
  FSMenu *fsmenu = ED_fsmenu_get();

  return ED_fsmenu_get_nentries(fsmenu, FS_CATEGORY_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuRecent_data_begin(CollectionPropertyIterator *iter,
                                                    PointerRNA * /*ptr*/)
{
  rna_FileBrowser_FSMenu_begin(iter, FS_CATEGORY_RECENT);
}

static int rna_FileBrowser_FSMenuRecent_data_length(PointerRNA * /*ptr*/)
{
  FSMenu *fsmenu = ED_fsmenu_get();

  return ED_fsmenu_get_nentries(fsmenu, FS_CATEGORY_RECENT);
}

static int rna_FileBrowser_FSMenu_active_get(PointerRNA *ptr, const FSMenuCategory category)
{
  SpaceFile *sf = static_cast<SpaceFile *>(ptr->data);
  int actnr = -1;

  switch (category) {
    case FS_CATEGORY_SYSTEM:
      actnr = sf->systemnr;
      break;
    case FS_CATEGORY_SYSTEM_BOOKMARKS:
      actnr = sf->system_bookmarknr;
      break;
    case FS_CATEGORY_BOOKMARKS:
      actnr = sf->bookmarknr;
      break;
    case FS_CATEGORY_RECENT:
      actnr = sf->recentnr;
      break;
    case FS_CATEGORY_OTHER:
      /* pass. */
      break;
  }

  return actnr;
}

static void rna_FileBrowser_FSMenu_active_set(PointerRNA *ptr,
                                              int value,
                                              const FSMenuCategory category)
{
  SpaceFile *sf = static_cast<SpaceFile *>(ptr->data);
  FSMenu *fsmenu = ED_fsmenu_get();
  FSMenuEntry *fsm = ED_fsmenu_get_entry(fsmenu, category, value);

  if (fsm && sf->params) {
    switch (category) {
      case FS_CATEGORY_SYSTEM:
        sf->systemnr = value;
        break;
      case FS_CATEGORY_SYSTEM_BOOKMARKS:
        sf->system_bookmarknr = value;
        break;
      case FS_CATEGORY_BOOKMARKS:
        sf->bookmarknr = value;
        break;
      case FS_CATEGORY_RECENT:
        sf->recentnr = value;
        break;
      case FS_CATEGORY_OTHER:
        /* pass. */
        break;
    }

    STRNCPY(sf->params->dir, fsm->path);
  }
}

static void rna_FileBrowser_FSMenu_active_range(PointerRNA * /*ptr*/,
                                                int *min,
                                                int *max,
                                                int *softmin,
                                                int *softmax,
                                                const FSMenuCategory category)
{
  FSMenu *fsmenu = ED_fsmenu_get();

  *min = *softmin = -1;
  *max = *softmax = ED_fsmenu_get_nentries(fsmenu, category) - 1;
}

static void rna_FileBrowser_FSMenu_active_update(bContext *C, PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  ED_file_change_dir_ex(C, area);
}

static int rna_FileBrowser_FSMenuSystem_active_get(PointerRNA *ptr)
{
  return rna_FileBrowser_FSMenu_active_get(ptr, FS_CATEGORY_SYSTEM);
}

static void rna_FileBrowser_FSMenuSystem_active_set(PointerRNA *ptr, int value)
{
  rna_FileBrowser_FSMenu_active_set(ptr, value, FS_CATEGORY_SYSTEM);
}

static void rna_FileBrowser_FSMenuSystem_active_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  rna_FileBrowser_FSMenu_active_range(ptr, min, max, softmin, softmax, FS_CATEGORY_SYSTEM);
}

static int rna_FileBrowser_FSMenuSystemBookmark_active_get(PointerRNA *ptr)
{
  return rna_FileBrowser_FSMenu_active_get(ptr, FS_CATEGORY_SYSTEM_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuSystemBookmark_active_set(PointerRNA *ptr, int value)
{
  rna_FileBrowser_FSMenu_active_set(ptr, value, FS_CATEGORY_SYSTEM_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuSystemBookmark_active_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  rna_FileBrowser_FSMenu_active_range(
      ptr, min, max, softmin, softmax, FS_CATEGORY_SYSTEM_BOOKMARKS);
}

static int rna_FileBrowser_FSMenuBookmark_active_get(PointerRNA *ptr)
{
  return rna_FileBrowser_FSMenu_active_get(ptr, FS_CATEGORY_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuBookmark_active_set(PointerRNA *ptr, int value)
{
  rna_FileBrowser_FSMenu_active_set(ptr, value, FS_CATEGORY_BOOKMARKS);
}

static void rna_FileBrowser_FSMenuBookmark_active_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  rna_FileBrowser_FSMenu_active_range(ptr, min, max, softmin, softmax, FS_CATEGORY_BOOKMARKS);
}

static int rna_FileBrowser_FSMenuRecent_active_get(PointerRNA *ptr)
{
  return rna_FileBrowser_FSMenu_active_get(ptr, FS_CATEGORY_RECENT);
}

static void rna_FileBrowser_FSMenuRecent_active_set(PointerRNA *ptr, int value)
{
  rna_FileBrowser_FSMenu_active_set(ptr, value, FS_CATEGORY_RECENT);
}

static void rna_FileBrowser_FSMenuRecent_active_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  rna_FileBrowser_FSMenu_active_range(ptr, min, max, softmin, softmax, FS_CATEGORY_RECENT);
}

static void rna_SpaceFileBrowser_browse_mode_update(Main * /*bmain*/,
                                                    Scene * /*scene*/,
                                                    PointerRNA *ptr)
{
  ScrArea *area = rna_area_from_space(ptr);
  ED_area_tag_refresh(area);
}

static void rna_SpaceSpreadsheet_geometry_component_type_update(Main * /*bmain*/,
                                                                Scene * /*scene*/,
                                                                PointerRNA *ptr)
{
  SpaceSpreadsheet *sspreadsheet = static_cast<SpaceSpreadsheet *>(ptr->data);
  switch (sspreadsheet->geometry_id.geometry_component_type) {
    case int(bke::GeometryComponent::Type::Mesh): {
      if (!ELEM(bke::AttrDomain(sspreadsheet->geometry_id.attribute_domain),
                bke::AttrDomain::Point,
                bke::AttrDomain::Edge,
                bke::AttrDomain::Face,
                bke::AttrDomain::Corner))
      {
        sspreadsheet->geometry_id.attribute_domain = uint8_t(bke::AttrDomain::Point);
      }
      break;
    }
    case int(bke::GeometryComponent::Type::PointCloud): {
      sspreadsheet->geometry_id.attribute_domain = uint8_t(bke::AttrDomain::Point);
      break;
    }
    case int(bke::GeometryComponent::Type::Instance): {
      sspreadsheet->geometry_id.attribute_domain = uint8_t(bke::AttrDomain::Instance);
      break;
    }
    case int(bke::GeometryComponent::Type::Volume): {
      break;
    }
    case int(bke::GeometryComponent::Type::Curve): {
      if (!ELEM(bke::AttrDomain(sspreadsheet->geometry_id.attribute_domain),
                bke::AttrDomain::Point,
                bke::AttrDomain::Curve))
      {
        sspreadsheet->geometry_id.attribute_domain = uint8_t(bke::AttrDomain::Point);
      }
      break;
    }
  }
}

Span<EnumPropertyItem> rna_SpaceSpreadsheet_attribute_domain_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  SpaceSpreadsheet *sspreadsheet = static_cast<SpaceSpreadsheet *>(ptr->data);
  auto component_type = bke::GeometryComponent::Type(
      sspreadsheet->geometry_id.geometry_component_type);
  if (sspreadsheet->geometry_id.object_eval_state == SPREADSHEET_OBJECT_EVAL_STATE_ORIGINAL) {
    ID *used_id = ed::spreadsheet::get_current_id(sspreadsheet);
    if (used_id != nullptr) {
      if (GS(used_id->name) == ID_OB) {
        Object *used_object = id_cast<Object *>(used_id);
        if (used_object->type == OB_POINTCLOUD) {
          component_type = bke::GeometryComponent::Type::PointCloud;
        }
        else {
          component_type = bke::GeometryComponent::Type::Mesh;
        }
      }
    }
  }

  static EnumPropertyItem mesh_vertex_domain_item = {
      int(bke::AttrDomain::Point), "POINT", 0, "Vertex", "Attribute per point/vertex"};

  for (const EnumPropertyItem &item : rna_enum_attribute_domain_items) {
    if (component_type == bke::GeometryComponent::Type::Mesh) {
      if (!ELEM(bke::AttrDomain(item.value),
                bke::AttrDomain::Corner,
                bke::AttrDomain::Edge,
                bke::AttrDomain::Point,
                bke::AttrDomain::Face))
      {
        continue;
      }
    }
    if (component_type == bke::GeometryComponent::Type::PointCloud) {
      if (bke::AttrDomain(item.value) != bke::AttrDomain::Point) {
        continue;
      }
    }
    if (component_type == bke::GeometryComponent::Type::Curve) {
      if (!ELEM(bke::AttrDomain(item.value), bke::AttrDomain::Point, bke::AttrDomain::Curve)) {
        continue;
      }
    }
    if (bke::AttrDomain(item.value) == bke::AttrDomain::Point &&
        component_type == bke::GeometryComponent::Type::Mesh)
    {
      r_items.append(mesh_vertex_domain_item);
    }
    else {
      r_items.append(item);
    }
  }

  return r_items;
}

static StructRNA *rna_SpreadsheetTableID_refine(PointerRNA *ptr)
{
  SpreadsheetTableID *table_id = ptr->data_as<SpreadsheetTableID>();
  switch (eSpreadsheetTableIDType(table_id->type)) {
    case SPREADSHEET_TABLE_ID_TYPE_GEOMETRY:
      return RNA_SpreadsheetTableIDGeometry;
  }
  return RNA_SpreadsheetTableID;
}

static void rna_iterator_SpreadsheetTable_columns_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  SpreadsheetTable *table = ptr->data_as<SpreadsheetTable>();
  rna_iterator_array_begin(
      iter, ptr, table->columns, sizeof(SpreadsheetTable *), table->num_columns, 0, nullptr);
}

static int rna_iterator_SpreadsheetTable_columns_length(PointerRNA *ptr)
{
  SpreadsheetTable *table = ptr->data_as<SpreadsheetTable>();
  return table->num_columns;
}

static void rna_iterator_SpaceSpreadsheet_tables_begin(CollectionPropertyIterator *iter,
                                                       PointerRNA *ptr)
{
  SpaceSpreadsheet *sspreadsheet = ptr->data_as<SpaceSpreadsheet>();
  rna_iterator_array_begin(iter,
                           ptr,
                           sspreadsheet->tables,
                           sizeof(SpaceSpreadsheet *),
                           sspreadsheet->num_tables,
                           0,
                           nullptr);
}

static int rna_iterator_SpaceSpreadsheet_tables_length(PointerRNA *ptr)
{
  SpaceSpreadsheet *sspreadsheet = ptr->data_as<SpaceSpreadsheet>();
  return sspreadsheet->num_tables;
}

static PointerRNA rna_SpreadsheetTables_active_get(PointerRNA *ptr)
{
  SpaceSpreadsheet *sspreadsheet = ptr->data_as<SpaceSpreadsheet>();
  SpreadsheetTable *table = ed::spreadsheet::get_active_table(*sspreadsheet);
  return RNA_pointer_create_discrete(ptr->owner_id, RNA_SpreadsheetTable, table);
}

static StructRNA *rna_viewer_path_elem_refine(PointerRNA *ptr)
{
  ViewerPathElem *elem = static_cast<ViewerPathElem *>(ptr->data);
  switch (ViewerPathElemType(elem->type)) {
    case VIEWER_PATH_ELEM_TYPE_ID:
      return RNA_IDViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_MODIFIER:
      return RNA_ModifierViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_GROUP_NODE:
      return RNA_GroupNodeViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_SIMULATION_ZONE:
      return RNA_SimulationZoneViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_VIEWER_NODE:
      return RNA_ViewerNodeViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_REPEAT_ZONE:
      return RNA_RepeatZoneViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_FOREACH_GEOMETRY_ELEMENT_ZONE:
      return RNA_ForeachGeometryElementZoneViewerPathElem;
    case VIEWER_PATH_ELEM_TYPE_EVALUATE_CLOSURE:
      return RNA_EvaluateClosureNodeViewerPathElem;
  }
  BLI_assert_unreachable();
  return nullptr;
}

static void rna_FileAssetSelectParams_catalog_id_get(PointerRNA *ptr, char *value)
{
  const FileAssetSelectParams *params = static_cast<FileAssetSelectParams *>(ptr->data);
  BLI_uuid_format(value, params->catalog_id);
}

static int rna_FileAssetSelectParams_catalog_id_length(PointerRNA * /*ptr*/)
{
  return UUID_STRING_SIZE - 1;
}

static void rna_FileAssetSelectParams_catalog_id_set(PointerRNA *ptr, const char *value)
{
  FileAssetSelectParams *params = static_cast<FileAssetSelectParams *>(ptr->data);

  if (value[0] == '\0') {
    params->catalog_id = BLI_uuid_nil();
    params->asset_catalog_visibility = FILE_SHOW_ASSETS_ALL_CATALOGS;
    return;
  }

  bUUID new_uuid;
  if (!BLI_uuid_parse_string(&new_uuid, value)) {
    printf("UUID %s not formatted correctly, ignoring new value\n", value);
    return;
  }

  params->catalog_id = new_uuid;
  params->asset_catalog_visibility = FILE_SHOW_ASSETS_FROM_CATALOG;
}

static Span<EnumPropertyItem> rna_FileAssetSelectParams_import_method_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  const FileAssetSelectParams *params = static_cast<FileAssetSelectParams *>(ptr->data);

  for (const EnumPropertyItem &item : rna_enum_fileselect_params_asset_import_method_items) {
    if ((item.value == FILE_ASSET_IMPORT_LINK) &&
        (params->asset_library_ref.type == ASSET_LIBRARY_CUSTOM))
    {
      const bUserAssetLibrary *user_library = BKE_preferences_asset_library_find_index(
          &U, params->asset_library_ref.custom_library_index);
      if (user_library && user_library->flag & ASSET_LIBRARY_USE_REMOTE_URL) {
        /* Don't allow linking with remote libraries. */
        continue;
      }
    }

    switch (eFileAssetImportMethod(item.value)) {
      case FILE_ASSET_IMPORT_APPEND_REUSE: {
        if (U.experimental.no_data_block_packing) {
          r_items.append(item);
        }
        break;
      }
      case FILE_ASSET_IMPORT_PACK: {
        if (!U.experimental.no_data_block_packing) {
          r_items.append(item);
        }
        break;
      }
      default: {
        r_items.append(item);
        break;
      }
    }
  }
  return r_items;
}

static ARegion *rna_SpaceProject_main_region_get(PointerRNA *ptr)
{
  if (!ptr->owner_id || (GS(ptr->owner_id->name) != ID_SCR)) {
    return nullptr;
  }

  const bScreen *screen = blender::id_cast<bScreen *>(ptr->owner_id);
  const SpaceProject *space_project = static_cast<SpaceProject *>(ptr->data);

  return BKE_screen_find_region_in_space(
      screen, reinterpret_cast<const SpaceLink *>(space_project), RGN_TYPE_WINDOW);
}

static int rna_SpaceProject_active_section_get(PointerRNA *ptr)
{
  ARegion *main_region = rna_SpaceProject_main_region_get(ptr);
  return rna_region_active_panel_category_get(main_region);
}
static void rna_SpaceProject_active_section_set(PointerRNA *ptr, int value)
{
  ARegion *main_region = rna_SpaceProject_main_region_get(ptr);
  rna_region_active_panel_category_set(main_region, value);
}
Span<EnumPropertyItem> rna_SpaceProject_active_section_itemf(bContext * /*C*/,
                                                             PointerRNA *ptr,
                                                             PropertyRNA * /*prop*/,
                                                             Vector<EnumPropertyItem> &r_items)
{
  ARegion *main_region = rna_SpaceProject_main_region_get(ptr);
  return rna_region_active_panel_category_itemf(main_region, r_items);
}

}  // namespace blender

#else

namespace blender {

static const EnumPropertyItem dt_uv_items[] = {
    {SI_UVDT_OUTLINE, "OUTLINE", 0, "Outline", "Display white edges with black outline"},
    {SI_UVDT_DASH, "DASH", 0, "Dash", "Display dashed black-white edges"},
    {SI_UVDT_BLACK, "BLACK", 0, "Black", "Display black edges"},
    {SI_UVDT_WHITE, "WHITE", 0, "White", "Display white edges"},
};

static IDFilterEnumPropertyItem rna_enum_space_file_id_filter_categories[] = {
    /* Categories */
    {FILTER_ID_SCE, "category_scene", ICON_SCENE_DATA, "Scenes", "Show scenes"},
    {FILTER_ID_AC, "category_animation", ICON_ANIM_DATA, "Animations", "Show animation data"},
    {FILTER_ID_OB | FILTER_ID_GR,
     "category_object",
     ICON_GROUP,
     "Objects & Collections",
     "Show objects and collections"},
    {FILTER_ID_AR | FILTER_ID_CU_LEGACY | FILTER_ID_LT | FILTER_ID_MB | FILTER_ID_ME |
         FILTER_ID_CV | FILTER_ID_PT | FILTER_ID_VO,
     "category_geometry",
     ICON_GEOMETRY_NODES,
     "Geometry",
     "Show meshes, curves, lattice, armatures and metaballs data"},
    {FILTER_ID_LS | FILTER_ID_MA | FILTER_ID_NT | FILTER_ID_TE,
     "category_shading",
     ICON_MATERIAL_DATA,
     "Shading",
     "Show materials, node-trees, textures and Freestyle's line-styles"},
    {FILTER_ID_IM | FILTER_ID_MC | FILTER_ID_MSK | FILTER_ID_SO,
     "category_image",
     ICON_IMAGE_DATA,
     "Images & Sounds",
     "Show images, movie clips, sounds and masks"},
    {FILTER_ID_CA | FILTER_ID_LA | FILTER_ID_LP | FILTER_ID_SPK | FILTER_ID_WO,
     "category_environment",
     ICON_WORLD_DATA,
     "Environment",
     "Show worlds, lights, cameras and speakers"},
    {FILTER_ID_BR | FILTER_ID_GD_LEGACY | FILTER_ID_PA | FILTER_ID_PAL | FILTER_ID_PC |
         FILTER_ID_TXT | FILTER_ID_VF | FILTER_ID_CF | FILTER_ID_WS,
     "category_misc",
     ICON_GREASEPENCIL,
     "Miscellaneous",
     "Show other data types"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_space_generic_show_region_toggles(rna::StructBuilder srna,
                                                      int region_type_mask)
{
#  define DEF_SHOW_REGION_PROPERTY(identifier, label_, description_) \
    { \
      srna.add_bool(STRINGIFY(identifier)) \
          .context_update() \
          .funcs(STRINGIFY(rna_Space_##identifier##_get), \
                 STRINGIFY(rna_Space_##identifier##_set)) \
          .label(label_) \
          .description(description_) \
          .update(STRINGIFY(rna_Space_##identifier##_update)); \
    } \
    ((void)0)

  if (region_type_mask & (1 << RGN_TYPE_TOOL_HEADER)) {
    region_type_mask &= ~(1 << RGN_TYPE_TOOL_HEADER);
    DEF_SHOW_REGION_PROPERTY(show_region_tool_header, "Tool Settings", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_HEADER)) {
    region_type_mask &= ~(1 << RGN_TYPE_HEADER);
    DEF_SHOW_REGION_PROPERTY(show_region_header, "Header", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_FOOTER)) {
    region_type_mask &= ~(1 << RGN_TYPE_FOOTER);
    DEF_SHOW_REGION_PROPERTY(show_region_footer, "Footer", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_TOOLS)) {
    region_type_mask &= ~(1 << RGN_TYPE_TOOLS);
    DEF_SHOW_REGION_PROPERTY(show_region_toolbar, "Toolbar", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_TOOL_PROPS)) {
    region_type_mask &= ~(1 << RGN_TYPE_TOOL_PROPS);
    DEF_SHOW_REGION_PROPERTY(show_region_tool_props, "Toolbar", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_CHANNELS)) {
    region_type_mask &= ~(1 << RGN_TYPE_CHANNELS);
    DEF_SHOW_REGION_PROPERTY(show_region_channels, "Channels", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_UI)) {
    region_type_mask &= ~(1 << RGN_TYPE_UI);
    DEF_SHOW_REGION_PROPERTY(show_region_ui, "Sidebar", "");
  }
  if (region_type_mask & (1 << RGN_TYPE_HUD)) {
    region_type_mask &= ~(1 << RGN_TYPE_HUD);
    DEF_SHOW_REGION_PROPERTY(show_region_hud, "Adjust Last Operation", "");
  }
  if (region_type_mask & ((1 << RGN_TYPE_ASSET_SHELF) | (1 << RGN_TYPE_ASSET_SHELF_HEADER))) {
    region_type_mask &= ~((1 << RGN_TYPE_ASSET_SHELF) | (1 << RGN_TYPE_ASSET_SHELF_HEADER));

    srna.add_bool("show_region_asset_shelf")
        .context_update()
        .funcs("rna_Space_show_region_asset_shelf_get", "rna_Space_show_region_asset_shelf_set")
        .editable_func("rna_Space_show_region_asset_shelf_editable")
        .label("Asset Shelf")
        .description(
            "Display a region with assets that may currently be relevant (such as "
            "brushes in paint modes, or poses in Pose Mode)")
        .update("rna_Space_show_region_asset_shelf_update");
  }
  BLI_assert(region_type_mask == 0);
}

static void rna_def_space(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Space");
  srna.sdna("SpaceLink")
      .label("Space")
      .description("Space data for a screen area")
      .path_func("BKE_screen_path_to_space")
      .refine_func("rna_Space_refine");

  srna.add_enum("type")
      .sdna("spacetype")
      .items(rna_enum_space_type_items)
      /* When making this editable, take care for the special case of global areas
       * (see rna_Area_type_set). */
      .editable(false)
      .label("Type")
      .description("Space data type");

  /* Access to #V2D_VIEWSYNC_SCREEN_TIME. */
  srna.add_bool("show_locked_time")
      .funcs("rna_Space_view2d_sync_get", "rna_Space_view2d_sync_set")
      .label("Sync Visible Range")
      .description("Synchronize the visible timeline range with other time-based editors")
      .update(NC_SPACE | ND_SPACE_TIME, "rna_Space_view2d_sync_update");

  rna_def_space_generic_show_region_toggles(srna, (1 << RGN_TYPE_HEADER));
}

/* for all spaces that use a mask */
static void rna_def_space_mask_info(rna::StructBuilder srna,
                                    int noteflag,
                                    const char *mask_set_func)
{
  static const EnumPropertyItem overlay_mode_items[] = {
      {MASK_OVERLAY_ALPHACHANNEL,
       "ALPHACHANNEL",
       ICON_NONE,
       "Alpha Channel",
       "Show alpha channel of the mask"},
      {MASK_OVERLAY_COMBINED,
       "COMBINED",
       ICON_NONE,
       "Combined",
       "Combine space background image with the mask"},
  };

  srna.add_pointer("mask")
      .sdna("mask_info.mask")
      .editable()
      .id_refcount(false)
      .label("Mask")
      .description("Mask displayed and edited in this space")
      .funcs(nullptr, mask_set_func)
      .update(noteflag);

  /* mask drawing */
  srna.add_enum("mask_display_type")
      .sdna("mask_info.draw_type")
      .items(dt_uv_items)
      .label("Edge Display Type")
      .description("Display type for mask splines")
      .update(noteflag);

  srna.add_bool("show_mask_spline")
      .sdna("mask_info.draw_flag", MASK_DRAWFLAG_SPLINE)
      .label("Show Mask Spline")
      .update(noteflag);

  srna.add_bool("show_mask_overlay")
      .sdna("mask_info.draw_flag", MASK_DRAWFLAG_OVERLAY)
      .label("Show Mask Overlay")
      .update(noteflag);

  srna.add_enum("mask_overlay_mode")
      .sdna("mask_info.overlay_mode")
      .items(overlay_mode_items)
      .label("Overlay Mode")
      .description("Overlay mode of rasterized mask")
      .update(noteflag);

  srna.add_float("blend_factor", PROP_FACTOR)
      .sdna("mask_info.blend_factor")
      .range(0.0f, 1.0f)
      .step(0.1)
      .precision(1)
      .label("Blending Factor")
      .description("Overlay blending factor of rasterized mask")
      .update(noteflag);
}

static void rna_def_space_image_uv(BlenderRNA *brna)
{
  static const EnumPropertyItem dt_uvstretch_items[] = {
      {SI_UVDT_STRETCH_ANGLE, "ANGLE", 0, "Angle", "Angular distortion between UV and 3D angles"},
      {SI_UVDT_STRETCH_AREA, "AREA", 0, "Area", "Area distortion between UV and 3D faces"},
  };

  static const EnumPropertyItem pixel_round_mode_items[] = {
      {SI_PIXEL_ROUND_DISABLED, "DISABLED", 0, "Disabled", "Don't round to pixels"},
      {SI_PIXEL_ROUND_CORNER, "CORNER", 0, "Corner", "Round to pixel corners"},
      {SI_PIXEL_ROUND_CENTER, "CENTER", 0, "Center", "Round to pixel centers"},
  };

  static const EnumPropertyItem grid_shape_source_items[] = {
      {SI_GRID_SHAPE_DYNAMIC, "DYNAMIC", 0, "Dynamic", "Dynamic grid"},
      {SI_GRID_SHAPE_FIXED, "FIXED", 0, "Fixed", "Manually set grid divisions"},
      {SI_GRID_SHAPE_PIXEL, "PIXEL", 0, "Pixel", "Grid aligns with pixels from image"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceUVEditor");
  srna.sdna("SpaceImage")
      .nested(brna, "SpaceImageEditor")
      .path_func("rna_SpaceUVEditor_path")
      .label("Space UV Editor")
      .description("UV editor data for the image editor space");

  /* drawing */
  srna.add_enum("edge_display_type")
      .sdna("dt_uv")
      .items(dt_uv_items)
      .label("Display As")
      .description("Display style for UV edges")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_stretch")
      .sdna("flag", SI_DRAW_STRETCH)
      .label("Display Stretch")
      .description(
          "Display faces colored according to the difference in shape between UVs and "
          "their 3D coordinates (blue for low distortion, red for high distortion)")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_enum("display_stretch_type")
      .sdna("dt_uvstretch")
      .items(dt_uvstretch_items)
      .label("Display Stretch Type")
      .description("Type of stretch to display")
      .translation_context(BLT_I18NCONTEXT_ID_MESH)
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_modified_edges")
      .sdna("flag", SI_DRAWSHADOW)
      .label("Display Modified Edges")
      .description("Display edges after modifiers are applied")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_metadata")
      .sdna("flag", SI_DRAW_METADATA)
      .label("Show Metadata")
      .description("Display metadata properties of the image")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_uv")
      .sdna_negative("flag", SI_NO_DRAW_UV_GUIDE)
      .label("Display UVs")
      .description("Display overlay of UV layer")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_pixel_coords")
      .sdna_negative("flag", SI_COORDFLOATS)
      .label("Pixel Coordinates")
      .description("Display UV coordinates in pixels rather than from 0.0 to 1.0")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_faces")
      .sdna_negative("flag", SI_NO_DRAWFACES)
      .label("Display Faces")
      .description("Display faces over the image")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_int_array("tile_grid_shape", 2, PROP_XYZ)
      .sdna("tile_grid_shape")
      .default_value(1)
      .range(1, 100)
      .funcs(nullptr, "rna_SpaceUVEditor_tile_grid_shape_set")
      .label("Tile Grid Shape")
      .description("How many tiles will be shown in the background")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_grid_over_image")
      .sdna("flag", SI_GRID_OVER_IMAGE)
      .default_value(true)
      .label("Grid Over Image")
      .description("Show the grid over the image")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_enum("grid_shape_source")
      .items(grid_shape_source_items)
      .label("Grid Shape Source")
      .description("Specify source for the grid shape")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_int_array("custom_grid_subdivisions", 2, PROP_XYZ)
      .sdna("custom_grid_subdiv")
      .default_value(10)
      .range(1, 5000)
      .funcs(nullptr, "rna_SpaceUVEditor_custom_grid_subdiv_set")
      .label("Dynamic Grid Size")
      .description("Number of grid units in UV space that make one UV Unit")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_float("uv_opacity", PROP_FACTOR)
      .sdna("uv_opacity")
      .range(0.0f, 1.0f)
      .label("UV Opacity")
      .description("Opacity of UV overlays")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_float("uv_face_opacity", PROP_FACTOR)
      .sdna("uv_face_opacity")
      .range(0.0f, 1.0f)
      .label("UV Face Opacity")
      .description("Opacity of faces in UV overlays")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_float("uv_edge_opacity", PROP_FACTOR)
      .sdna("uv_edge_opacity")
      .range(0.0f, 1.0f)
      .label("UV Edge Opacity")
      .description("Opacity of edges in UV overlays")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_float("stretch_opacity", PROP_FACTOR)
      .sdna("stretch_opacity")
      .range(0.0f, 1.0f)
      .label("Stretch Opacity")
      .description("Opacity of the UV Stretch overlay")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_enum("pixel_round_mode")
      .items(pixel_round_mode_items)
      .label("Round to Pixels")
      .description("Round UVs to pixels while editing")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("lock_bounds")
      .sdna("flag", SI_CLIP_UV)
      .label("Constrain to Image Bounds")
      .description("Constraint to stay within the image bounds while editing")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("use_live_unwrap")
      .sdna("flag", SI_LIVE_UNWRAP)
      .label("Live Unwrap")
      .description("Continuously unwrap the selected UV island while transforming pinned vertices")
      .update(NC_SPACE | ND_SPACE_IMAGE);
}

static void rna_def_space_outliner(BlenderRNA *brna)
{
  static const EnumPropertyItem display_mode_items[] = {
      {SO_SCENES,
       "SCENES",
       ICON_SCENE_DATA,
       "Scenes",
       "Display scenes and their view layers, collections and objects"},
      {SO_VIEW_LAYER,
       "VIEW_LAYER",
       ICON_RENDER_RESULT,
       "View Layer",
       "Display collections and objects in the view layer"},
      {SO_SEQUENCE,
       "SEQUENCE",
       ICON_SEQUENCE,
       "Video Sequencer",
       "Display data belonging to the Video Sequencer"},
      {SO_LIBRARIES,
       "LIBRARIES",
       ICON_FILE_BLEND,
       "Blender File",
       "Display data of current file and linked libraries"},
      {SO_DATA_API,
       "DATA_API",
       ICON_RNA,
       "Data API",
       "Display low level Blender data and its properties"},
      {SO_OVERRIDES_LIBRARY,
       "LIBRARY_OVERRIDES",
       ICON_LIBRARY_DATA_OVERRIDE,
       "Library Overrides",
       "Display data-blocks with library overrides and list their overridden properties"},
      {SO_ID_ORPHANS,
       "ORPHAN_DATA",
       ICON_ORPHAN_DATA,
       "Unused Data",
       "Display data that is unused and/or will be lost when the file is reloaded"},
  };

  static const EnumPropertyItem rna_enum_space_outliner_sort_method_items[] = {
      {SO_SORT_ALPHA, "ALPHA", 0, "Alphabetical", "Order items alphabetically"},
      {SO_SORT_CUSTOM, "CUSTOM", 0, "Custom", "Order items manually"},
      {SO_SORT_NONE,
       "NONE",
       0,
       "No Sorting",
       "Order items according to the actual internal data (matches the order in which "
       "operators will typically process them when working on collections/objects "
       "hierarchies)"},
  };

  static const EnumPropertyItem lib_override_view_mode[] = {
      {SO_LIB_OVERRIDE_VIEW_PROPERTIES,
       "PROPERTIES",
       ICON_NONE,
       "Properties",
       "Display all local override data-blocks with their overridden properties and buttons to "
       "edit them"},
      {SO_LIB_OVERRIDE_VIEW_HIERARCHIES,
       "HIERARCHIES",
       ICON_NONE,
       "Hierarchies",
       "Display library override relationships"},
  };

  static const EnumPropertyItem filter_state_items[] = {
      {SO_FILTER_OB_ALL, "ALL", 0, "All", "Show all objects in the view layer"},
      {SO_FILTER_OB_VISIBLE, "VISIBLE", 0, "Visible", "Show visible objects"},
      {SO_FILTER_OB_SELECTED, "SELECTED", 0, "Selected", "Show selected objects"},
      {SO_FILTER_OB_ACTIVE, "ACTIVE", 0, "Active", "Show only the active object"},
      {SO_FILTER_OB_SELECTABLE, "SELECTABLE", 0, "Selectable", "Show only selectable objects"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceOutliner", "Space");
  srna.sdna("SpaceOutliner").label("Space Outliner").description("Outliner space data");

  srna.add_enum("display_mode")
      .sdna("outlinevis")
      .items(display_mode_items)
      .label("Display Mode")
      .description("Type of information to display")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_enum("lib_override_view_mode")
      .items(lib_override_view_mode)
      .label("Library Override View Mode")
      .description("Choose different visualizations of library override data")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_string("filter_text")
      .sdna("search_string")
      .label("Display Filter")
      .description("Live search filtering string")
      .textedit_update()
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_case_sensitive")
      .sdna("search_flags", SO_FIND_CASE_SENSITIVE)
      .label("Case Sensitive Matches Only")
      .description("Only use case sensitive matches of search string")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_complete")
      .sdna("search_flags", SO_FIND_COMPLETE)
      .label("Complete Matches Only")
      .description("Only use complete matches of search string")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_enum("sort_method")
      .items(rna_enum_space_outliner_sort_method_items)
      .label("Sort Method")
      .description("Sorting method for Outliner elements")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_sync_select")
      .sdna("flag", SO_SYNC_SELECT)
      .label("Sync Outliner Selection")
      .description("Sync outliner selection with other editors")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_mode_column")
      .sdna("flag", SO_MODE_COLUMN)
      .label("Show Mode Column")
      .description("Show the mode column for mode toggle and activation")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("scroll_to_active")
      .sdna("flag", SO_SCROLL_TO_ACTIVE)
      .label("Scroll to Active")
      .description("Scroll the active item into view when it changes outside of the outliner")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("expand_on_focus")
      .sdna("flag", SO_EXPAND_ON_FOCUS)
      .label("Expand on Focus")
      .description("Uncollapse the active item when scrolling it into view")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_users_column")
      .sdna("flag", SO_USERS_COLUMN)
      .label("Show Users Column")
      .description("Display a column showing the number of users for each data-block")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Granular restriction column option. */
  srna.add_bool("show_restrict_column_enable")
      .sdna("show_restrict_flags", SO_RESTRICT_ENABLE)
      .label("Exclude from View Layer")
      .description("Exclude from view layer")
      .icon(ICON_CHECKBOX_HLT)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_select")
      .sdna("show_restrict_flags", SO_RESTRICT_SELECT)
      .label("Selectable")
      .description("Selectable")
      .icon(ICON_RESTRICT_SELECT_OFF)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_hide")
      .sdna("show_restrict_flags", SO_RESTRICT_HIDE)
      .label("Hide in Viewport")
      .description("Temporarily hide in viewport")
      .icon(ICON_HIDE_OFF)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_viewport")
      .sdna("show_restrict_flags", SO_RESTRICT_VIEWPORT)
      .label("Disable in Viewports")
      .description("Globally disable in viewports")
      .icon(ICON_RESTRICT_VIEW_OFF)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_render")
      .sdna("show_restrict_flags", SO_RESTRICT_RENDER)
      .label("Disable in Renders")
      .description("Globally disable in renders")
      .icon(ICON_RESTRICT_RENDER_OFF)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_holdout")
      .sdna("show_restrict_flags", SO_RESTRICT_HOLDOUT)
      .label("Holdout")
      .description("Holdout")
      .icon(ICON_HOLDOUT_ON)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_restrict_column_indirect_only")
      .sdna("show_restrict_flags", SO_RESTRICT_INDIRECT_ONLY)
      .label("Indirect Only")
      .description("Indirect only")
      .icon(ICON_INDIRECT_ONLY_ON)
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Filters. */
  srna.add_bool("use_filter_object")
      .sdna_negative("filter", SO_FILTER_NO_OBJECT)
      .label("Filter Objects")
      .description("Show objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_content")
      .sdna_negative("filter", SO_FILTER_NO_OB_CONTENT)
      .label("Show Object Contents")
      .description("Show what is inside the objects elements")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_children")
      .sdna_negative("filter", SO_FILTER_NO_CHILDREN)
      .label("Show Object Children")
      .description("Show children")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_collection")
      .sdna_negative("filter", SO_FILTER_NO_COLLECTION)
      .label("Show Collections")
      .description("Show collections")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_view_layers")
      .sdna_negative("filter", SO_FILTER_NO_VIEW_LAYERS)
      .label("Show All View Layers")
      .description("Show all the view layers")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Filters object state. */
  srna.add_enum("filter_state")
      .sdna("filter_state")
      .items(filter_state_items)
      .label("Object State Filter")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("filter_invert")
      .sdna("filter", SO_FILTER_OB_STATE_INVERSE)
      .label("Invert")
      .description("Invert the object state filter")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Filters object type. */
  srna.add_bool("use_filter_object_mesh")
      .sdna_negative("filter", SO_FILTER_NO_OB_MESH)
      .label("Show Meshes")
      .description("Show mesh objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_armature")
      .sdna_negative("filter", SO_FILTER_NO_OB_ARMATURE)
      .label("Show Armatures")
      .description("Show armature objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_empty")
      .sdna_negative("filter", SO_FILTER_NO_OB_EMPTY)
      .label("Show Empties")
      .description("Show empty objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_light")
      .sdna_negative("filter", SO_FILTER_NO_OB_LAMP)
      .label("Show Lights")
      .description("Show light objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_camera")
      .sdna_negative("filter", SO_FILTER_NO_OB_CAMERA)
      .label("Show Cameras")
      .description("Show camera objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_grease_pencil")
      .sdna_negative("filter", SO_FILTER_NO_OB_GREASE_PENCIL)
      .label("Show Grease Pencil")
      .description("Show Grease Pencil objects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_others")
      .sdna_negative("filter", SO_FILTER_NO_OB_OTHERS)
      .label("Show Other Objects")
      .description("Show curves, lattices, light probes, fonts, ...")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Libraries filter. */
  srna.add_bool("use_filter_id_type")
      .sdna("filter", SO_FILTER_ID_TYPE)
      .label("Filter by Type")
      .description("Show only data-blocks of one type")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_enum("filter_id_type")
      .sdna("filter_id_type")
      .items(rna_enum_id_type_items)
      .label("Filter by Type")
      .description("Data-block type to show")
      .translation_context(BLT_I18NCONTEXT_ID_ID);

  srna.add_bool("use_filter_lib_override_system")
      .sdna("filter", SO_FILTER_SHOW_SYSTEM_OVERRIDES)
      .label("Show System Overrides")
      .description(
          "For libraries with overrides created, show the overridden values that are "
          "defined/controlled automatically (e.g. to make users of an overridden data-block point "
          "to "
          "the override data, not the original linked data)")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  /* Object data filters. */
  srna.add_bool("use_filter_object_data")
      .sdna_negative("filter", SO_FILTER_NO_OB_DATA)
      .label("Show Object Data")
      .description("Show object data")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_animation")
      .sdna_negative("filter", SO_FILTER_NO_OB_ANIMATION)
      .label("Show Animation Data")
      .description("Show animation data")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_constraints")
      .sdna_negative("filter", SO_FILTER_NO_OB_CONSTRAINTS)
      .label("Show Object Constraints")
      .description("Show object constraints")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_shape_keys")
      .sdna_negative("filter", SO_FILTER_NO_OB_SHAPE_KEYS)
      .label("Show Object Shape Keys")
      .description("Show object shape keys")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_materials")
      .sdna_negative("filter", SO_FILTER_NO_OB_MATERIAL)
      .label("Show Object Materials")
      .description("Show object materials")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_vertex_groups")
      .sdna_negative("filter", SO_FILTER_NO_OB_DEFGROUP)
      .label("Show Object Vertex Groups")
      .description("Show object vertex groups")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_object_modifiers")
      .sdna_negative("filter", SO_FILTER_NO_OB_MODIFIERS)
      .label("Show Object Modifiers")
      .description("Show object modifiers")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_bone_collections")
      .sdna_negative("filter", SO_FILTER_NO_ARMATURE_BONE_COLLECTION)
      .label("Show Bone Collections")
      .description("Show armature bone collections")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_grease_pencil_effects")
      .sdna_negative("filter", SO_FILTER_NO_GREASE_PENCIL_EFFECTS)
      .label("Show Grease Pencil Effects")
      .description("Show grease pencil effects")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("show_indirect_children_objects")
      .sdna_negative("filter", SO_FILTER_NO_INDIRECT_OBJECT_CHILDREN)
      .label("Show Indirect Objects")
      .description("Show children objects that are in different collections")
      .update(NC_SPACE | ND_SPACE_OUTLINER);

  srna.add_bool("use_filter_pose_bones")
      .sdna_negative("filter", SO_FILTER_NO_POSE_BONES)
      .label("Show Pose Bones")
      .description("Show pose bones of armatures")
      .update(NC_SPACE | ND_SPACE_OUTLINER);
}

static void rna_def_space_view3d_shading(BlenderRNA *brna)
{
  static const EnumPropertyItem background_type_items[] = {
      {V3D_SHADING_BACKGROUND_THEME, "THEME", 0, "Theme", "Use the theme for background color"},
      {V3D_SHADING_BACKGROUND_WORLD, "WORLD", 0, "World", "Use the world for background color"},
      {V3D_SHADING_BACKGROUND_VIEWPORT,
       "VIEWPORT",
       0,
       "Custom",
       "Use a custom color limited to this viewport only"},
  };

  static const EnumPropertyItem cavity_type_items[] = {
      {V3D_SHADING_CAVITY_SSAO,
       "WORLD",
       0,
       "World",
       "Cavity shading computed in world space, useful for larger-scale occlusion"},
      {V3D_SHADING_CAVITY_CURVATURE,
       "SCREEN",
       0,
       "Screen",
       "Curvature-based shading, useful for making fine details more visible"},
      {V3D_SHADING_CAVITY_BOTH, "BOTH", 0, "Both", "Use both effects simultaneously"},
  };

  static const EnumPropertyItem use_compositor_items[] = {
      {V3D_SHADING_USE_COMPOSITOR_DISABLED,
       "DISABLED",
       0,
       "Disabled",
       "The compositor is disabled"},
      {V3D_SHADING_USE_COMPOSITOR_CAMERA,
       "CAMERA",
       0,
       "Camera",
       "The compositor is enabled only in camera view"},
      {V3D_SHADING_USE_COMPOSITOR_ALWAYS,
       "ALWAYS",
       0,
       "Always",
       "The compositor is always enabled regardless of the view"},
  };

  /* Note these settings are used for both 3D viewport and the OpenGL render
   * engine in the scene, so can't assume to always be part of a screen. */
  rna::StructBuilder srna = rna::add_struct(brna, "View3DShading");
  srna.path_func("rna_View3DShading_path")
      .label("3D View Shading Settings")
      .description("Settings for shading in the 3D viewport")
      .system_idprops_func("rna_View3DShading_idprops");

  srna.add_enum("type")
      .items(rna_enum_shading_type_items)
      .funcs("rna_3DViewShading_type_get",
             "rna_3DViewShading_type_set",
             "rna_3DViewShading_type_itemf")
      .label("Viewport Shading")
      .description("Method to display/shade objects in the 3D View")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING, "rna_3DViewShading_type_update");

  srna.add_enum("light")
      .sdna("light")
      .items(rna_enum_viewport_lighting_items)
      .label("Lighting")
      .description("Lighting Method for Solid/Texture Viewport Shading")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_object_outline")
      .sdna("flag", V3D_SHADING_OBJECT_OUTLINE)
      .animatable(false)
      .label("Outline")
      .description("Show Object Outline")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("studio_light")
      .items(rna_enum_studio_light_items)
      .default_value(0)
      .funcs("rna_View3DShading_studio_light_get",
             "rna_View3DShading_studio_light_set",
             "rna_View3DShading_studio_light_itemf")
      .label("Studiolight")
      .description("Studio lighting setup")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_world_space_lighting")
      .sdna("flag", V3D_SHADING_WORLD_ORIENTATION)
      .animatable(false)
      .label("World Space Lighting")
      .description("Make the lighting fixed and not follow the camera")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_backface_culling")
      .sdna("flag", V3D_SHADING_BACKFACE_CULLING)
      .label("Backface Culling")
      .description("Use back face culling to hide the back side of faces")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_cavity")
      .sdna("flag", V3D_SHADING_CAVITY)
      .animatable(false)
      .label("Cavity")
      .description("Show Cavity")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("cavity_type")
      .items(cavity_type_items)
      .label("Cavity Type")
      .description("Way to display the cavity shading")
      .translation_context(BLT_I18NCONTEXT_EDITOR_VIEW3D)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("curvature_ridge_factor", PROP_FACTOR)
      .sdna("curvature_ridge_factor")
      .label("Curvature Ridge")
      .description("Factor for the curvature ridges")
      .range(0.0f, 2.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("curvature_valley_factor", PROP_FACTOR)
      .sdna("curvature_valley_factor")
      .label("Curvature Valley")
      .description("Factor for the curvature valleys")
      .range(0.0f, 2.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("cavity_ridge_factor", PROP_FACTOR)
      .sdna("cavity_ridge_factor")
      .label("Cavity Ridge")
      .description("Factor for the cavity ridges")
      .range(0.0f, 250.0f)
      .soft_range(0.00f, 2.5f)
      .step(1)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("cavity_valley_factor", PROP_FACTOR)
      .sdna("cavity_valley_factor")
      .label("Cavity Valley")
      .description("Factor for the cavity valleys")
      .range(0.0f, 250.0f)
      .soft_range(0.00f, 2.5f)
      .step(1)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  RNA_define_verify_sdna(false);
  srna.add_pointer("selected_studio_light")
      .struct_type("StudioLight")
      .label("Studio Light")
      .description("Selected StudioLight")
      .funcs("rna_View3DShading_selected_studio_light_get")
      .animatable(false)
      .editable(false);
  RNA_define_verify_sdna(true);

  srna.add_float("studiolight_rotate_z", PROP_ANGLE)
      .sdna("studiolight_rot_z")
      .label("Studiolight Rotation")
      .description("Rotation of the studiolight around the Z-Axis")
      .range(-M_PI, M_PI)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("studiolight_intensity", PROP_FACTOR)
      .sdna("studiolight_intensity")
      .animatable(false)
      .label("Strength")
      .description("Strength of the studiolight")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("studiolight_background_alpha", PROP_FACTOR)
      .sdna("studiolight_background")
      .label("World Opacity")
      .description("Show the studiolight in the background")
      .range(0.0f, 1.0f)
      .step(1)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("studiolight_background_blur", PROP_FACTOR)
      .sdna("studiolight_blur")
      .label("Blur")
      .description("Blur the studiolight in the background")
      .default_value(0.5f)
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_studiolight_view_rotation")
      .sdna_negative("flag", V3D_SHADING_STUDIOLIGHT_VIEW_ROTATION)
      .animatable(false)
      .label("World Space Lighting")
      .description("Make the HDR rotation fixed and not follow the camera")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("color_type")
      .sdna("color_type")
      .items(rna_enum_shading_color_type_items)
      .label("Color")
      .description("Color Type")
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("wireframe_color_type")
      .sdna("wire_color_type")
      .items(rna_enum_shading_wire_color_type_items)
      .label("Wire Color")
      .description("Wire Color Type")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float_array("single_color", 3, PROP_COLOR)
      .sdna("single_color")
      .label("Color")
      .description("Color for single color mode")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("background_type")
      .items(background_type_items)
      .label("Background")
      .description("Way to display the background")
      .translation_context(BLT_I18NCONTEXT_EDITOR_VIEW3D)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float_array("background_color", 3, PROP_COLOR)
      .label("Background Color")
      .description("Color for custom background color")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_shadows")
      .sdna("flag", V3D_SHADING_SHADOW)
      .animatable(false)
      .label("Shadow")
      .description("Show Shadow")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_xray")
      .sdna("flag", V3D_SHADING_XRAY)
      .animatable(false)
      .label("Show X-Ray")
      .description("Show whole scene transparent")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_xray_wireframe")
      .sdna("flag", V3D_SHADING_XRAY_WIREFRAME)
      .animatable(false)
      .label("Show X-Ray")
      .description("Show whole scene transparent")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("xray_alpha", PROP_FACTOR)
      .sdna("xray_alpha")
      .label("X-Ray Opacity")
      .description("Amount of opacity to use")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("xray_alpha_wireframe", PROP_FACTOR)
      .sdna("xray_alpha_wire")
      .label("X-Ray Opacity")
      .description("Amount of opacity to use")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_dof")
      .sdna("flag", V3D_SHADING_DEPTH_OF_FIELD)
      .animatable(false)
      .label("Depth Of Field")
      .description("Use depth of field on viewport using the values from the active camera")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_scene_lights")
      .sdna("flag", V3D_SHADING_SCENE_LIGHTS)
      .default_value(false)
      .animatable(false)
      .label("Scene Lights")
      .description("Render lights and light probes of the scene")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_scene_world")
      .sdna("flag", V3D_SHADING_SCENE_WORLD)
      .default_value(false)
      .animatable(false)
      .label("Scene World")
      .description("Use scene world for lighting")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_scene_lights_render")
      .sdna("flag", V3D_SHADING_SCENE_LIGHTS_RENDER)
      .animatable(false)
      .label("Scene Lights")
      .description("Render lights and light probes of the scene")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("use_scene_world_render")
      .sdna("flag", V3D_SHADING_SCENE_WORLD_RENDER)
      .animatable(false)
      .label("Scene World")
      .description("Use scene world for lighting")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_specular_highlight")
      .sdna("flag", V3D_SHADING_SPECULAR_HIGHLIGHT)
      .animatable(false)
      .label("Specular Highlights")
      .description("Render specular highlights")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float_array("object_outline_color", 3, PROP_COLOR)
      .sdna("object_outline_color")
      .label("Outline Color")
      .description("Color for object outline")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_float("shadow_intensity", PROP_FACTOR)
      .sdna("shadow_intensity")
      .label("Shadow Intensity")
      .description("Darkness of shadows")
      .range(0.0f, 1.0f)
      .step(1)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_enum("render_pass")
      .sdna("render_pass")
      .items(rna_enum_view3dshading_render_pass_type_items)
      .label("Render Pass")
      .description("Render Pass to show in the viewport")
      .translation_context(BLT_I18NCONTEXT_RENDER_LAYER)
      .funcs("rna_3DViewShading_render_pass_get",
             "rna_3DViewShading_render_pass_set",
             "rna_3DViewShading_render_pass_itemf")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_string("aov_name")
      .sdna("aov_name")
      .label("Shader AOV Name")
      .description("Name of the active Shader AOV")
      .hidden()
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_enum("use_compositor")
      .sdna("use_compositor")
      .items(use_compositor_items)
      .animatable(false)
      .label("Compositor")
      .description("When to preview the compositor output inside the viewport")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING,
              "rna_SpaceView3D_shading_use_compositor_update");
}

static void rna_def_space_view3d_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "View3DOverlay");
  srna.sdna("View3D")
      .nested(brna, "SpaceView3D")
      .path_func("rna_View3DOverlay_path")
      .label("3D View Overlay Settings")
      .description("Settings for display of overlays in the 3D viewport");

  srna.add_bool("show_overlays")
      .sdna_negative("flag2", V3D_HIDE_OVERLAYS)
      .label("Show Overlays")
      .description("Display overlays like gizmos and outlines")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_SpaceView3D_show_overlay_update");

  srna.add_bool("show_ortho_grid")
      .sdna("gridflag", V3D_SHOW_ORTHO_GRID)
      .label("Display Grid")
      .description("Show grid in orthographic side view")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_floor")
      .sdna("gridflag", V3D_SHOW_FLOOR)
      .label("Display Grid Floor")
      .description("Show the ground plane grid")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_axis_x")
      .sdna("gridflag", V3D_SHOW_X)
      .label("Display X Axis")
      .description("Show the X axis line")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_axis_y")
      .sdna("gridflag", V3D_SHOW_Y)
      .label("Display Y Axis")
      .description("Show the Y axis line")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_axis_z")
      .sdna("gridflag", V3D_SHOW_Z)
      .label("Display Z Axis")
      .description("Show the Z axis line")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("grid_scale")
      .sdna("grid")
      .label("Grid Scale")
      .description("Multiplier for the distance between 3D View grid lines")
      .range(0.0f, FLT_MAX)
      .soft_range(0.001f, 1000.0f)
      .step(0.1f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_int("grid_lines")
      .sdna("gridlines")
      .label("Grid Lines")
      .description("Number of grid lines to display in perspective view")
      .range(0, 1024)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_int("grid_subdivisions")
      .sdna("gridsubdiv")
      .label("Grid Subdivisions")
      .description("Number of subdivisions between grid lines")
      .range(1, 1024)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("grid_scale_unit")
      .editable(false)
      .funcs("rna_View3DOverlay_GridScaleUnit_get")
      .label("Grid Scale Unit")
      .description("Grid cell size scaled by scene unit system settings");

  srna.add_bool("show_outline_selected")
      .sdna("flag", V3D_SELECT_OUTLINE)
      .label("Outline Selected")
      .description("Show an outline highlight around selected objects")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_object_origins")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_OBJECT_ORIGINS)
      .label("Object Origins")
      .description("Show object center dots")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_object_origins_all")
      .sdna("flag", V3D_DRAW_CENTERS)
      .label("All Object Origins")
      .description("Show the object origin center dot for all (selected and unselected) objects")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_relationship_lines")
      .sdna_negative("flag", V3D_HIDE_HELPLINES)
      .label("Relationship Lines")
      .description("Show dashed lines indicating parent or constraint relationships")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_cursor")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_CURSOR)
      .label("Show 3D Cursor")
      .description("Display 3D Cursor Overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_text")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_TEXT)
      .label("Show Text")
      .description("Display overlay text")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_stats")
      .sdna("overlay.flag", V3D_OVERLAY_STATS)
      .label("Show Statistics")
      .description("Display scene statistics overlay text")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_performance")
      .sdna("overlay.flag", V3D_OVERLAY_PERFORMANCE)
      .label("Show Performance")
      .description(
          "Display viewport performance timings:\n"
          " \u2022 Evaluation: Time to evaluate the dependency graph.\n"
          " \u2022 Synchronization: Time to build the GPU buffers.")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* show camera composition guides */
  srna.add_bool("show_camera_guides")
      .sdna("flag2", V3D_SHOW_CAMERA_GUIDES)
      .label("Show Camera Guides")
      .description("Show camera composition guides")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_camera_passepartout")
      .sdna("flag2", V3D_SHOW_CAMERA_PASSEPARTOUT)
      .label("Show Passepartout")
      .description("Show camera passepartout")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extras")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_OBJECT_XTRAS)
      .label("Extras")
      .description("Object details, including empty wire, cameras and other visual guides")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_light_colors")
      .sdna("overlay.flag", V3D_OVERLAY_SHOW_LIGHT_COLORS)
      .label("Light Colors")
      .description("Show light colors")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_bones")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_BONES)
      .label("Show Bones")
      .description("Display bones (disable to show motion paths only)")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_face_orientation")
      .sdna("overlay.flag", V3D_OVERLAY_FACE_ORIENTATION)
      .animatable(false)
      .label("Face Orientation")
      .description("Show the Face Orientation Overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_fade_inactive")
      .sdna("overlay.flag", V3D_OVERLAY_FADE_INACTIVE)
      .animatable(false)
      .label("Fade Inactive Objects")
      .description("Fade inactive geometry using the viewport background color")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("fade_inactive_alpha", PROP_FACTOR)
      .sdna("overlay.fade_alpha")
      .label("Opacity")
      .description("Strength of the fade effect")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_xray_bone")
      .sdna("overlay.flag", V3D_OVERLAY_BONE_SELECT)
      .animatable(false)
      .label("Show Bone X-Ray")
      .description("Show the bone selection overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("xray_alpha_bone", PROP_FACTOR)
      .sdna("overlay.xray_alpha_bone")
      .label("Opacity")
      .description("Opacity to use for bone selection")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("bone_wire_alpha", PROP_FACTOR)
      .sdna("overlay.bone_wire_alpha")
      .label("Bone Wireframe Opacity")
      .description("Maximum opacity of bones in wireframe display mode")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_motion_paths")
      .sdna_negative("overlay.flag", V3D_OVERLAY_HIDE_MOTION_PATHS)
      .animatable(false)
      .label("Motion Paths")
      .description("Show the Motion Paths Overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_onion_skins")
      .sdna("overlay.flag", V3D_OVERLAY_ONION_SKINS)
      .animatable(false)
      .label("Onion Skins")
      .description("Show the Onion Skinning Overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_look_dev")
      .sdna("overlay.flag", V3D_OVERLAY_LOOK_DEV)
      .animatable(false)
      .label("Reference Spheres")
      .description(
          "Show reference spheres with neutral shading that react to lighting to "
          "assist in look development")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  srna.add_bool("show_wireframes")
      .sdna("overlay.flag", V3D_OVERLAY_WIREFRAMES)
      .animatable(false)
      .label("Wireframe")
      .description("Show face edges wires")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("wireframe_threshold", PROP_FACTOR)
      .label("Wireframe Threshold")
      .description(
          "Adjust the angle threshold for displaying edges "
          "(1.0 for all)")
      .range(0.0f, 1.0f)
      .animatable(false)
      .funcs("rna_View3DOverlay_wireframe_threshold_get",
             "rna_View3DOverlay_wireframe_threshold_set")
      .editable_func("rna_View3DOverlay_wireframe_threshold_editable")
      .update("rna_View3DOverlay_wireframe_threshold_update")
      .deprecated(
          "Accesses the value of the scene displayed with the viewport, "
          "use scene.display.wireframe_threshold instead",
          504,
          600);

  srna.add_float("wireframe_opacity", PROP_FACTOR)
      .sdna("overlay.wireframe_opacity")
      .label("Wireframe Opacity")
      .description(
          "Opacity of the displayed edges "
          "(1.0 for opaque)")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_viewer_attribute")
      .sdna("overlay.flag", V3D_OVERLAY_VIEWER_ATTRIBUTE)
      .animatable(false)
      .label("Viewer Node")
      .description("Show attribute overlay for active viewer node")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("viewer_attribute_opacity", PROP_FACTOR)
      .sdna("overlay.viewer_attribute_opacity")
      .label("Viewer Attribute Opacity")
      .description("Opacity of the attribute that is currently visualized")
      .range(0.0f, 1.0f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_viewer_text")
      .sdna("overlay.flag", V3D_OVERLAY_VIEWER_ATTRIBUTE_TEXT)
      .animatable(false)
      .label("View Attribute Text")
      .description("Show attribute values as text in viewport")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_paint_wire")
      .sdna("overlay.paint_flag", V3D_OVERLAY_PAINT_WIRE)
      .label("Show Wire")
      .description("Use wireframe display in painting modes")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_wpaint_contours")
      .sdna("overlay.wpaint_flag", V3D_OVERLAY_WPAINT_CONTOURS)
      .label("Show Weight Contours")
      .description("Show contour lines formed by points with the same interpolated weight")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_weight")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_WEIGHT)
      .label("Show Weights")
      .description("Display weights in editmode")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_retopology")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_RETOPOLOGY)
      .label("Retopology")
      .description(
          "Hide the solid mesh and offset the overlay towards the view. "
          "Selection is occluded by inactive geometry, unless X-Ray is enabled")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING, "rna_SpaceView3D_retopology_update");

  srna.add_float("retopology_offset", PROP_DISTANCE)
      .sdna("overlay.retopology_offset")
      .label("Retopology Offset")
      .description("Offset used to draw edit mesh in front of other geometry")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(0.1f)
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_face_normals")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FACE_NORMALS)
      .label("Display Normals")
      .description("Display face normals as lines")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_vertex_normals")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_VERT_NORMALS)
      .label("Display Vertex Normals")
      .description("Display vertex normals as lines")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_split_normals")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_LOOP_NORMALS)
      .label("Display Custom Normals")
      .description("Display vertex-per-face normals as lines")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_faces")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FACES)
      .label("Display Faces")
      .description("Display a face selection overlay")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_face_center")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FACE_DOT)
      .label("Display Face Center")
      .description("Display face center when face selection is enabled in solid shading modes")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_edge_crease")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_CREASES)
      .label("Display Creases")
      .description("Display creases created for Subdivision Surface modifier")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_edge_bevel_weight")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_BWEIGHTS)
      .label("Display Bevel Weights")
      .description("Display weights created for the Bevel modifier")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_edge_seams")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_SEAMS)
      .label("Display Seams")
      .description("Display UV unwrapping seams")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_edge_sharp")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_SHARP)
      .label("Display Sharp")
      .description("Display sharp edges, used with the Edge Split modifier")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_freestyle_edge_marks")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FREESTYLE_EDGE)
      .label("Display Freestyle Edge Marks")
      .description("Display Freestyle edge marks, used with the Freestyle renderer")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_freestyle_face_marks")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FREESTYLE_FACE)
      .label("Display Freestyle Face Marks")
      .description("Display Freestyle face marks, used with the Freestyle renderer")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_statvis")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_STATVIS)
      .label("Mesh Analysis")
      .description("Display statistical information about the mesh")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extra_edge_length")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_EDGE_LEN)
      .label("Edge Length")
      .description(
          "Display selected edge lengths, using global values when set in the transform panel")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extra_edge_angle")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_EDGE_ANG)
      .label("Edge Angle")
      .description(
          "Display selected edge angle, using global values when set in the transform panel")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extra_face_angle")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FACE_ANG)
      .label("Face Angles")
      .description(
          "Display the angles in the selected edges, "
          "using global values when set in the transform panel")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extra_face_area")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_FACE_AREA)
      .label("Face Area")
      .description(
          "Display the area of selected faces, "
          "using global values when set in the transform panel")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_extra_indices")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_INDICES)
      .label("Indices")
      .description("Display the index numbers of selected vertices, edges, and faces")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_enum("display_handle")
      .sdna("overlay.handle_display")
      .items(rna_enum_curve_display_handle_items)
      .label("Display Handles")
      .description("Limit the display of curve handles in Edit Mode")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_curve_normals")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_CU_NORMALS)
      .label("Draw Normals")
      .description("Display 3D curve normals in Edit Mode")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("normals_length", PROP_FACTOR)
      .sdna("overlay.normals_length")
      .label("Normal Size")
      .description("Display size for normals in the 3D view")
      .range(0.00001, 100000.0)
      .soft_range(0.01, 2.0)
      .step(1)
      .precision(2)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("normals_constant_screen_size", PROP_PIXEL)
      .sdna("overlay.normals_constant_screen_size")
      .label("Normal Screen Size")
      .description("Screen size for normals in the 3D view")
      .range(0.0, 100000.0)
      .soft_range(1.0, 100.0)
      .step(50)
      .precision(0)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_normals_constant_screen_size")
      .sdna("overlay.edit_flag", V3D_OVERLAY_EDIT_CONSTANT_SCREEN_SIZE_NORMALS)
      .label("Constant Screen Size Normals")
      .description("Keep size of normals constant in relation to 3D view")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("texture_paint_mode_opacity", PROP_FACTOR)
      .sdna("overlay.texture_paint_mode_opacity")
      .label("Stencil Mask Opacity")
      .description("Opacity of the texture paint mode stencil mask overlay")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("vertex_paint_mode_opacity", PROP_FACTOR)
      .sdna("overlay.vertex_paint_mode_opacity")
      .label("Stencil Mask Opacity")
      .description("Opacity of the texture paint mode stencil mask overlay")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("weight_paint_mode_opacity", PROP_FACTOR)
      .sdna("overlay.weight_paint_mode_opacity")
      .label("Weight Paint Opacity")
      .description("Opacity of the weight paint mode overlay")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("sculpt_mode_mask_opacity", PROP_FACTOR)
      .sdna("overlay.sculpt_mode_mask_opacity")
      .label("Sculpt Mask Opacity")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_sculpt_curves_cage")
      .sdna("overlay.flag", V3D_OVERLAY_SCULPT_CURVES_CAGE)
      .label("Sculpt Curves Cage")
      .description("Show original curves that are currently being edited")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("sculpt_curves_cage_opacity", PROP_FACTOR)
      .sdna("overlay.sculpt_curves_cage_opacity")
      .label("Curves Sculpt Cage Opacity")
      .description("Opacity of the cage overlay in curves sculpt mode")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("sculpt_mode_face_sets_opacity", PROP_FACTOR)
      .sdna("overlay.sculpt_mode_face_sets_opacity")
      .label("Sculpt Face Sets Opacity")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_sculpt_mask")
      .sdna("overlay.flag", V3D_OVERLAY_SCULPT_SHOW_MASK)
      .label("Sculpt Show Mask")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_sculpt_face_sets")
      .sdna("overlay.flag", V3D_OVERLAY_SCULPT_SHOW_FACE_SETS)
      .label("Sculpt Show Face Sets")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* grease pencil paper settings */
  srna.add_bool("show_annotation")
      .sdna("flag2", V3D_SHOW_ANNOTATION)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_fade_objects")
      .sdna("gp_flag", V3D_GP_FADE_OBJECTS)
      .label("Fade Objects")
      .description("Fade all viewport objects with a full color layer to improve visibility")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_grid")
      .sdna("gp_flag", V3D_GP_SHOW_GRID)
      .label("Use Grid")
      .description("Display a grid over Grease Pencil paper")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_fade_layers")
      .sdna("gp_flag", V3D_GP_FADE_NOACTIVE_LAYERS)
      .label("Fade Layers")
      .description("Toggle fading of Grease Pencil layers except the active one")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_fade_gp_objects")
      .sdna("gp_flag", V3D_GP_FADE_NOACTIVE_GPENCIL)
      .label("Fade Grease Pencil Objects")
      .description("Fade Grease Pencil Objects, except the active one")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_canvas_xray")
      .sdna("gp_flag", V3D_GP_SHOW_GRID_XRAY)
      .label("Canvas X-Ray")
      .description("Show Canvas grid in front")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_show_directions")
      .sdna("gp_flag", V3D_GP_SHOW_STROKE_DIRECTION)
      .label("Stroke Direction")
      .description(
          "Show stroke drawing direction with a bigger green dot (start) "
          "and smaller red dot (end) points")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_show_material_name")
      .sdna("gp_flag", V3D_GP_SHOW_MATERIAL_NAME)
      .label("Stroke Material Name")
      .description("Show material name assigned to each stroke")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("gpencil_grid_opacity")
      .sdna("overlay.gpencil_grid_opacity")
      .range(0.1f, 1.0f)
      .label("Opacity")
      .description("Canvas grid opacity")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float_array("gpencil_grid_color", 3, PROP_COLOR)
      .sdna("overlay.gpencil_grid_color")
      .label("Grid Color")
      .description("Canvas grid color")
      .range(0.0f, 1.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float_array("gpencil_grid_scale", 2, PROP_XYZ)
      .sdna("overlay.gpencil_grid_scale")
      .label("Scale")
      .description("Canvas grid scale")
      .range(0.0f, FLT_MAX)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float_array("gpencil_grid_offset", 2, PROP_DISTANCE)
      .sdna("overlay.gpencil_grid_offset")
      .label("Offset")
      .description("Canvas grid offset")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_int("gpencil_grid_subdivisions")
      .sdna("overlay.gpencil_grid_subdivisions")
      .range(1, 100)
      .label("Subdivisions")
      .description("Canvas grid subdivisions")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Paper opacity factor */
  srna.add_float("gpencil_fade_objects")
      .sdna("overlay.gpencil_paper_opacity")
      .range(0.0f, 1.0f)
      .label("Opacity")
      .description("Fade factor")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Paper opacity factor */
  srna.add_float("gpencil_fade_layer")
      .sdna("overlay.gpencil_fade_layer")
      .range(0.0f, 1.0f)
      .default_value(0.5f)
      .label("Opacity")
      .description("Fade layer opacity for Grease Pencil layers except the active one")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* show edit lines */
  srna.add_bool("use_gpencil_edit_lines")
      .sdna("gp_flag", V3D_GP_SHOW_EDIT_LINES)
      .label("Show Edit Lines")
      .description("Show Edit Lines when editing strokes")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_gpencil_multiedit_line_only")
      .sdna("gp_flag", V3D_GP_SHOW_MULTIEDIT_LINES)
      .label("Lines Only")
      .description("Show Edit Lines only in multiframe")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* main grease pencil onion switch */
  srna.add_bool("use_gpencil_onion_skin")
      .sdna("gp_flag", V3D_GP_SHOW_ONION_SKIN)
      .label("Onion Skins")
      .description("Show ghosts of the keyframes before and after the current frame")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Show onion skin for active object only. */
  srna.add_bool("use_gpencil_onion_skin_active_object")
      .sdna("gp_flag", V3D_GP_ONION_SKIN_ACTIVE_OBJECT)
      .label("Active Object Only")
      .description("Show only the onion skins of the active object")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* vertex opacity */
  srna.add_float("vertex_opacity", PROP_FACTOR)
      .sdna("vertex_opacity")
      .range(0.0f, 1.0f)
      .label("Vertex Opacity")
      .description("Opacity for edit vertices")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  /* Vertex Paint opacity factor */
  srna.add_float("gpencil_vertex_paint_opacity", PROP_FACTOR)
      .sdna("overlay.gpencil_vertex_paint_opacity")
      .range(0.0f, 1.0f)
      .label("Opacity")
      .description("Vertex Paint mix factor")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Developer Debug overlay */

  srna.add_bool("use_debug_freeze_view_culling")
      .sdna("debug_flag", V3D_DEBUG_FREEZE_CULLING)
      .label("Freeze Culling")
      .description("Freeze view culling bounds")
      .update(NC_SPACE | ND_SPACE_VIEW3D);
}

static void rna_def_space_view3d(BlenderRNA *brna)
{
  static const EnumPropertyItem rv3d_persp_items[] = {
      {RV3D_PERSP, "PERSP", 0, "Perspective", ""},
      {RV3D_ORTHO, "ORTHO", 0, "Orthographic", ""},
      {RV3D_CAMOB, "CAMERA", 0, "Camera", ""},
  };

  static const EnumPropertyItem bundle_drawtype_items[] = {
      {OB_PLAINAXES, "PLAIN_AXES", 0, "Plain Axes", ""},
      {OB_ARROWS, "ARROWS", 0, "Arrows", ""},
      {OB_SINGLE_ARROW, "SINGLE_ARROW", 0, "Single Arrow", ""},
      {OB_CIRCLE, "CIRCLE", 0, "Circle", ""},
      {OB_CUBE, "CUBE", 0, "Cube", ""},
      {OB_EMPTY_SPHERE, "SPHERE", 0, "Sphere", ""},
      {OB_EMPTY_CONE, "CONE", 0, "Cone", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceView3D", "Space");
  srna.sdna("View3D").label("3D View Space").description("3D View space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            ((1 << RGN_TYPE_TOOL_HEADER) | (1 << RGN_TYPE_TOOLS) |
                                             (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_HUD) |
                                             (1 << RGN_TYPE_ASSET_SHELF)));

  srna.add_pointer("camera")
      .editable()
      .sdna("camera")
      .label("Camera")
      .description(
          "Active camera used in this view (when unlocked from the scene's active camera)")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_SpaceView3D_camera_update");

  /* render border */
  srna.add_bool("use_render_border")
      .sdna("flag2", V3D_RENDER_BORDER)
      .animatable(false)
      .label("Render Region")
      .description(
          "Use a region within the frame size for rendered viewport "
          "(when not viewing through the camera)")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("render_border_min_x")
      .sdna("render_border.xmin")
      .range(0.0f, 1.0f)
      .label("Region Minimum X")
      .description("Minimum X value for the render region")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("render_border_min_y")
      .sdna("render_border.ymin")
      .range(0.0f, 1.0f)
      .label("Region Minimum Y")
      .description("Minimum Y value for the render region")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("render_border_max_x")
      .sdna("render_border.xmax")
      .range(0.0f, 1.0f)
      .label("Region Maximum X")
      .description("Maximum X value for the render region")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("render_border_max_y")
      .sdna("render_border.ymax")
      .range(0.0f, 1.0f)
      .label("Region Maximum Y")
      .description("Maximum Y value for the render region")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_pointer("lock_object")
      .editable()
      .sdna("ob_center")
      .label("Lock to Object")
      .description("3D View center is locked to this object's position")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_string("lock_bone")
      .sdna("ob_center_bone")
      .label("Lock to Bone")
      .description("3D View center is locked to this bone's position")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("lock_cursor")
      .sdna("ob_center_cursor", 1)
      .label("Lock to Cursor")
      .description("3D View center is locked to the cursor's position")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_pointer("local_view")
      .sdna("localvd")
      .label("Local View")
      .description("Display an isolated subset of objects, apart from the scene visibility");

  srna.add_float("lens", PropertySubType(PROP_UNIT_CAMERA))
      .sdna("lens")
      .label("Lens")
      .description("Viewport lens angle")
      .range(1.0f, 250.0f)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("clip_start", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip Start")
      .description("3D View near clipping distance (perspective view only)")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("clip_end", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .label("Clip End")
      .description("3D View far clipping distance")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("lock_camera")
      .sdna("flag2", V3D_LOCK_CAMERA)
      .label("Lock Camera to View")
      .description("Enable view navigation within the camera view")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo")
      .sdna_negative("gizmo_flag", V3D_GIZMO_HIDE)
      .label("Show Gizmo")
      .description("Show gizmos of all types")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_navigate")
      .sdna_negative("gizmo_flag", V3D_GIZMO_HIDE_NAVIGATE)
      .label("Navigate Gizmo")
      .description("Viewport navigation gizmo")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_context")
      .sdna_negative("gizmo_flag", V3D_GIZMO_HIDE_CONTEXT)
      .label("Context Gizmo")
      .description("Context sensitive gizmos for the active item")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_modifier")
      .sdna_negative("gizmo_flag", V3D_GIZMO_HIDE_MODIFIER)
      .label("Modifier Gizmo")
      .description("Gizmos for the active modifier")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_tool")
      .sdna_negative("gizmo_flag", V3D_GIZMO_HIDE_TOOL)
      .label("Tool Gizmo")
      .description("Active tool gizmo")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Per object type gizmo display flags. */

  srna.add_bool("show_gizmo_object_translate")
      .sdna("gizmo_show_object", V3D_GIZMO_SHOW_OBJECT_TRANSLATE)
      .label("Show Object Location")
      .description("Gizmo to adjust location")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_object_rotate")
      .sdna("gizmo_show_object", V3D_GIZMO_SHOW_OBJECT_ROTATE)
      .label("Show Object Rotation")
      .description("Gizmo to adjust rotation")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_object_scale")
      .sdna("gizmo_show_object", V3D_GIZMO_SHOW_OBJECT_SCALE)
      .label("Show Object Scale")
      .description("Gizmo to adjust scale")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Empty Object Data. */
  srna.add_bool("show_gizmo_empty_image")
      .sdna("gizmo_show_empty", V3D_GIZMO_SHOW_EMPTY_IMAGE)
      .label("Show Empty Image")
      .description("Gizmo to adjust image size and position")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_empty_force_field")
      .sdna("gizmo_show_empty", V3D_GIZMO_SHOW_EMPTY_FORCE_FIELD)
      .label("Show Empty Force Field")
      .description("Gizmo to adjust the force field")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Light Object Data. */
  srna.add_bool("show_gizmo_light_size")
      .sdna("gizmo_show_light", V3D_GIZMO_SHOW_LIGHT_SIZE)
      .label("Show Light Size")
      .description("Gizmo to adjust spot and area size")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_light_look_at")
      .sdna("gizmo_show_light", V3D_GIZMO_SHOW_LIGHT_LOOK_AT)
      .label("Show Light Look-At")
      .description("Gizmo to adjust the direction of the light")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Camera Object Data. */
  srna.add_bool("show_gizmo_camera_lens")
      .sdna("gizmo_show_camera", V3D_GIZMO_SHOW_CAMERA_LENS)
      .label("Show Camera Lens")
      .description("Gizmo to adjust camera focal length or orthographic scale")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_gizmo_camera_dof_distance")
      .sdna("gizmo_show_camera", V3D_GIZMO_SHOW_CAMERA_DOF_DIST)
      .label("Show Camera Focus Distance")
      .description(
          "Gizmo to adjust camera focus distance "
          "(depends on limits display)")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_local_camera")
      .sdna_negative("scenelock", 1)
      .funcs(nullptr, "rna_SpaceView3D_use_local_camera_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Use Local Camera")
      .description("Use a local camera in this view, rather than scene's active camera")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_pointer("region_3d")
      .struct_type("RegionView3D")
      .funcs("rna_SpaceView3D_region_3d_get")
      .label("3D Region")
      .description("3D region for this space. When the space is in quad view, the camera region");

  srna.add_collection("region_quadviews")
      .struct_type("RegionView3D")
      .funcs("rna_SpaceView3D_region_quadviews_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_SpaceView3D_region_quadviews_get")
      .label("Quad View Regions")
      .description(
          "3D regions (the third one defines quad view settings, "
          "the fourth one is same as 'region_3d')");

  srna.add_bool("show_reconstruction")
      .sdna("flag2", V3D_SHOW_RECONSTRUCTION)
      .label("Show Reconstruction")
      .description("Display reconstruction data from active movie clip")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("tracks_display_size")
      .range(0.0, FLT_MAX)
      .soft_range(0, 5)
      .step(1)
      .sdna("bundle_size")
      .label("Tracks Size")
      .description("Display size of tracks from reconstructed data")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_enum("tracks_display_type")
      .sdna("bundle_drawtype")
      .items(bundle_drawtype_items)
      .label("Tracks Display Type")
      .description("Viewport display style for tracks")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_camera_path")
      .sdna("flag2", V3D_SHOW_CAMERAPATH)
      .label("Show Camera Path")
      .description("Show reconstructed camera path")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_bundle_names")
      .sdna("flag2", V3D_SHOW_BUNDLENAME)
      .label("Show 3D Marker Names")
      .description("Show names for reconstructed tracks objects")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("use_local_collections")
      .sdna("flag", V3D_LOCAL_COLLECTIONS)
      .label("Local Collections")
      .description("Display a different set of collections in this viewport")
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_SpaceView3D_use_local_collections_update");

  /* Stereo Settings */
  srna.add_enum("stereo_3d_eye")
      .sdna("multiview_eye")
      .items(stereo3d_eye_items)
      .funcs(nullptr, nullptr, "rna_SpaceView3D_stereo3d_camera_itemf")
      .label("Stereo Eye")
      .description("Current stereo eye being displayed")
      .editable(false);

  srna.add_enum("stereo_3d_camera")
      .sdna("stereo3d_camera")
      .items(stereo3d_camera_items)
      .funcs(nullptr, nullptr, "rna_SpaceView3D_stereo3d_camera_itemf")
      .label("Camera")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_stereo_3d_cameras")
      .sdna("stereo3d_flag", V3D_S3D_DISPCAMERAS)
      .label("Cameras")
      .description("Show the left and right cameras")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_stereo_3d_convergence_plane")
      .sdna("stereo3d_flag", V3D_S3D_DISPPLANE)
      .label("Plane")
      .description("Show the stereo 3D convergence plane")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("stereo_3d_convergence_plane_alpha", PROP_FACTOR)
      .sdna("stereo3d_convergence_alpha")
      .label("Plane Alpha")
      .description("Opacity (alpha) of the convergence plane")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("show_stereo_3d_volume")
      .sdna("stereo3d_flag", V3D_S3D_DISPVOLUME)
      .label("Volume")
      .description("Show the stereo 3D frustum volume")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("stereo_3d_volume_alpha", PROP_FACTOR)
      .sdna("stereo3d_volume_alpha")
      .label("Volume Alpha")
      .description("Opacity (alpha) of the cameras' frustum volume")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("mirror_xr_session")
      .sdna("flag", V3D_XR_SESSION_MIRROR)
      .label("Mirror VR Session")
      .description(
          "Synchronize the viewer perspective of virtual reality sessions with this 3D viewport")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_SpaceView3D_mirror_xr_session_update");

  rna_def_object_type_visibility_flags_common(srna,
                                              NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING,
                                              "rna_SpaceView3D_object_type_visibility_update");

  /* Helper for drawing the icon. */
  srna.add_int("icon_from_show_object_viewport")
      .funcs("rna_SpaceView3D_icon_from_show_object_viewport_get")
      .editable(false)
      .label("Visibility Icon");

  srna.add_bool("show_viewer")
      .sdna("flag2", V3D_SHOW_VIEWER)
      .label("Show Viewer")
      .description("Display non-final geometry from viewer nodes")
      .update(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_SHADING);

  /* Nested Structs */
  srna.add_pointer("shading")
      .never_null()
      .struct_type("View3DShading")
      .label("Shading Settings")
      .description("Settings for shading in the 3D viewport");

  srna.add_pointer("overlay")
      .never_null()
      .struct_type("View3DOverlay")
      .funcs("rna_SpaceView3D_overlay_get")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the 3D viewport");

  rna_def_space_view3d_shading(brna);
  rna_def_space_view3d_overlay(brna);

  /* *** Animated *** */
  RNA_define_animate_sdna(true);
  /* region */

  srna = rna::add_struct(brna, "RegionView3D");
  srna.sdna("RegionView3D").label("3D View Region").description("3D View region data");

  srna.add_bool("lock_rotation")
      .sdna("viewlock", RV3D_LOCK_ROTATION)
      .label("Lock Rotation")
      .description("Lock view rotation of side views to Top/Front/Right")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_RegionView3D_quadview_update");

  srna.add_bool("show_sync_view")
      .sdna("viewlock", RV3D_BOXVIEW)
      .label("Sync Zoom/Pan")
      .description("Sync view position between side views")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_RegionView3D_quadview_update");

  srna.add_bool("use_box_clip")
      .sdna("viewlock", RV3D_BOXCLIP)
      .label("Clip Contents")
      .description("Clip view contents based on what is visible in other side views")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_RegionView3D_quadview_clip_update");

  srna.add_float_array("perspective_matrix", {4, 4}, PROP_MATRIX)
      .sdna("persmat")
      .editable(false) /* XXX: for now, it's too risky for users to do this */
      .label("Perspective Matrix")
      .description("Current perspective matrix (``window_matrix * view_matrix``)");

  srna.add_float_array("window_matrix", {4, 4}, PROP_MATRIX)
      .sdna("winmat")
      .editable(false)
      .label("Window Matrix")
      .description("Current window matrix");

  srna.add_float_array("view_matrix", {4, 4}, PROP_MATRIX)
      .sdna("viewmat")
      .funcs(nullptr, "rna_RegionView3D_view_matrix_set")
      .label("View Matrix")
      .description("Current view matrix")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_enum("view_perspective")
      .sdna("persp")
      .items(rv3d_persp_items)
      .label("Perspective")
      .description("View Perspective")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("is_perspective").sdna("is_persp", 1).label("Is Perspective").editable();

  /* WARNING: Using "orthographic" in this name isn't correct and could be changed. */
  srna.add_bool("is_orthographic_side_view")
      .sdna("view")
      .funcs("rna_RegionView3D_is_orthographic_side_view_get",
             "rna_RegionView3D_is_orthographic_side_view_set")
      .label("Is Axis Aligned")
      .description(
          "Whether the current view is aligned to an axis "
          "(does not check whether the view is orthographic, use \"is_perspective\" for that). "
          "Setting this will rotate the view to the closest axis");

  /* This isn't directly accessible from the UI, only an operator. */
  srna.add_bool("use_clip_planes").sdna("rflag", RV3D_CLIPPING).label("Use Clip Planes");

  srna.add_bool("use_view_flip_x")
      .sdna("rflag", RV3D_FLIP_X)
      .label("Flip")
      .description("Flip view horizontally")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float_array("clip_planes", {6, 4}).sdna("clip").label("Clip Planes");

  srna.add_float_array("view_location", 3, PROP_TRANSLATION)
#  if 0
      .sdna("ofs") /* can't use because it's negated */
#  else
      .funcs("rna_RegionView3D_view_location_get", "rna_RegionView3D_view_location_set")
#  endif
      .label("View Location")
      .description("View pivot location")
      .soft_range(-10000.0, 10000.0)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_WINDOW);

  srna.add_float_array("view_rotation", 4, PROP_QUATERNION) /* can't use because it's inverted */
#  if 0
      .sdna("viewquat")
#  else
      .funcs("rna_RegionView3D_view_rotation_get", "rna_RegionView3D_view_rotation_set")
#  endif
      .label("View Rotation")
      .description("Rotation in quaternions (keep normalized)")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* not sure we need rna access to these but adding anyway */
  srna.add_float("view_distance", PROP_UNSIGNED)
      .sdna("dist")
      .label("Distance")
      .description("Distance to the view location")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("view_camera_zoom", PROP_UNSIGNED)
      .sdna("camzoom")
      .label("Camera Zoom")
      .description("Zoom factor in camera view")
      .range(RV3D_CAMZOOM_MIN, RV3D_CAMZOOM_MAX)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float_array("view_camera_offset", 2)
      .sdna("camdx")
      .label("Camera Offset")
      .description("View shift in camera view")
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_float("view_camera_roll", PROP_ANGLE)
      .sdna("camroll")
      .label("Camera Roll")
      .description("Roll angle in camera view")
      .range(-M_PI, M_PI)
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  srna.add_bool("pause_render")
      .funcs("rna_RegionView3D_pause_render_get", "rna_RegionView3D_pause_render_set")
      .animatable(false)
      .label("Pause Render")
      .description("Pause the rendered viewport")
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_RegionView3D_pause_render_update");

  srna.add_bool("support_pause_render")
      .editable(false)
      .label("Support Pause Render")
      .description("The render engine currently rendering this viewport can be paused and resumed")
      .funcs("rna_RegionView3D_support_pause_render_get");

  RNA_api_region_view3d(srna);
}

static void rna_def_space_properties_filter(rna::StructBuilder srna)
{
  /* Order must follow `buttons_context_items`. */
  constexpr std::array<StringRefNull, BCONTEXT_TOT> filter_items = {
      "show_properties_tool",           "show_properties_render",
      "show_properties_output",         "show_properties_scene",
      "show_properties_view_layer",     "show_properties_compositor",
      "show_properties_world",          "show_properties_collection",
      "show_properties_object",         "show_properties_constraints",
      "show_properties_modifiers",      "show_properties_data",
      "show_properties_bone",           "show_properties_bone_constraints",
      "show_properties_material",       "show_properties_texture",
      "show_properties_particles",      "show_properties_physics",
      "show_properties_effects",        "show_properties_strip",
      "show_properties_strip_modifier",
  };

  for (const int i : IndexRange(BCONTEXT_TOT)) {
    EnumPropertyItem item = buttons_context_items[i];
    const int value = (1 << item.value);
    StringRefNull prop_name = filter_items[i];

    srna.add_bool(prop_name.c_str())
        .sdna("visible_tabs", value)
        .label(item.name)
        .update(NC_SPACE | ND_SPACE_PROPERTIES, "rna_SpaceProperties_context_update");
  }
}

static void rna_def_space_properties(BlenderRNA *brna)
{
  static const EnumPropertyItem tab_sync_items[] = {
      {PROPERTIES_SYNC_ALWAYS,
       "ALWAYS",
       0,
       "Always",
       "Always change tabs when clicking an icon in an outliner"},
      {PROPERTIES_SYNC_NEVER,
       "NEVER",
       0,
       "Never",
       "Never change tabs when clicking an icon in an outliner"},
      {PROPERTIES_SYNC_AUTO,
       "AUTO",
       0,
       "Auto",
       "Change tabs only when this editor shares a border with an outliner"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceProperties", "Space");
  srna.sdna("SpaceProperties").label("Properties Space").description("Properties space data");

  srna.add_enum("context")
      .sdna("mainb")
      .items(buttons_context_items)
      .funcs(nullptr, "rna_SpaceProperties_context_set", "rna_SpaceProperties_context_itemf")
      .label("")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .update(NC_SPACE | ND_SPACE_PROPERTIES, "rna_SpaceProperties_context_update");

  rna_def_space_properties_filter(srna);

  /* pinned data */
  srna.add_pointer("pin_id")
      .sdna("pinid")
      .struct_type("ID")
      .funcs(nullptr, nullptr, "rna_SpaceProperties_pin_id_typef")
      .editable()
      .never_unlink()
      .id_refcount(false)
      .update(NC_SPACE | ND_SPACE_PROPERTIES, "rna_SpaceProperties_pin_id_update");

  srna.add_bool("use_pin_id")
      .sdna("flag", SB_PIN_CONTEXT)
      .label("Pin ID")
      .description("Use the pinned context");

  /* Property search. */

  srna.add_bool_array("tab_search_results", 0)
      .editable(false)
      .funcs("rna_SpaceProperties_tab_search_results_get")
      .dynamic("rna_SpaceProperties_tab_search_results_getlength")
      .label("Tab Search Results")
      .description("Whether or not each visible tab has a search result");

  srna.add_string("search_filter")
      /* The search filter is stored in the property editor's runtime which
       * is only defined in an internal header, so use the getter / setter here. */
      .funcs("rna_SpaceProperties_search_filter_get",
             "rna_SpaceProperties_search_filter_length",
             "rna_SpaceProperties_search_filter_set")
      .label("Display Filter")
      .description("Live search filtering string")
      .textedit_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES, "rna_SpaceProperties_search_filter_update");

  /* Outliner sync. */
  srna.add_enum("outliner_sync")
      .sdna("outliner_sync")
      .items(tab_sync_items)
      .label("Outliner Sync")
      .description("Change to the corresponding tab when outliner data icons are clicked")
      .update(NC_SPACE | ND_SPACE_PROPERTIES);
}

static void rna_def_space_image_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceImageOverlay");
  srna.sdna("SpaceImage")
      .nested(brna, "SpaceImageEditor")
      .path_func("rna_SpaceImageOverlay_path")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the UV/Image editor");

  srna.add_bool("show_overlays")
      .sdna("overlay.flag", SI_OVERLAY_SHOW_OVERLAYS)
      .label("Show Overlays")
      .description("Display overlays like UV Maps and Metadata")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_grid_background")
      .sdna("overlay.flag", SI_OVERLAY_SHOW_GRID_BACKGROUND)
      .label("Display Background")
      .description("Show the grid background and borders")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_render_size")
      .sdna("overlay.flag", SI_OVERLAY_DRAW_RENDER_REGION)
      .label("Render Region")
      .description("Display the region of the final render")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_text_info")
      .sdna("overlay.flag", SI_OVERLAY_DRAW_TEXT_INFO)
      .label("Text Info")
      .description("Display overlay text")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_float("passepartout_alpha", PROP_FACTOR)
      .sdna("overlay.passepartout_alpha")
      .default_value(0.5f)
      .label("Passepartout Alpha")
      .description("Opacity of the darkened overlay outside the render region")
      .update(NC_SPACE | ND_SPACE_IMAGE);
}

static void rna_def_space_image(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceImageEditor", "Space");
  srna.sdna("SpaceImage")
      .label("Space Image Editor")
      .description("Image and UV editor space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            ((1 << RGN_TYPE_TOOL_HEADER) | (1 << RGN_TYPE_TOOLS) |
                                             (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_HUD) |
                                             (1 << RGN_TYPE_ASSET_SHELF)));

  /* image */
  srna.add_pointer("image")
      .struct_type("Image")
      .funcs("rna_SpaceImageEditor_image_get", "rna_SpaceImageEditor_image_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Image")
      .description("Image displayed and edited in this space")
      .editable()
      .id_refcount(false)
      .update(NC_GEOM | ND_DATA,
              "rna_SpaceImageEditor_image_update"); /* is handled in image editor too */

  srna.add_pointer("image_user")
      .never_null()
      .sdna("iuser")
      .label("Image User")
      .description("Parameters defining which layer, pass and frame of the image is displayed")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_pointer("scopes")
      .never_null()
      .sdna("scopes")
      .struct_type("Scopes")
      .label("Scopes")
      .description("Scopes to visualize image statistics")
      .context_update()
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_scopes_update");

  srna.add_bool("use_image_pin")
      .sdna("pin")
      .label("Image Pin")
      .description("Display current image regardless of object selection")
      .icon(ICON_UNPINNED, 1)
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_pointer("sample_histogram")
      .never_null()
      .sdna("sample_line_hist")
      .struct_type("Histogram")
      .label("Line Sample")
      .description("Sampled colors along line");

  srna.add_float_array("zoom", 2)
      .editable(false)
      .funcs("rna_SpaceImageEditor_zoom_get")
      .label("Zoom")
      .description("Zoom factor");

  srna.add_float("zoom_percentage", PROP_PERCENTAGE)
      .funcs("rna_SpaceImageEditor_zoom_percentage_get",
             "rna_SpaceImageEditor_zoom_percentage_set")
      .default_value(100.0)
      .range(.4, 80000)
      .soft_range(25, 400)
      .step(100)
      .precision(0)
      .label("Zoom")
      .description("Zoom percentage");

  /* image draw */
  srna.add_bool("show_repeat")
      .sdna("flag", SI_DRAW_TILE)
      .label("Display Repeated")
      .description("Display the image repeated outside of the main view")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_annotation")
      .sdna("flag", SI_SHOW_GPENCIL)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_enum("display_channels")
      .sdna_bitflag("flag")
      .items(display_channels_items)
      .funcs("rna_SpaceImageEditor_display_channels_get",
             nullptr,
             "rna_SpaceImageEditor_display_channels_itemf")
      .label("Display Channels")
      .description("Channels of the image to display")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_stereo_3d")
      .funcs("rna_SpaceImageEditor_show_stereo_get", "rna_SpaceImageEditor_show_stereo_set")
      .label("Show Stereo")
      .description("Display the image in Stereo 3D")
      .icon(ICON_CAMERA_STEREO)
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_sequencer_scene")
      .funcs("rna_SpaceImageEditor_show_sequencer_scene_get",
             "rna_SpaceImageEditor_show_sequencer_scene_set")
      .label("Show Sequencer Scene")
      .description("Display the render result for the sequencer scene instead of the active scene")
      .icon(ICON_SEQ_SEQUENCER)
      .update(NC_SPACE | ND_SPACE_IMAGE);

  /* uv */
  srna.add_pointer("uv_editor")
      .never_null()
      .struct_type("SpaceUVEditor")
      .funcs("rna_SpaceImageEditor_uvedit_get")
      .label("UV Editor")
      .description("UV editor settings");

  /* mode (hidden in the UI, see 'ui_mode') */
  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_space_image_mode_all_items)
      .label("Mode")
      .description("Editing context being displayed")
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_mode_update");

  srna.add_enum("ui_mode")
      .sdna("mode")
      .items(rna_enum_space_image_mode_ui_items)
      .funcs(nullptr, nullptr, "rna_SpaceImageEditor_ui_mode_itemf")
      .label("Mode")
      .description("Editing context being displayed")
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_mode_update");

  srna.add_bool("is_render_viewer")
      .sdna("flag", SI_RENDER_VIEWER)
      .editable(false)
      .label("Is Render Viewer")
      .description(
          "The editor is a Render Viewer, showing the render result or compositor viewer of the "
          "scene");

  srna.add_enum("render_stage")
      .sdna("iuser.render_stage")
      .items(rna_enum_space_image_render_stage_items)
      .funcs("rna_SpaceImageEditor_render_stage_get",
             "rna_SpaceImageEditor_render_stage_set",
             "rna_SpaceImageEditor_render_stage_itemf")
      .label("Render Pipeline Stage")
      .description("Stage of the render pipeline to display in the Render Viewer")
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_render_viewer_update");

  srna.add_bool("has_render_stages")
      .funcs("rna_SpaceImageEditor_has_render_stages_get", nullptr)
      .editable(false)
      .label("Has Render Pipeline Stages")
      .description("There is compositor or sequencer output to display besides render layers");

  static const EnumPropertyItem render_display_compositor_items[] = {
      {SI_RENDER_DISPLAY_COMPOSITOR_OUTPUT,
       "OUTPUT",
       ICON_NONE,
       "Output",
       "Display the output of the compositor, as written by final renders"},
      {SI_RENDER_DISPLAY_COMPOSITOR_ACTIVE_VIEWER,
       "ACTIVE_VIEWER",
       ICON_NONE,
       "Viewer",
       "Display the active viewer node, or the interactively composited output if there is none"},
  };

  srna.add_enum("render_display_compositor")
      .sdna("render_display_compositor")
      .items(render_display_compositor_items)
      .funcs("rna_SpaceImageEditor_render_display_compositor_get",
             "rna_SpaceImageEditor_render_display_compositor_set",
             nullptr)
      .label("Display")
      .description("What to display of the compositor: its output or a viewer node")
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_render_viewer_update");

  srna.add_enum("render_slot")
      .items(rna_enum_dummy_NULL_items)
      .funcs("rna_SpaceImageEditor_render_slot_get",
             "rna_SpaceImageEditor_render_slot_set",
             "rna_SpaceImageEditor_render_slot_itemf")
      .enum_no_translate()
      .animatable(false)
      .label("Slot")
      .description("Render slot to display and composite")
      .update(0, "rna_SpaceImageEditor_render_slot_update");

  srna.add_pointer("render_scene")
      .sdna("iuser_scene")
      .struct_type("Scene")
      .editable(false)
      .label("Render Scene")
      .description("Scene displayed in the Render Viewer");

  /* transform */
  srna.add_float_array("cursor_location", 2, PROP_XYZ)
      .funcs("rna_SpaceImageEditor_cursor_location_get",
             "rna_SpaceImageEditor_cursor_location_set")
      .label("2D Cursor Location")
      .description("2D cursor location for this view")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_enum("pivot_point")
      .sdna("around")
      .items(rna_enum_transform_pivot_full_items)
      .funcs(nullptr, nullptr, "rna_SpaceImageEditor_pivot_itemf")
      .label("Pivot")
      .description("Rotation/Scaling Pivot")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  /* Annotations */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .label("Annotation")
      .description("Annotation data for this space")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  /* update */
  srna.add_bool("use_realtime_update")
      .sdna("lock")
      .label("Update Automatically")
      .description(
          "Update other affected window spaces automatically to reflect changes "
          "during interactive operations such as transform");

  /* state */
  srna.add_bool("show_render")
      .sdna("flag", SI_RENDER_VIEWER)
      .editable(false)
      .label("Show Render")
      .description("Show render related properties");

  srna.add_bool("show_paint")
      .funcs("rna_SpaceImageEditor_show_paint_get")
      .editable(false)
      .label("Show Paint")
      .description("Show paint related properties");

  srna.add_bool("show_uvedit")
      .funcs("rna_SpaceImageEditor_show_uvedit_get")
      .editable(false)
      .label("Show UV Editor")
      .description("Show UV editing related properties");

  srna.add_bool("show_maskedit")
      .funcs("rna_SpaceImageEditor_show_maskedit_get")
      .editable(false)
      .label("Show Mask Editor")
      .description("Show Mask editing related properties");

  /* Gizmo Toggles. */
  srna.add_bool("show_gizmo")
      .sdna_negative("gizmo_flag", SI_GIZMO_HIDE)
      .label("Show Gizmo")
      .description("Show gizmos of all types")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_gizmo_navigate")
      .sdna_negative("gizmo_flag", SI_GIZMO_HIDE_NAVIGATE)
      .label("Navigate Gizmo")
      .description("Viewport navigation gizmo")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_gizmo_active_node")
      .sdna_negative("gizmo_flag", SI_GIZMO_HIDE_ACTIVE_NODE)
      .label("Active Node")
      .description("Context sensitive gizmo for the active node")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  /* Overlays */
  srna.add_pointer("overlay")
      .never_null()
      .struct_type("SpaceImageOverlay")
      .funcs("rna_SpaceImage_overlay_get")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the UV/Image editor");

  rna_def_space_image_uv(brna);
  rna_def_space_image_overlay(brna);

  /* mask */
  rna_def_space_mask_info(srna, NC_SPACE | ND_SPACE_IMAGE, "rna_SpaceImageEditor_mask_set");
}

static void rna_def_space_sequencer_preview_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SequencerPreviewOverlay");
  srna.sdna("SpaceSeq")
      .nested(brna, "SpaceSequenceEditor")
      .path_func("rna_SpaceSequencerPreviewOverlay_path")
      .label("Preview Overlay Settings");

  srna.add_bool("show_safe_areas")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_SAFE_MARGINS)
      .label("Safe Areas")
      .description("Show TV title safe and action safe areas in preview")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_safe_center")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_SAFE_CENTER)
      .label("Center-Cut Safe Areas")
      .description("Show safe areas to fit content in a different aspect ratio")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* Composition Guides */
  srna.add_bool("show_composition_center")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_CENTER)
      .label("Center")
      .description("Display center composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_center_diagonal")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_CENTER_DIAG)
      .label("Center Diagonal")
      .description("Display diagonal center composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_thirds")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_THIRDS)
      .label("Thirds")
      .description("Display rule of thirds composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_golden")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_GOLDEN)
      .label("Golden Ratio")
      .description("Display golden ratio composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_golden_tria_a")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_GOLDEN_TRI_A)
      .label("Golden Triangle A")
      .description("Display golden triangle A composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_golden_tria_b")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_GOLDEN_TRI_B)
      .label("Golden Triangle B")
      .description("Display golden triangle B composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_harmony_tri_a")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_HARMONY_TRI_A)
      .label("Harmonious Triangle A")
      .description("Display harmony A composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_harmony_tri_b")
      .sdna("preview_overlay.composition_guide_flags", COMPOSITION_GUIDES_HARMONY_TRI_B)
      .label("Harmonious Triangle B")
      .description("Display harmony B composition guide")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_float_array("composition_guide_color", 4, PROP_COLOR)
      .sdna("preview_overlay.composition_guide_color")
      .label("Composition Guide Color")
      .description("Color and alpha for compositional guide overlays")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_metadata")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_METADATA)
      .label("Show Metadata")
      .description("Show metadata of first visible strip")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_annotation")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_GPENCIL)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_image_outline")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_OUTLINE_SELECTED)
      .label("Image Outline")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_cursor")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_2D_CURSOR)
      .label("2D Cursor")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_composition_guides")
      .sdna("preview_overlay.flag", SEQ_PREVIEW_SHOW_COMPOSITION_GUIDES)
      .label("Composition Guides")
      .description("Display composition guides over the preview")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);
}

static void rna_def_space_sequencer_timeline_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SequencerTimelineOverlay");
  srna.sdna("SpaceSeq")
      .nested(brna, "SpaceSequenceEditor")
      .path_func("rna_SpaceSequencerTimelineOverlay_path")
      .label("Timeline Overlay Settings");

  static const EnumPropertyItem waveform_type_display_items[] = {
      {SEQ_TIMELINE_ALL_WAVEFORMS,
       "ALL_WAVEFORMS",
       0,
       "On",
       "Display waveforms for all sound strips"},
      {0, "DEFAULT_WAVEFORMS", 0, "Strip", "Display waveforms depending on strip setting"},
      {SEQ_TIMELINE_NO_WAVEFORMS,
       "NO_WAVEFORMS",
       0,
       "Off",
       "Don't display waveforms for any sound strips"},
  };

  srna.add_enum("waveform_display_type")
      .sdna_bitflag("timeline_overlay.flag")
      .items(waveform_type_display_items)
      .default_value(0)
      .label("Waveform Display")
      .description("How Waveforms are displayed")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  static const EnumPropertyItem waveform_style_display_items[] = {
      {0, "FULL_WAVEFORMS", 0, "Full", "Display full waveform"},
      {SEQ_TIMELINE_WAVEFORMS_HALF,
       "HALF_WAVEFORMS",
       0,
       "Half",
       "Display upper half of the absolute value waveform"},
  };

  srna.add_enum("waveform_display_style")
      .sdna_bitflag("timeline_overlay.flag")
      .items(waveform_style_display_items)
      .default_value(SEQ_TIMELINE_WAVEFORMS_HALF)
      .label("Waveform Style")
      .description("How Waveforms are displayed")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  static const EnumPropertyItem thumbnail_style_items[] = {
      {SEQ_TIMELINE_MIDDLE_THUMBNAILS,
       "MIDDLE",
       0,
       "Middle",
       "Show single thumbnail in the middle of each strip"},
      {SEQ_TIMELINE_STRIP_END_THUMBNAILS,
       "STRIP_ENDS",
       0,
       "Strip Ends",
       "Show thumbnails only at the beginning and end of the strip"},
      {SEQ_TIMELINE_CONTINUOUS_THUMBNAILS,
       "CONTINUOUS",
       0,
       "Continuous",
       "Display thumbnails as a filmstrip"}};

  srna.add_bool("show_thumbnails")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_THUMBNAILS)
      .label("Show Thumbnails")
      .description("Display strip thumbnails")
      .animatable(false)
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_enum("thumbnail_display_style")
      .sdna_bitflag("timeline_overlay.flag")
      .items(thumbnail_style_items)
      .default_value(SEQ_TIMELINE_STRIP_END_THUMBNAILS)
      .label("Thumbnail style")
      .description("How thumbnails are displayed")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_fcurves")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_FCURVES)
      .label("Show F-Curves")
      .description(
          "Display opacity and volume animation over strips, and scale sound waveforms by volume "
          "(if disabled, shows the original waveform)")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_name")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_NAME)
      .label("Show Name")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_source")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_SOURCE)
      .label("Show Source")
      .description("Display path to source file, or name of source data-block")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_duration")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_DURATION)
      .label("Show Duration")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_grid")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_GRID)
      .label("Show Grid")
      .description("Show vertical grid lines")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_offset")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_OFFSETS)
      .label("Show Offsets")
      .description("Display strip in/out offsets")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_tag_color")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_COLOR_TAG)
      .label("Show Color Tags")
      .description("Display the strip color tags in the sequencer")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_strip_retiming")
      .sdna("timeline_overlay.flag", SEQ_TIMELINE_SHOW_STRIP_RETIMING)
      .label("Show Retiming Keys")
      .description("Display retiming keys on top of strips")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);
}

static void rna_def_space_sequencer_cache_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SequencerCacheOverlay");
  srna.sdna("SpaceSeq")
      .nested(brna, "SpaceSequenceEditor")
      .path_func("rna_SpaceSequencerCacheOverlay_path")
      .label("Cache Overlay Settings");

  srna.add_bool("show_cache")
      .sdna("cache_overlay.flag", SEQ_CACHE_SHOW)
      .label("Show Cache")
      .description("Visualize cached images on the timeline")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_cache_final_out")
      .sdna("cache_overlay.flag", SEQ_CACHE_SHOW_FINAL_OUT)
      .label("Final Images")
      .description("Visualize cached complete frames")
      .update(NC_SCENE | ND_SEQUENCER);

  srna.add_bool("show_cache_raw")
      .sdna("cache_overlay.flag", SEQ_CACHE_SHOW_RAW)
      .label("Raw Images")
      .description("Visualize cached raw images")
      .update(NC_SCENE | ND_SEQUENCER);
}

static void rna_def_space_sequencer(BlenderRNA *brna)
{
  static const EnumPropertyItem display_mode_items[] = {
      {SEQ_DRAW_IMG_IMBUF, "IMAGE", ICON_SEQ_PREVIEW, "Image Preview", ""},
      {SEQ_DRAW_IMG_WAVEFORM, "WAVEFORM", ICON_SEQ_LUMA_WAVEFORM, "Luma Waveform", ""},
      {SEQ_DRAW_IMG_RGBPARADE, "RGB_PARADE", ICON_RENDERLAYERS, "RGB Parade", ""},
      {SEQ_DRAW_IMG_VECTORSCOPE, "VECTOR_SCOPE", ICON_SEQ_CHROMA_SCOPE, "Chroma Vectorscope", ""},
      {SEQ_DRAW_IMG_HISTOGRAM, "HISTOGRAM", ICON_SEQ_HISTOGRAM, "Histogram", ""},
  };

  static const EnumPropertyItem proxy_render_size_items[] = {
      {SEQ_RENDER_SIZE_NONE, "NONE", 0, "No display", ""},
      {SEQ_RENDER_SIZE_SCENE, "SCENE", 0, "Scene size", ""},
      {SEQ_RENDER_SIZE_PROXY_25, "PROXY_25", 0, "25%", ""},
      {SEQ_RENDER_SIZE_PROXY_50, "PROXY_50", 0, "50%", ""},
      {SEQ_RENDER_SIZE_PROXY_75, "PROXY_75", 0, "75%", ""},
      {SEQ_RENDER_SIZE_PROXY_100, "PROXY_100", 0, "100%", ""},
  };

  static const EnumPropertyItem overlay_frame_type_items[] = {
      {SEQ_OVERLAY_FRAME_TYPE_RECT, "RECTANGLE", 0, "Rectangle", "Show rectangle area overlay"},
      {SEQ_OVERLAY_FRAME_TYPE_REFERENCE, "REFERENCE", 0, "Reference", "Show reference frame only"},
      {SEQ_OVERLAY_FRAME_TYPE_CURRENT, "CURRENT", 0, "Current", "Show current frame only"},
  };

  static const EnumPropertyItem preview_channels_items[] = {
      {SEQ_USE_ALPHA,
       "COLOR_ALPHA",
       ICON_IMAGE_RGB_ALPHA,
       "Color & Alpha",
       "Display image with RGB colors and alpha transparency"},
      {0, "COLOR", ICON_IMAGE_RGB, "Color", "Display image with RGB colors"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceSequenceEditor", "Space");
  srna.sdna("SpaceSeq").label("Space Sequence Editor").description("Sequence editor space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_TOOL_HEADER) | (1 << RGN_TYPE_FOOTER) |
                                                (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_TOOLS) |
                                                (1 << RGN_TYPE_HUD) | (1 << RGN_TYPE_CHANNELS));

  /* view type, fairly important */
  srna.add_enum("view_type")
      .sdna("view")
      .items(rna_enum_space_sequencer_view_type_items)
      .label("View Type")
      .description("Type of the Sequencer view (sequencer, preview or both)")
      .update("rna_Sequencer_view_type_update");

  /* display type, fairly important */
  srna.add_enum("display_mode")
      .sdna("mainb")
      .items(display_mode_items)
      .label("Display Mode")
      .description("View mode to use for displaying sequencer output")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* flags */
  srna.add_bool("show_frames")
      .sdna("flag", SEQ_DRAWFRAMES)
      .label("Display Frames")
      .description("Display frames rather than seconds")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("use_marker_sync")
      .sdna("flag", SEQ_MARKER_TRANS)
      .label("Sync Markers")
      .description("Transform markers as well as strips")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_seconds")
      .sdna_negative("flag", SEQ_DRAWFRAMES)
      .label("Use Timecode")
      .description("Show timing as a timecode instead of frames")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_markers")
      .sdna("flag", SEQ_SHOW_MARKERS)
      .label("Show Markers")
      .description("If any exists, show markers in a separate row at the bottom of the editor")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_int("display_channel")
      .sdna("chanshown")
      .label("Display Channel")
      .description(
          "Preview all channels less than or equal to this value. 0 shows every channel, and "
          "negative "
          "values climb that many meta-strip levels if applicable, showing every channel there.")
      .range(-5, seq::MAX_CHANNELS)
      .context_update()
      .update(NC_SPACE | ND_SPACE_SEQUENCER, "rna_SequenceEditor_update_cache");

  srna.add_enum("preview_channels")
      .sdna_bitflag("flag")
      .items(preview_channels_items)
      .default_value(SEQ_USE_ALPHA)
      .label("Display Channels")
      .description("Channels of the preview to display")
      .context_update()
      .update(NC_SPACE | ND_SPACE_SEQUENCER, "rna_SequenceEditor_update_cache");

  srna.add_bool("use_zoom_to_fit")
      .sdna("flag", SEQ_ZOOM_TO_FIT)
      .label("Zoom to Fit")
      .description("Automatically zoom preview image to make it fully fit the region")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_int("show_overexposed")
      .sdna("zebra")
      .label("Show Overexposed")
      .description("Show overexposed areas with zebra stripes")
      .range(0, 110)
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_enum("proxy_render_size")
      .sdna("render_size")
      .items(proxy_render_size_items)
      .label("Proxy Render Size")
      .description("Display preview using full resolution or different proxy resolutions")
      .context_update()
      .update(NC_SPACE | ND_SPACE_SEQUENCER, "rna_SequenceEditor_render_size_update");

  srna.add_bool("use_proxies")
      .sdna("flag", SEQ_USE_PROXIES)
      .label("Use Proxies")
      .description("Use optimized files for faster scrubbing when available")
      .context_update()
      .update(NC_SPACE | ND_SPACE_SEQUENCER, "rna_SequenceEditor_update_cache");

  srna.add_bool("use_clamp_view")
      .sdna("flag", SEQ_CLAMP_VIEW)
      .label("Limit View to Contents")
      .description("Limit timeline height to maximum used channel slot")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_scrubbing_region")
      .sdna("flag", SEQ_SHOW_SCRUBBING_REGION)
      .label("Show Scrubbing Region")
      .description("Region with full playback range for scrubbing in the sequencer")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* Annotations */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .label("Annotation")
      .description("Annotation data for this Preview region")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_enum("overlay_frame_type")
      .sdna("overlay_frame_type")
      .items(overlay_frame_type_items)
      .label("Overlay Type")
      .description("Overlay display method")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_transform_preview")
      .sdna("draw_flag", SEQ_DRAW_EDIT_POINT_PREVIEW)
      .label("Preview Edit Point")
      .description(
          "While editing in the timeline, show the affected frame instead of "
          "the current frame, such as in the blade tool, or when tweaking handles")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* Gizmo toggles. */
  srna.add_bool("show_gizmo")
      .sdna_negative("gizmo_flag", SEQ_GIZMO_HIDE)
      .label("Show Gizmo")
      .description("Show gizmos of all types")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_gizmo_navigate")
      .sdna_negative("gizmo_flag", SEQ_GIZMO_HIDE_NAVIGATE)
      .label("Navigate Gizmo")
      .description("Viewport navigation gizmo")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_gizmo_context")
      .sdna_negative("gizmo_flag", SEQ_GIZMO_HIDE_CONTEXT)
      .label("Context Gizmo")
      .description("Context sensitive gizmos for the active item")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_bool("show_gizmo_tool")
      .sdna_negative("gizmo_flag", SEQ_GIZMO_HIDE_TOOL)
      .label("Tool Gizmo")
      .description("Active tool gizmo")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* Overlay settings. */
  srna.add_bool("show_overlays")
      .sdna("flag", SEQ_SHOW_OVERLAY)
      .label("Show Overlays")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_pointer("preview_overlay")
      .never_null()
      .struct_type("SequencerPreviewOverlay")
      .funcs("rna_SpaceSequenceEditor_preview_overlay_get")
      .label("Preview Overlay Settings")
      .description("Settings for display of overlays");

  srna.add_pointer("timeline_overlay")
      .never_null()
      .struct_type("SequencerTimelineOverlay")
      .funcs("rna_SpaceSequenceEditor_timeline_overlay_get")
      .label("Timeline Overlay Settings")
      .description("Settings for display of overlays");

  srna.add_pointer("cache_overlay")
      .never_null()
      .struct_type("SequencerCacheOverlay")
      .funcs("rna_SpaceSequenceEditor_cache_overlay_get")
      .label("Cache Overlay Settings")
      .description("Settings for display of overlays");
  rna_def_space_sequencer_preview_overlay(brna);
  rna_def_space_sequencer_timeline_overlay(brna);
  rna_def_space_sequencer_cache_overlay(brna);

  /* transform */
  srna.add_float_array("cursor_location", 2, PROP_XYZ)
      .sdna("cursor")
      .label("2D Cursor Location")
      .description("2D cursor location for this view")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  /* Zoom. */
  srna.add_float("zoom_percentage", PROP_PERCENTAGE)
      .funcs("rna_SpaceSequenceEditor_zoom_percentage_get",
             "rna_SpaceSequenceEditor_zoom_percentage_set")
      .default_value(100.0)
      .range(.4, 80000)
      .soft_range(25, 400)
      .step(100)
      .precision(0)
      .label("Zoom")
      .description("Zoom percentage");
}

static void rna_def_space_text(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceTextEditor", "Space");
  srna.sdna("SpaceText").label("Space Text Editor").description("Text editor space data");

  rna_def_space_generic_show_region_toggles(srna, (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_FOOTER));

  /* text */
  srna.add_pointer("text")
      .editable()
      .label("Text")
      .description("Text displayed and edited in this space")
      .funcs(nullptr, "rna_SpaceTextEditor_text_set")
      .update(NC_SPACE | ND_SPACE_TEXT);

  /* display */
  srna.add_bool("show_word_wrap")
      .sdna("wordwrap")
      .funcs(nullptr, "rna_SpaceTextEditor_word_wrap_set")
      .label("Word Wrap")
      .description("Wrap words if there is not enough horizontal space")
      .icon(ICON_WORDWRAP_ON)
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("show_line_numbers")
      .sdna("showlinenrs")
      .label("Line Numbers")
      .description("Show line numbers next to the text")
      .icon(ICON_LINENUMBERS_ON)
      .update(NC_SPACE | ND_SPACE_TEXT);

  rna::FunctionBuilder func = srna.add_function(
      "is_syntax_highlight_supported", "rna_SpaceTextEditor_text_is_syntax_highlight_supported");
  func.add_bool("is_syntax_highlight_supported").label("").function_return();
  func.description(
      "Returns True if the editor supports syntax highlighting "
      "for the current text data-block");

  srna.add_bool("show_syntax_highlight")
      .sdna("showsyntax")
      .label("Syntax Highlight")
      .description("Syntax highlight for scripting")
      .icon(ICON_SYNTAX_ON)
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("show_line_highlight")
      .sdna("line_hlight")
      .label("Highlight Line")
      .description("Highlight the current line")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_int("tab_width")
      .sdna("tabnumber")
      .range(2, 8)
      .label("Tab Width")
      .description("Number of spaces to display tabs with")
      .update(NC_SPACE | ND_SPACE_TEXT, "rna_SpaceTextEditor_updateEdited");

  srna.add_int("font_size")
      .sdna("line_height")
      .range(1, 256) /* Large range since Hi-DPI scales down size. */
      .label("Font Size")
      .description("Font size to use for displaying the text")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("show_margin")
      .sdna("flags", ST_SHOW_MARGIN)
      .label("Show Margin")
      .description("Show right margin")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_int("margin_column")
      .sdna("margin_column")
      .range(0, 1024)
      .label("Margin Column")
      .description("Column number to show right margin at")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_int("top")
      .sdna("top")
      .range(0, INT_MAX)
      .label("Top Line")
      .description("Top line visible")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_int("visible_lines")
      .editable(false)
      .funcs("rna_SpaceTextEditor_visible_lines_get")
      .label("Visible Lines")
      .description("Amount of lines that can be visible in current editor");

  /* functionality options */
  srna.add_bool("use_overwrite")
      .sdna("overwrite", 1)
      .label("Overwrite")
      .description("Overwrite characters when typing rather than inserting them")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("use_live_edit")
      .sdna("live_edit", 1)
      .label("Live Edit")
      .description("Run Python while editing")
      .update(NC_SPACE | ND_SPACE_TEXT);

  /* find */
  srna.add_bool("use_find_all")
      .sdna("flags", ST_FIND_ALL)
      .label("Find All")
      .description("Search in all text data-blocks, instead of only the active one")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("use_find_wrap")
      .sdna("flags", ST_FIND_WRAP)
      .label("Find Wrap")
      .description("Search again from the start of the file when reaching the end")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_bool("use_match_case")
      .sdna("flags", ST_MATCH_CASE)
      .label("Match Case")
      .description("Search string is sensitive to uppercase and lowercase letters")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_string("find_text")
      .sdna("findstr")
      .label("Find Text")
      .description("Text to search for with the find tool")
      .update(NC_SPACE | ND_SPACE_TEXT);

  srna.add_string("replace_text")
      .sdna("replacestr")
      .label("Replace Text")
      .description("Text to replace selected text with using the replace tool")
      .update(NC_SPACE | ND_SPACE_TEXT);

  RNA_api_space_text(srna);
}

static void rna_def_space_dopesheet_overlays(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceDopeSheetOverlay");
  srna.sdna("SpaceAction")
      .nested(brna, "SpaceDopeSheetEditor")
      .path_func("rna_SpaceDopeSheetOverlay_path")
      .label("Overlay Settings");

  srna.add_bool("show_overlays")
      .sdna("overlays.flag", ADS_OVERLAY_SHOW_OVERLAYS)
      .default_value(true)
      .label("Show Overlays")
      .description("Display overlays")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_scene_strip_range")
      .sdna("overlays.flag", ADS_SHOW_SCENE_STRIP_FRAME_RANGE)
      .label("Show Scene Strip Range")
      .description(
          "When using scene time synchronization in the sequence editor, display "
          "the range of the current scene strip")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);
}

static void rna_def_space_dopesheet(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceDopeSheetEditor", "Space");
  srna.sdna("SpaceAction").label("Space Dope Sheet Editor").description("Dope Sheet space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_FOOTER) | (1 << RGN_TYPE_UI) |
                                                (1 << RGN_TYPE_HUD) | (1 << RGN_TYPE_CHANNELS));

  /* mode (hidden in the UI, see 'ui_mode') */
  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_space_action_mode_all_items)
      .label("Mode")
      .description("Editing context being displayed")
      .context_update()
      .update(NC_SPACE | ND_SPACE_DOPESHEET, "rna_SpaceDopeSheetEditor_mode_update");

  srna.add_enum("ui_mode")
      .sdna("mode")
      .items(rna_enum_space_action_ui_mode_items)
      .label("Mode")
      .description("Editing context being displayed")
      .context_update()
      .update(NC_SPACE | ND_SPACE_DOPESHEET, "rna_SpaceDopeSheetEditor_mode_update");

  /* display */
  srna.add_bool("show_seconds")
      .sdna("flag", SACTION_DRAWTIME)
      .label("Use Timecode")
      .description("Show timing as a timecode instead of frames")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("show_sliders")
      .sdna("flag", SACTION_SLIDERS)
      .label("Show Sliders")
      .description("Show sliders beside F-Curve channels")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("show_pose_markers")
      .sdna("flag", SACTION_POSEMARKERS_SHOW)
      .label("Show Pose Markers")
      .description(
          "Show markers belonging to the active action instead of Scene markers "
          "(Action and Shape Key Editors only)")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("show_interpolation")
      .sdna("flag", SACTION_SHOW_INTERPOLATION)
      .label("Show Handles and Interpolation")
      .description("Display keyframe handle types and non-Bézier interpolation modes")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("show_extremes")
      .sdna("flag", SACTION_SHOW_EXTREMES)
      .label("Show Curve Extremes")
      .description(
          "Mark keyframes where the key value flow changes direction, based on "
          "comparison with adjacent keys")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("show_markers")
      .sdna("flag", SACTION_SHOW_MARKERS)
      .label("Show Markers")
      .description("If any exists, show markers in a separate row at the bottom of the editor")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  /* editing */
  srna.add_bool("use_auto_merge_keyframes")
      .sdna_negative("flag", SACTION_NOTRANSKEYCULL)
      .label("Auto-Merge Keyframes")
      .description("Automatically merge nearby keyframes")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("use_realtime_update")
      .sdna_negative("flag", SACTION_NOREALTIMEUPDATES)
      .label("Realtime Updates")
      .description(
          "When transforming keyframes, changes to the animation data are flushed to other views")
      .update(NC_SPACE | ND_SPACE_DOPESHEET);

  srna.add_bool("use_marker_sync")
      .sdna("flag", SACTION_MARKERS_MOVE)
      .label("Sync Markers")
      .description("Sync Markers with keyframe edits");

  /* dopesheet */
  srna.add_pointer("dopesheet")
      .never_null()
      .struct_type("DopeSheet")
      .sdna("ads")
      .label("Dope Sheet")
      .description("Settings for filtering animation data");

  /* displaying cache status */
  srna.add_bool("show_cache")
      .sdna("cache_display", TIME_CACHE_DISPLAY)
      .label("Show Cache")
      .description("Show the status of cached frames in the timeline")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_softbody")
      .sdna("cache_display", TIME_CACHE_SOFTBODY)
      .label("Softbody")
      .description("Show the active object's softbody point cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_particles")
      .sdna("cache_display", TIME_CACHE_PARTICLES)
      .label("Particles")
      .description("Show the active object's particle point cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_cloth")
      .sdna("cache_display", TIME_CACHE_CLOTH)
      .label("Cloth")
      .description("Show the active object's cloth point cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_smoke")
      .sdna("cache_display", TIME_CACHE_SMOKE)
      .label("Smoke")
      .description("Show the active object's smoke cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_compositor")
      .sdna("cache_display", TIME_CACHE_COMPOSITOR)
      .label("Compositor")
      .description("Show the interactive compositor playback cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_simulation_nodes")
      .sdna("cache_display", TIME_CACHE_SIMULATION_NODES)
      .label("Simulation Nodes")
      .description("Show the active object's simulation nodes cache and bake data")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_dynamicpaint")
      .sdna("cache_display", TIME_CACHE_DYNAMICPAINT)
      .label("Dynamic Paint")
      .description("Show the active object's Dynamic Paint cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_bool("cache_rigidbody")
      .sdna("cache_display", TIME_CACHE_RIGIDBODY)
      .label("Rigid Body")
      .description("Show the active object's Rigid Body cache")
      .update(NC_SPACE | ND_SPACE_TIME);

  srna.add_pointer("overlays")
      .never_null()
      .struct_type("SpaceDopeSheetOverlay")
      .funcs("rna_SpaceDopeSheet_overlay_get")
      .label("Overlay Settings")
      .description("Settings for display of overlays");

  rna_def_space_dopesheet_overlays(brna);
}

static void rna_def_space_graph(BlenderRNA *brna)
{
  /* this is basically the same as the one for the 3D-View, but with some entries omitted */
  static const EnumPropertyItem gpivot_items[] = {
      {V3D_AROUND_CENTER_BOUNDS,
       "BOUNDING_BOX_CENTER",
       ICON_PIVOT_BOUNDBOX,
       "Bounding Box Center",
       ""},
      {V3D_AROUND_CURSOR, "CURSOR", ICON_PIVOT_CURSOR, "2D Cursor", ""},
      {V3D_AROUND_LOCAL_ORIGINS,
       "INDIVIDUAL_ORIGINS",
       ICON_PIVOT_INDIVIDUAL,
       "Individual Centers",
       ""},
      // {V3D_AROUND_CENTER_MEDIAN, "MEDIAN_POINT", 0, "Median Point", ""},
      // {V3D_AROUND_ACTIVE, "ACTIVE_ELEMENT", 0, "Active Element", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceGraphEditor", "Space");
  srna.sdna("SpaceGraph").label("Space Graph Editor").description("Graph Editor space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_FOOTER) | (1 << RGN_TYPE_UI) |
                                                (1 << RGN_TYPE_HUD) | (1 << RGN_TYPE_CHANNELS));

  /* mode */
  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_space_graph_mode_items)
      .label("Mode")
      .description("Editing context being displayed")
      .context_update()
      .update(NC_SPACE | ND_SPACE_GRAPH, "rna_SpaceGraphEditor_display_mode_update");

  /* display */
  srna.add_bool("show_seconds")
      .sdna("flag", SIPO_DRAWTIME)
      .label("Use Timecode")
      .description("Show timing as a timecode instead of frames")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("show_sliders")
      .sdna("flag", SIPO_SLIDERS)
      .label("Show Sliders")
      .description("Show sliders beside F-Curve channels")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("show_handles")
      .sdna_negative("flag", SIPO_NOHANDLES)
      .label("Show Handles")
      .description("Show handles of Bézier control points")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("use_auto_lock_translation_axis")
      .sdna("flag", SIPO_AUTOLOCK_AXIS)
      .label("Auto-Lock Key Axis")
      .description("Automatically locks the movement of keyframes to the dominant axis")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("use_only_selected_keyframe_handles")
      .sdna("flag", SIPO_SELVHANDLESONLY)
      .label("Only Selected Keyframes Handles")
      .description("Only show and edit handles of selected keyframes")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("show_markers")
      .sdna("flag", SIPO_SHOW_MARKERS)
      .label("Show Markers")
      .description("If any exists, show markers in a separate row at the bottom of the editor")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("show_extrapolation")
      .sdna_negative("flag", SIPO_NO_DRAW_EXTRAPOLATION)
      .label("Show Extrapolation")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  /* editing */
  srna.add_bool("use_auto_merge_keyframes")
      .sdna_negative("flag", SIPO_NOTRANSKEYCULL)
      .label("Auto-Merge Keyframes")
      .description("Automatically merge nearby keyframes")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_bool("use_realtime_update")
      .sdna_negative("flag", SIPO_NOREALTIMEUPDATES)
      .label("Realtime Updates")
      .description(
          "When transforming keyframes, changes to the animation data are flushed to other views")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  /* cursor */
  srna.add_bool("show_cursor")
      .sdna_negative("flag", SIPO_NODRAWCURSOR)
      .label("Show Cursor")
      .description("Show 2D cursor")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_float("cursor_position_x")
      .sdna("cursorTime")
      .label("Cursor X-Value")
      .description("Graph Editor 2D-Value cursor - X-Value component")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_float("cursor_position_y")
      .sdna("cursorVal")
      .label("Cursor Y-Value")
      .description("Graph Editor 2D-Value cursor - Y-Value component")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  srna.add_enum("pivot_point")
      .sdna("around")
      .items(gpivot_items)
      .label("Pivot Point")
      .description("Pivot center for rotation/scaling")
      .update(NC_SPACE | ND_SPACE_GRAPH);

  /* Dope-sheet. */
  srna.add_pointer("dopesheet")
      .struct_type("DopeSheet")
      .sdna("ads")
      .label("Dope Sheet")
      .description("Settings for filtering animation data");

  /* Read-only state info. */
  srna.add_bool("has_ghost_curves")
      .funcs("rna_SpaceGraphEditor_has_ghost_curves_get")
      .editable(false)
      .label("Has Ghost Curves")
      .description("Graph Editor instance has some ghost curves stored");

  /* Normalize curves. */
  srna.add_bool("use_normalization")
      .sdna("flag", SIPO_NORMALIZE)
      .label("Use Normalization")
      .description(
          "Display curves in normalized range from -1 to 1, "
          "for easier editing of multiple curves with different ranges")
      .context_update()
      .update(NC_SPACE | ND_SPACE_GRAPH, "rna_SpaceGraphEditor_normalize_update");

  srna.add_bool("use_auto_normalization")
      .sdna_negative("flag", SIPO_NORMALIZE_FREEZE)
      .label("Auto Normalization")
      .description("Automatically recalculate curve normalization on every curve edit")
      .update(NC_SPACE | ND_SPACE_GRAPH);
}

static void rna_def_space_nla(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceNLA", "Space");
  srna.sdna("SpaceNla").label("Space Nla Editor").description("NLA editor space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_FOOTER) | (1 << RGN_TYPE_UI) |
                                                (1 << RGN_TYPE_HUD) | (1 << RGN_TYPE_CHANNELS));

  /* display */
  srna.add_bool("show_seconds")
      .sdna("flag", SNLA_DRAWTIME)
      .label("Use Timecode")
      .description("Show timing as a timecode instead of frames")
      .update(NC_SPACE | ND_SPACE_NLA);

  srna.add_bool("show_strip_curves")
      .sdna_negative("flag", SNLA_NOSTRIPCURVES)
      .label("Show Control F-Curves")
      .description("Show influence F-Curves on strips")
      .update(NC_SPACE | ND_SPACE_NLA);

  srna.add_bool("show_local_markers")
      .sdna_negative("flag", SNLA_NOLOCALMARKERS)
      .label("Show Local Markers")
      .description(
          "Show action-local markers on the strips, useful when synchronizing timing across "
          "strips")
      .update(NC_SPACE | ND_SPACE_NLA);

  srna.add_bool("show_markers")
      .sdna("flag", SNLA_SHOW_MARKERS)
      .label("Show Markers")
      .description("If any exists, show markers in a separate row at the bottom of the editor")
      .update(NC_SPACE | ND_SPACE_NLA);

  /* editing */
  srna.add_bool("use_realtime_update")
      .sdna_negative("flag", SNLA_NOREALTIMEUPDATES)
      .label("Realtime Updates")
      .description(
          "When transforming strips, changes to the animation data are flushed to other views")
      .update(NC_SPACE | ND_SPACE_NLA);

  /* dopesheet */
  srna.add_pointer("dopesheet")
      .struct_type("DopeSheet")
      .sdna("ads")
      .label("Dope Sheet")
      .description("Settings for filtering animation data");
}

static void rna_def_console_line(BlenderRNA *brna)
{
  static const EnumPropertyItem console_line_type_items[] = {
      {CONSOLE_LINE_OUTPUT, "OUTPUT", 0, "Output", ""},
      {CONSOLE_LINE_INPUT, "INPUT", 0, "Input", ""},
      {CONSOLE_LINE_INFO, "INFO", 0, "Info", ""},
      {CONSOLE_LINE_ERROR, "ERROR", 0, "Error", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ConsoleLine");
  srna.label("Console Input").description("Input line for the interactive console");

  srna.add_string("body")
      .funcs("rna_ConsoleLine_body_get", "rna_ConsoleLine_body_length", "rna_ConsoleLine_body_set")
      .label("Line")
      .description("Text in the line")
      .update(NC_SPACE | ND_SPACE_CONSOLE)
      .translation_context(BLT_I18NCONTEXT_ID_TEXT);

  srna.add_int("current_character") /* copied from text editor */
      .funcs("rna_ConsoleLine_current_character_get", "rna_ConsoleLine_current_character_set")
      .update(NC_SPACE | ND_SPACE_CONSOLE);

  srna.add_enum("type")
      .sdna("type")
      .items(console_line_type_items)
      .label("Type")
      .description("Console line type when used in scrollback");
}

static void rna_def_space_console(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceConsole", "Space");
  srna.sdna("SpaceConsole").label("Space Console").description("Interactive Python console");

  /* display */
  srna.add_int("font_size") /* copied from text editor */
      .sdna("line_height")
      .range(1, 256) /* Large range since Hi-DPI scales down size. */
      .label("Font Size")
      .description("Font size to use for displaying the text")
      .update("rna_SpaceConsole_rect_update");

  srna.add_int("select_start", PROP_UNSIGNED) /* copied from text editor */
      .sdna("sel_start")
      .update(NC_SPACE | ND_SPACE_CONSOLE);

  srna.add_int("select_end", PROP_UNSIGNED) /* copied from text editor */
      .sdna("sel_end")
      .update(NC_SPACE | ND_SPACE_CONSOLE);

  srna.add_string("prompt").label("Prompt").description("Command line prompt");

  srna.add_string("language")
      .label("Language")
      .description("Command line prompt language")
      .translation_context(BLT_I18NCONTEXT_EDITOR_PYTHON_CONSOLE);

  srna.add_collection("history")
      .sdna("history")
      .struct_type("ConsoleLine")
      .label("History")
      .description("Command history");

  srna.add_collection("scrollback")
      .sdna("scrollback")
      .struct_type("ConsoleLine")
      .label("Output")
      .description("Command output");
}

/* Filter for datablock types in link/append. */
static void rna_def_fileselect_idfilter(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "FileSelectIDFilter");
  srna.sdna("FileSelectParams")
      .nested(brna, "FileSelectParams")
      .label("File Select ID Filter")
      .description("Which ID types to show/hide, when browsing a library");

  const IDFilterEnumPropertyItem *individual_ids_and_categories[] = {
      rna_enum_id_type_filter_items,
      rna_enum_space_file_id_filter_categories,
      nullptr,
  };
  for (uint i = 0; individual_ids_and_categories[i]; i++) {
    for (int j = 0; individual_ids_and_categories[i][j].identifier; j++) {
      srna.add_bool(individual_ids_and_categories[i][j].identifier)
          .sdna("filter_id", individual_ids_and_categories[i][j].flag)
          .label(individual_ids_and_categories[i][j].name)
          .description(individual_ids_and_categories[i][j].description)
          .icon(individual_ids_and_categories[i][j].icon)
          .update(NC_SPACE | ND_SPACE_FILE_PARAMS);
    }
  }
}

/* Filter for datablock types in the Asset Browser. */
static void rna_def_fileselect_asset_idfilter(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FileAssetSelectIDFilter");
  srna.sdna("FileSelectParams")
      .nested(brna, "FileSelectParams")
      .label("File Select Asset Filter")
      .description("Which asset types to show/hide, when browsing an asset library");

  static char experimental_prop_names[INDEX_ID_MAX][MAX_NAME];

  for (uint i = 0; rna_enum_id_type_filter_items[i].identifier; i++) {
    const IDFilterEnumPropertyItem *item = &rna_enum_id_type_filter_items[i];
    const bool is_experimental = (ED_ASSET_TYPE_IDS_NON_EXPERIMENTAL_FLAGS & item->flag) == 0;

    const char *identifier = rna_enum_id_type_filter_items[i].identifier;
    if (is_experimental) {
      /* Create name for experimental property and store in static buffer. */
      SNPRINTF(experimental_prop_names[i], "experimental_%s", identifier);
      identifier = experimental_prop_names[i];
    }

    srna.add_bool(identifier)
        .sdna("filter_id", item->flag)
        .label(item->name)
        .description(item->description)
        .icon(item->icon)
        .update(NC_SPACE | ND_SPACE_FILE_PARAMS);
  }
}

static void rna_def_fileselect_entry(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FileSelectEntry");
  srna.sdna("FileDirEntry")
      .label("File Select Entry")
      .description("A file viewable in the File Browser");

  srna.add_string("name", PROP_FILENAME)
      .editable_func("rna_FileBrowser_FileSelectEntry_name_editable")
      .editable(false)
      .funcs("rna_FileBrowser_FileSelectEntry_name_get",
             "rna_FileBrowser_FileSelectEntry_name_length")
      .label("Name")
      .name_property();

  srna.add_string("relative_path", PROP_FILEPATH)
      .funcs("rna_FileBrowser_FileSelectEntry_relative_path_get",
             "rna_FileBrowser_FileSelectEntry_relative_path_length")
      .label("Relative Path")
      .description(
          "Path relative to the directory currently displayed in the File "
          "Browser (includes the file name)")
      .editable(false);

  srna.add_int("preview_icon_id")
      .label("Icon ID")
      .description(
          "Unique integer identifying the preview of this file as an icon (zero means invalid)")
      .range(INT_MIN, INT_MAX)
      .editable(false)
      .funcs("rna_FileBrowser_FileSelectEntry_preview_icon_id_get");

  srna.add_pointer("asset_data")
      .struct_type("AssetMetaData")
      .funcs("rna_FileBrowser_FileSelectEntry_asset_data_get")
      .label("Asset Data")
      .description("Asset data, valid if the file represents an asset");
}

static void rna_def_fileselect_params(BlenderRNA *brna)
{
  static const EnumPropertyItem display_size_items[] = {
      {32, "TINY", 0, "Tiny", ""},
      {64, "SMALL", 0, "Small", ""},
      {96, "NORMAL", 0, "Medium", ""},
      {128, "BIG", 0, "Big", ""},
      {192, "LARGE", 0, "Large", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FileSelectParams");
  srna.path_func("rna_FileSelectParams_path")
      .label("File Select Parameters")
      .description("File Select Parameters");

  srna.add_string("title")
      .sdna("title")
      .label("Title")
      .description("Title for the file browser")
      .editable(false);

  /* Use BYTESTRING rather than DIRPATH as sub-type so UI code doesn't add OT_directory_browse
   * button when displaying this prop in the file browser (it would just open a file browser). That
   * should be the only effective difference between the two. */
  srna.add_string("directory", PROP_BYTESTRING)
      .sdna("dir")
      .label("Directory")
      .description("Directory displayed in the file browser")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_string("filename", PROP_FILENAME)
      .sdna("file")
      .label("File Name")
      .description("Active file in the file browser")
      .editable_func("rna_FileSelectParams_filename_editable")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_library_browsing")
      .label("Library Browser")
      .description("Whether we may browse Blender files' content or not")
      .editable(false)
      .funcs("rna_FileSelectParams_use_lib_get");

  srna.add_enum("display_type")
      .sdna("display")
      .items(fileselectparams_display_type_items)
      .funcs(nullptr, nullptr, "rna_FileSelectParams_display_type_itemf")
      .default_func("rna_FileSelectParams_display_type_default")
      .label("Display Mode")
      .description("Display mode for the file list")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_enum("recursion_level")
      .items(fileselectparams_recursion_level_items)
      .funcs(nullptr, nullptr, "rna_FileSelectParams_recursion_level_itemf")
      .label("Recursion")
      .description("Numbers of dirtree levels to show simultaneously")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("show_details_size")
      .sdna("details_flags", FILE_DETAILS_SIZE)
      .label("File Size")
      .description("Show a column listing the size of each file")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("show_details_datetime")
      .sdna("details_flags", FILE_DETAILS_DATETIME)
      .label("File Modification Date")
      .description("Show a column listing the date and time of modification for each file")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter")
      .sdna("flag", FILE_FILTER)
      .label("Filter Files")
      .description("Enable filtering of files")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("show_hidden")
      .sdna_negative("flag", FILE_HIDE_DOT)
      .label("Show Hidden")
      .description("Show hidden dot files")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_enum("sort_method")
      .sdna("sort")
      .items(rna_enum_fileselect_params_sort_items)
      .funcs(nullptr, nullptr, "rna_FileSelectParams_sort_method_itemf")
      .label("Sort")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_sort_invert")
      .sdna("flag", FILE_SORT_INVERT)
      .label("Reverse Sorting")
      .description("Sort items descending, from highest value to lowest")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_image")
      .sdna("filter", FILE_TYPE_IMAGE)
      .label("Filter Images")
      .description("Show image files")
      .icon(ICON_FILE_IMAGE)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_blender")
      .sdna("filter", FILE_TYPE_BLENDER)
      .label("Filter Blender")
      .description("Show .blend files")
      .icon(ICON_FILE_BLEND)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_backup")
      .sdna("filter", FILE_TYPE_BLENDER_BACKUP)
      .label("Filter Blender Backup Files")
      .description("Show .blend1, .blend2, etc. files")
      .icon(ICON_FILE_BACKUP)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_movie")
      .sdna("filter", FILE_TYPE_MOVIE)
      .label("Filter Movies")
      .description("Show movie files")
      .icon(ICON_FILE_MOVIE)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_script")
      .sdna("filter", FILE_TYPE_PYSCRIPT)
      .label("Filter Script")
      .description("Show script files")
      .icon(ICON_FILE_SCRIPT)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_font")
      .sdna("filter", FILE_TYPE_FTFONT)
      .label("Filter Fonts")
      .description("Show font files")
      .icon(ICON_FILE_FONT)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_sound")
      .sdna("filter", FILE_TYPE_SOUND)
      .label("Filter Sound")
      .description("Show sound files")
      .icon(ICON_FILE_SOUND)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_text")
      .sdna("filter", FILE_TYPE_TEXT)
      .label("Filter Text")
      .description("Show text files")
      .icon(ICON_FILE_TEXT)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_volume")
      .sdna("filter", FILE_TYPE_VOLUME)
      .label("Filter Volume")
      .description("Show 3D volume files")
      .icon(ICON_FILE_VOLUME)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_folder")
      .sdna("filter", FILE_TYPE_FOLDER)
      .label("Filter Folder")
      .description("Show folders")
      .icon(ICON_FILE_FOLDER)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_blendid")
      .sdna("filter", FILE_TYPE_BLENDERLIB)
      .label("Filter Blender IDs")
      .description("Show .blend files items (objects, materials, etc.)")
      .icon(ICON_BLENDER)
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("use_filter_asset_only")
      .sdna("flag", FILE_ASSETS_ONLY)
      .label("Only Assets")
      .description("Hide .blend files items that are not data-blocks with asset metadata")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_pointer("filter_id")
      .never_null()
      .struct_type("FileSelectIDFilter")
      .funcs("rna_FileSelectParams_filter_id_get")
      .label("Filter ID Types")
      .description("Which ID types to show/hide, when browsing a library");

  srna.add_string("filter_glob")
      .sdna("filter_glob")
      .label("Extension Filter")
      .description(
          "UNIX shell-like filename patterns matching, supports wildcards ('*') "
          "and list of patterns separated by ';'")
      .funcs(nullptr, nullptr, "rna_FileSelectParams_filter_glob_set")
      .update(NC_SPACE | ND_SPACE_FILE_LIST);

  srna.add_string("filter_search")
      .sdna("filter_search")
      .label("Name or Tag Filter")
      .description("Filter by name or tag, supports '*' wildcard")
      .textedit_update()
      .update(NC_SPACE | ND_SPACE_FILE_LIST);

  srna.add_int("display_size")
      .sdna("thumbnail_size")
      .label("Display Size")
      .description("Change the size of thumbnails")
      .update(NC_SPACE | ND_SPACE_FILE_LIST)
      .default_value(96)
      .range(16, 256)
      .soft_range(24, 256);

  srna.add_enum("display_size_discrete")
      .sdna("thumbnail_size")
      .items(display_size_items)
      .label("Display Size")
      .description("Change the size of thumbnails in discrete steps")
      .update(NC_SPACE | ND_SPACE_FILE_LIST);

  srna.add_int("list_display_size")
      .sdna("list_thumbnail_size")
      .label("Display Size")
      .description("Change the size of thumbnails in list views")
      .update(NC_SPACE | ND_SPACE_FILE_LIST)
      .default_value(32)
      .range(16, 128);

  srna.add_int("list_column_size")
      .label("Columns Size")
      .description("The width of columns in horizontal list views")
      .update(NC_SPACE | ND_SPACE_FILE_LIST)
      .default_value(32)
      .range(32, 750);
}

static void rna_def_fileselect_asset_params(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FileAssetSelectParams", "FileSelectParams");
  srna.label("Asset Select Parameters")
      .description("Settings for the file selection in Asset Browser mode");

  rna_def_asset_library_ui_reference_common(srna,
                                            "rna_FileAssetSelectParams_asset_library_get",
                                            "rna_FileAssetSelectParams_asset_library_set")
      .label("Asset Library")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_string("catalog_id")
      .funcs("rna_FileAssetSelectParams_catalog_id_get",
             "rna_FileAssetSelectParams_catalog_id_length",
             "rna_FileAssetSelectParams_catalog_id_set")
      .label("Catalog UUID")
      .description("The UUID of the catalog shown in the browser")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_enum("asset_catalog_visibility")
      .sdna("asset_catalog_visibility")
      .items(rna_enum_asset_catalog_visibility_items)
      .label("Catalog Visibility")
      .description("Which assets to show based on catalog filter")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_pointer("filter_asset_id")
      .never_null()
      .struct_type("FileAssetSelectIDFilter")
      .funcs("rna_FileAssetSelectParams_filter_id_get")
      .label("Filter Asset Types")
      .description("Which asset types to show/hide, when browsing an asset library");

  srna.add_enum("import_method")
      .items(rna_enum_fileselect_params_asset_import_method_items)
      .funcs(nullptr, nullptr, "rna_FileAssetSelectParams_import_method_itemf")
      .label("Import Method")
      .description("Determine how the asset will be imported")
      /* Asset drag info saved by buttons stores the import method, so the space must redraw when
       * import method changes. */
      .update(NC_SPACE | ND_SPACE_FILE_LIST);

  srna.add_bool("instance_collections_on_link")
      .sdna("import_flags", FILE_ASSET_IMPORT_INSTANCE_COLLECTIONS_ON_LINK)
      .label("Instance Collections on Linking")
      .description(
          "Create instances for collections when linking, rather than adding "
          "them directly to the scene")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_enum("asset_access")
      .items(rna_enum_asset_access_items)
      .label("Asset Access")
      .description("Choose the visibility of online and offline assets")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);

  srna.add_bool("instance_collections_on_append")
      .sdna("import_flags", FILE_ASSET_IMPORT_INSTANCE_COLLECTIONS_ON_APPEND)
      .label("Instance Collections on Appending")
      .description(
          "Create instances for collections when appending, rather than adding "
          "them directly to the scene")
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS);
}

static void rna_def_filemenu_entry(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "FileBrowserFSMenuEntry");
  srna.sdna("FSMenuEntry").label("File Select Parameters").description("File Select Parameters");

  srna.add_string("path", PROP_FILEPATH)
      .funcs("rna_FileBrowser_FSMenuEntry_path_get",
             "rna_FileBrowser_FSMenuEntry_path_length",
             "rna_FileBrowser_FSMenuEntry_path_set")
      .label("Path")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER);

  /* Use #PROP_FILENAME sub-type so the UI can manipulate non-UTF8 names. */
  srna.add_string("name", PROP_FILENAME)
      .funcs("rna_FileBrowser_FSMenuEntry_name_get",
             "rna_FileBrowser_FSMenuEntry_name_length",
             "rna_FileBrowser_FSMenuEntry_name_set")
      .editable_func("rna_FileBrowser_FSMenuEntry_name_get_editable")
      .label("Name")
      .name_property();

  srna.add_int("icon")
      .funcs("rna_FileBrowser_FSMenuEntry_icon_get", "rna_FileBrowser_FSMenuEntry_icon_set")
      .label("Icon");

  srna.add_bool("use_save")
      .funcs("rna_FileBrowser_FSMenuEntry_use_save_get")
      .label("Save")
      .description("Whether this path is saved in bookmarks, or generated from OS")
      .editable(false);
}

static void rna_def_space_filebrowser(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceFileBrowser", "Space");
  srna.sdna("SpaceFile").label("Space File Browser").description("File browser space data");

  rna_def_space_generic_show_region_toggles(
      srna, (1 << RGN_TYPE_TOOLS) | (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_TOOL_PROPS));

  srna.add_enum("browse_mode")
      .items(rna_enum_space_file_browse_mode_items)
      .label("Browsing Mode")
      .description("Type of the File Editor view (regular file browsing or asset browsing)")
      .update("rna_SpaceFileBrowser_browse_mode_update");

  srna.add_pointer("params")
      .struct_type("FileSelectParams")
      .funcs("rna_FileBrowser_params_get", nullptr, "rna_FileBrowser_params_typef")
      .label("Filebrowser Parameter")
      .description("Parameters and Settings for the Filebrowser");

  srna.add_pointer("active_operator").sdna("op").label("Active Operator");

  /* Keep this for compatibility with existing presets,
   * not exposed in c++ API because of keyword conflict. */
  srna.add_pointer("operator").sdna("op").label("Active Operator");

  /* bookmarks, recent files etc. */
  srna.add_collection("system_folders")
      .struct_type("FileBrowserFSMenuEntry")
      .label("System Folders")
      .description("System's folders (usually root, available hard drives, etc)")
      .funcs("rna_FileBrowser_FSMenuSystem_data_begin",
             "rna_FileBrowser_FSMenu_next",
             "rna_FileBrowser_FSMenu_end",
             "rna_FileBrowser_FSMenu_get",
             "rna_FileBrowser_FSMenuSystem_data_length")
      .editable(false);

  srna.add_int("system_folders_active")
      .label("Active System Folder")
      .description("Index of active system folder (-1 if none)")
      .default_value(-1)
      .range(-1, INT_MAX)
      .sdna("systemnr")
      .funcs("rna_FileBrowser_FSMenuSystem_active_get",
             "rna_FileBrowser_FSMenuSystem_active_set",
             "rna_FileBrowser_FSMenuSystem_active_range")
      .context_update()
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS, "rna_FileBrowser_FSMenu_active_update");

  srna.add_collection("system_bookmarks")
      .struct_type("FileBrowserFSMenuEntry")
      .label("System Bookmarks")
      .description("System's bookmarks")
      .funcs("rna_FileBrowser_FSMenuSystemBookmark_data_begin",
             "rna_FileBrowser_FSMenu_next",
             "rna_FileBrowser_FSMenu_end",
             "rna_FileBrowser_FSMenu_get",
             "rna_FileBrowser_FSMenuSystemBookmark_data_length")
      .editable(false);

  srna.add_int("system_bookmarks_active")
      .label("Active System Bookmark")
      .description("Index of active system bookmark (-1 if none)")
      .default_value(-1)
      .range(-1, INT_MAX)
      .sdna("system_bookmarknr")
      .funcs("rna_FileBrowser_FSMenuSystemBookmark_active_get",
             "rna_FileBrowser_FSMenuSystemBookmark_active_set",
             "rna_FileBrowser_FSMenuSystemBookmark_active_range")
      .context_update()
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS, "rna_FileBrowser_FSMenu_active_update");

  srna.add_collection("bookmarks")
      .struct_type("FileBrowserFSMenuEntry")
      .label("Bookmarks")
      .description("User's bookmarks")
      .funcs("rna_FileBrowser_FSMenuBookmark_data_begin",
             "rna_FileBrowser_FSMenu_next",
             "rna_FileBrowser_FSMenu_end",
             "rna_FileBrowser_FSMenu_get",
             "rna_FileBrowser_FSMenuBookmark_data_length")
      .editable();

  srna.add_int("bookmarks_active")
      .label("Active Bookmark")
      .description("Index of active bookmark (-1 if none)")
      .default_value(-1)
      .range(-1, INT_MAX)
      .sdna("bookmarknr")
      .funcs("rna_FileBrowser_FSMenuBookmark_active_get",
             "rna_FileBrowser_FSMenuBookmark_active_set",
             "rna_FileBrowser_FSMenuBookmark_active_range")
      .context_update()
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS, "rna_FileBrowser_FSMenu_active_update");

  srna.add_collection("recent_folders")
      .struct_type("FileBrowserFSMenuEntry")
      .label("Recent Folders")
      .funcs("rna_FileBrowser_FSMenuRecent_data_begin",
             "rna_FileBrowser_FSMenu_next",
             "rna_FileBrowser_FSMenu_end",
             "rna_FileBrowser_FSMenu_get",
             "rna_FileBrowser_FSMenuRecent_data_length")
      .editable();

  srna.add_int("recent_folders_active")
      .label("Active Recent Folder")
      .description("Index of active recent folder (-1 if none)")
      .default_value(-1)
      .range(-1, INT_MAX)
      .sdna("recentnr")
      .funcs("rna_FileBrowser_FSMenuRecent_active_get",
             "rna_FileBrowser_FSMenuRecent_active_set",
             "rna_FileBrowser_FSMenuRecent_active_range")
      .context_update()
      .update(NC_SPACE | ND_SPACE_FILE_PARAMS, "rna_FileBrowser_FSMenu_active_update");

  RNA_api_space_filebrowser(srna);
}

static void rna_def_space_info(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceInfo", "Space");
  srna.sdna("SpaceInfo").label("Space Info").description("Info space data");

  /* reporting display */
  srna.add_bool("show_report_debug")
      .sdna("rpt_mask", INFO_RPT_DEBUG)
      .label("Show Debug")
      .description("Display debug reporting info")
      .update(NC_SPACE | ND_SPACE_INFO_REPORT);

  srna.add_bool("show_report_info")
      .sdna("rpt_mask", INFO_RPT_INFO)
      .label("Show Info")
      .description("Display general information")
      .update(NC_SPACE | ND_SPACE_INFO_REPORT);

  srna.add_bool("show_report_operator")
      .sdna("rpt_mask", INFO_RPT_OP)
      .label("Show Operator")
      .description("Display the operator log")
      .update(NC_SPACE | ND_SPACE_INFO_REPORT);

  srna.add_bool("show_report_warning")
      .sdna("rpt_mask", INFO_RPT_WARN)
      .label("Show Warn")
      .description("Display warnings")
      .update(NC_SPACE | ND_SPACE_INFO_REPORT);

  srna.add_bool("show_report_error")
      .sdna("rpt_mask", INFO_RPT_ERR)
      .label("Show Error")
      .description("Display error text")
      .update(NC_SPACE | ND_SPACE_INFO_REPORT);
}

static void rna_def_space_userpref(BlenderRNA *brna)
{
  static const EnumPropertyItem filter_type_items[] = {
      {0, "NAME", 0, "Name", "Filter based on the operator name"},
      {1, "KEY", 0, "Key-Binding", "Filter based on key bindings"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpacePreferences", "Space");
  srna.sdna("SpaceUserPref")
      .label("Space Preferences")
      .description("Blender preferences space data");

  rna_def_space_generic_show_region_toggles(srna, (1 << RGN_TYPE_UI));

  srna.add_enum("filter_type")
      .sdna("filter_type")
      .items(filter_type_items)
      .label("Filter Type")
      .description("Filter method")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_string("filter_text")
      .sdna("filter")
      .textedit_update()
      .label("Filter")
      .description("Search term for filtering in the UI");

  srna.add_bool_array("tab_search_results", 0)
      .editable(false)
      .funcs("rna_SpaceUserPref_tab_search_results_get")
      .dynamic("rna_SpaceUserPref_tab_search_results_getlength")
      .label("Tab Search Results")
      .description("Whether or not each visible tab has a search result");
  srna.add_string("search_filter")
      /* The search filter is stored in the property editor's runtime which
       * is only defined in an internal header, so use the getter / setter here. */
      .funcs("rna_SpaceUserPref_search_filter_get",
             "rna_SpaceUserPref_search_filter_length",
             "rna_SpaceUserPref_search_filter_set")
      .editable_func("rna_SpaceUserPref_search_filter_editable")
      .label("Display Filter")
      .description("Live search filtering string")
      .textedit_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES, "rna_SpaceUserPref_search_filter_update");
}

static void rna_def_node_tree_path(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodeTreePath");
  srna.sdna("bNodeTreePath")
      .label("Node Tree Path")
      .description("Element of the node space tree path");

  srna.add_pointer("node_tree")
      .sdna("nodetree")
      .editable(false)
      .label("Node Tree")
      .description("Base node tree from context");
}

static void rna_def_space_node_path_api(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("SpaceNodeEditorPath");
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceNodeEditorPath");
  srna.sdna("SpaceNode")
      .label("Space Node Editor Path")
      .description("History of node trees in the editor");

  srna.add_string("to_string")
      .funcs("rna_SpaceNodeEditor_path_get", "rna_SpaceNodeEditor_path_length")
      .editable(false)
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER);
  srna.label("Path").description("Get the node tree path as a string");

  rna::FunctionBuilder func = srna.add_function("clear", "rna_SpaceNodeEditor_path_clear");
  func.description("Reset the node tree path").use_context();

  func = srna.add_function("start", "rna_SpaceNodeEditor_path_start");
  func.description("Set the root node tree").use_context();
  func.add_pointer("node_tree")
      .struct_type("NodeTree")
      .label("Node Tree")
      .required()
      .rna_pointer();

  func = srna.add_function("append", "rna_SpaceNodeEditor_path_append");
  func.description("Append a node group tree to the path").use_context();
  func.add_pointer("node_tree")
      .struct_type("NodeTree")
      .label("Node Tree")
      .description("Node tree to append to the node editor path")
      .required()
      .rna_pointer();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Group node linking to this node tree")
      .rna_pointer();

  func = srna.add_function("pop", "rna_SpaceNodeEditor_path_pop");
  func.description("Remove the last node tree from the path").use_context();
}

static void rna_def_space_node_overlay(BlenderRNA *brna)
{
  static const EnumPropertyItem preview_shapes[] = {
      {SN_OVERLAY_PREVIEW_FLAT, "FLAT", ICON_MESH_PLANE, "Flat", "Use the default flat previews"},
      {SN_OVERLAY_PREVIEW_3D,
       "3D",
       ICON_SPHERE,
       "3D",
       "Use the material preview scene for the node previews"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceNodeOverlay");
  srna.sdna("SpaceNode")
      .nested(brna, "SpaceNodeEditor")
      .path_func("rna_SpaceNodeOverlay_path")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the Node Editor");

  srna.add_bool("show_overlays")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_OVERLAYS)
      .default_value(true)
      .label("Show Overlays")
      .description("Display overlays like colored or dashed wires")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_wire_color")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_WIRE_COLORS)
      .default_value(true)
      .label("Show Wire Colors")
      .description("Color node links based on their connected sockets")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_reroute_auto_labels")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_REROUTE_AUTO_LABELS)
      .default_value(false)
      .label("Show Reroute Auto Labels")
      .description("Label reroute nodes based on the label of connected reroute nodes")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_timing")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_TIMINGS)
      .default_value(false)
      .label("Show Timing")
      .description("Display each node's last execution time")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_context_path")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_PATH)
      .default_value(true)
      .label("Show Tree Path")
      .description("Display breadcrumbs for the editor's context")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_named_attributes")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_NAMED_ATTRIBUTES)
      .default_value(true)
      .label("Show Named Attributes")
      .description("Show when nodes are using named attributes")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_previews")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_PREVIEWS)
      .default_value(false)
      .label("Show Node Previews")
      .description("Display each node's preview if node is toggled")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_enum("preview_shape")
      .sdna("overlay.preview_shape")
      .items(preview_shapes)
      .default_value(SN_OVERLAY_PREVIEW_FLAT)
      .label("Preview Shape")
      .description("Preview shape used by the node previews")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_render_size")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_RENDER_REGION)
      .default_value(true)
      .label("Render Region")
      .description("Display the region of the final render")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_text_info")
      .sdna("overlay.flag", SN_OVERLAY_SHOW_TEXT_INFO)
      .label("Text Info")
      .description("Display overlay text")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_float("passepartout_alpha", PROP_FACTOR)
      .sdna("overlay.passepartout_alpha")
      .default_value(0.5f)
      .label("Passepartout Alpha")
      .description("Opacity of the darkened overlay outside the render region")
      .update(NC_SPACE | ND_SPACE_NODE);
}

static void rna_def_space_node(BlenderRNA *brna)
{
  rna::StructBuilder srna;
  PropertyRNA *prop;

  static const EnumPropertyItem texture_id_type_items[] = {
      {SNODE_TEX_WORLD, "WORLD", ICON_WORLD_DATA, "World", "Edit texture nodes from World"},
      {SNODE_TEX_BRUSH, "BRUSH", ICON_BRUSH_DATA, "Brush", "Edit texture nodes from Brush"},
#  ifdef WITH_FREESTYLE
      {SNODE_TEX_LINESTYLE,
       "LINESTYLE",
       ICON_LINE_DATA,
       "Line Style",
       "Edit texture nodes from Line Style"},
#  endif
  };

  static const EnumPropertyItem shader_type_items[] = {
      {SNODE_SHADER_OBJECT, "OBJECT", ICON_OBJECT_DATA, "Object", "Edit shader nodes from Object"},
      {SNODE_SHADER_WORLD, "WORLD", ICON_WORLD_DATA, "World", "Edit shader nodes from World"},
#  ifdef WITH_FREESTYLE
      {SNODE_SHADER_LINESTYLE,
       "LINESTYLE",
       ICON_LINE_DATA,
       "Line Style",
       "Edit shader nodes from Line Style"},
#  endif
  };

  static const EnumPropertyItem backdrop_channels_items[] = {
      {SNODE_USE_ALPHA,
       "COLOR_ALPHA",
       ICON_IMAGE_RGB_ALPHA,
       "Color & Alpha",
       "Display image with RGB colors and alpha transparency"},
      {0, "COLOR", ICON_IMAGE_RGB, "Color", "Display image with RGB colors"},
      {SNODE_SHOW_ALPHA, "ALPHA", ICON_IMAGE_ALPHA, "Alpha", "Display alpha transparency channel"},
      {SNODE_SHOW_R, "RED", ICON_RGB_RED, "Red", ""},
      {SNODE_SHOW_G, "GREEN", ICON_RGB_GREEN, "Green", ""},
      {SNODE_SHOW_B, "BLUE", ICON_RGB_BLUE, "Blue", ""},
  };

  static const EnumPropertyItem insert_ofs_dir_items[] = {
      {SNODE_INSERTOFS_DIR_RIGHT, "RIGHT", 0, "Right"},
      {SNODE_INSERTOFS_DIR_LEFT, "LEFT", 0, "Left"},
  };

  srna = rna::add_struct(brna, "SpaceNodeEditor", "Space");
  srna.sdna("SpaceNode").label("Space Node Editor").description("Node editor space data");

  rna_def_space_generic_show_region_toggles(
      srna, (1 << RGN_TYPE_TOOLS) | (1 << RGN_TYPE_UI) | (1 << RGN_TYPE_ASSET_SHELF));

  srna.add_enum("tree_type")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs("rna_SpaceNodeEditor_tree_type_get",
             "rna_SpaceNodeEditor_tree_type_set",
             "rna_SpaceNodeEditor_tree_type_itemf")
      .enum_no_context()
      .label("Tree Type")
      .description("Node tree type to display and edit")
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_enum("texture_type")
      .sdna("texfrom")
      .items(texture_id_type_items)
      .label("Texture Type")
      .description("Type of data to take texture from")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_enum("shader_type")
      .sdna("shaderfrom")
      .items(shader_type_items)
      .label("Shader Type")
      .description("Type of data to take shader from")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_enum("node_tree_sub_type")
      .sdna("node_tree_sub_type")
      .items(rna_enum_dummy_NULL_items)
      .funcs(nullptr, nullptr, "rna_SpaceNodeEditor_node_tree_sub_type_itemf")
      .label("Node Tree Sub-Type")
      .update(NC_SPACE | ND_SPACE_NODE, "rna_SpaceNodeEditor_node_tree_sub_type_update");

  srna.add_pointer("id").editable(false).label("ID").description(
      "Data-block whose nodes are being edited");

  srna.add_pointer("id_from").sdna("from").editable(false).label("ID From").description(
      "Data-block from which the edited data-block is linked");

  prop = srna.add_collection("path")
             .sdna("treepath")
             .struct_type("NodeTreePath")
             .label("Node Tree Path")
             .description("Path from the data-block to the currently edited node tree");
  rna_def_space_node_path_api(brna, prop);

  srna.add_pointer("node_tree")
      .funcs(nullptr,
             "rna_SpaceNodeEditor_node_tree_set",
             nullptr,
             "rna_SpaceNodeEditor_node_tree_poll")
      .sdna("nodetree")
      .editable()
      .context_update()
      .id_refcount(false)
      .label("Node Tree")
      .description("Base node tree from context")
      .update(NC_SPACE | ND_SPACE_NODE, "rna_SpaceNodeEditor_node_tree_update");

  srna.add_pointer("edit_tree")
      .sdna("edittree")
      .editable(false)
      .label("Edit Tree")
      .description("Node tree being displayed and edited");

  srna.add_bool("pin")
      .sdna("flag", SNODE_PIN)
      .label("Pinned")
      .description("Use the pinned node tree")
      .icon(ICON_UNPINNED, 1)
      .update(NC_SPACE | ND_SPACE_NODE);

  srna.add_bool("show_backdrop")
      .sdna("flag", SNODE_BACKDRAW)
      .label("Backdrop")
      .description("Use active Viewer Node output as backdrop for compositing nodes")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW, "rna_SpaceNodeEditor_show_backdrop_update");

  srna.add_pointer("selected_node_group")
      .id_refcount(false)
      .funcs(nullptr, nullptr, nullptr, "rna_SpaceNodeEditor_selected_node_group_poll")
      .editable()
      .context_update()
      .label("Selected Node Group")
      .description("Node group to edit")
      .update(NC_SPACE | ND_SPACE_NODE, "rna_SpaceNodeEditor_node_tree_update");

  srna.add_bool("show_annotation")
      .sdna("flag", SNODE_SHOW_GPENCIL)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  srna.add_float("backdrop_zoom")
      .sdna("zoom")
      .default_value(1.0f)
      .range(0.01f, FLT_MAX)
      .soft_range(0.01, 100)
      .step(1)
      .precision(2)
      .label("Backdrop Zoom")
      .description("Backdrop zoom factor")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  srna.add_float_array("backdrop_offset", 2, PROP_XYZ)
      .sdna("xof")
      .label("Backdrop Offset")
      .description("Backdrop offset")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  srna.add_enum("backdrop_channels")
      .sdna_bitflag("flag")
      .items(backdrop_channels_items)
      .label("Display Channels")
      .description("Channels of the image to draw")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);
  /* the mx/my "cursor" in the node editor is used only by operators to store the mouse position */
  srna.add_float_array("cursor_location", 2, PROP_XYZ)
      .funcs("rna_SpaceNodeEditor_cursor_location_get", "rna_SpaceNodeEditor_cursor_location_set")
      .label("Cursor Location")
      .description("Location for adding new nodes")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  srna.add_enum("insert_offset_direction")
      .sdna_bitflag("insert_ofs_dir")
      .items(insert_ofs_dir_items)
      .label("Auto-offset Direction")
      .description("Direction to offset nodes on insertion")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  /* Gizmo Toggles. */
  srna.add_bool("show_gizmo")
      .sdna_negative("gizmo_flag", SNODE_GIZMO_HIDE)
      .label("Show Gizmo")
      .description("Show gizmos of all types")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  srna.add_bool("show_gizmo_active_node")
      .sdna_negative("gizmo_flag", SNODE_GIZMO_HIDE_ACTIVE_NODE)
      .label("Active Node")
      .description("Context sensitive gizmo for the active node")
      .update(NC_SPACE | ND_SPACE_NODE_VIEW);

  /* Overlays */
  srna.add_pointer("overlay")
      .never_null()
      .struct_type("SpaceNodeOverlay")
      .funcs("rna_SpaceNode_overlay_get")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the Node Editor");

  srna.add_bool("supports_previews")
      .funcs("rna_SpaceNode_supports_previews")
      .editable(false)
      .label("Supports Previews")
      .description("Whether the node editor's type supports displaying node previews");

  rna_def_space_node_overlay(brna);
  RNA_api_space_node(srna);
}

static void rna_def_space_clip_overlay(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceClipOverlay");
  srna.sdna("SpaceClip")
      .nested(brna, "SpaceClipEditor")
      .path_func("rna_SpaceClipOverlay_path")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the Movie Clip editor");

  srna.add_bool("show_overlays")
      .sdna("overlay.flag", SC_SHOW_OVERLAYS)
      .label("Show Overlays")
      .description("Display overlays like cursor and annotations")
      .update(NC_SPACE | ND_SPACE_CLIP);

  srna.add_bool("show_cursor")
      .sdna("overlay.flag", SC_SHOW_CURSOR)
      .label("Show Overlays")
      .description("Display 2D cursor")
      .update(NC_SPACE | ND_SPACE_CLIP);
}

static void rna_def_space_clip(BlenderRNA *brna)
{
  static const EnumPropertyItem view_items[] = {
      {SC_VIEW_CLIP, "CLIP", ICON_SEQUENCE, "Clip", "Show editing clip preview"},
      {SC_VIEW_GRAPH, "GRAPH", ICON_GRAPH, "Graph", "Show graph view for active element"},
      {SC_VIEW_DOPESHEET,
       "DOPESHEET",
       ICON_ACTION,
       "Dope Sheet",
       "Dope Sheet view for tracking data"},
  };

  static const EnumPropertyItem annotation_source_items[] = {
      {SC_GPENCIL_SRC_CLIP,
       "CLIP",
       0,
       "Clip",
       "Show annotation data-block which belongs to movie clip"},
      {SC_GPENCIL_SRC_TRACK,
       "TRACK",
       0,
       "Track",
       "Show annotation data-block which belongs to active track"},
  };

  static const EnumPropertyItem pivot_items[] = {
      {V3D_AROUND_CENTER_BOUNDS,
       "BOUNDING_BOX_CENTER",
       ICON_PIVOT_BOUNDBOX,
       "Bounding Box Center",
       "Pivot around bounding box center of selected object(s)"},
      {V3D_AROUND_CURSOR, "CURSOR", ICON_PIVOT_CURSOR, "2D Cursor", "Pivot around the 2D cursor"},
      {V3D_AROUND_LOCAL_ORIGINS,
       "INDIVIDUAL_ORIGINS",
       ICON_PIVOT_INDIVIDUAL,
       "Individual Origins",
       "Pivot around each object's own origin"},
      {V3D_AROUND_CENTER_MEDIAN,
       "MEDIAN_POINT",
       ICON_PIVOT_MEDIAN,
       "Median Point",
       "Pivot around the median point of selected objects"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceClipEditor", "Space");
  srna.sdna("SpaceClip").label("Space Clip Editor").description("Clip editor space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_TOOLS) | (1 << RGN_TYPE_UI) |
                                                (1 << RGN_TYPE_HUD) | (1 << RGN_TYPE_CHANNELS));

  /* movieclip */
  srna.add_pointer("clip")
      .editable()
      .label("Movie Clip")
      .description("Movie clip displayed and edited in this space")
      .funcs(nullptr, "rna_SpaceClipEditor_clip_set")
      .id_refcount(false)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* clip user */
  srna.add_pointer("clip_user")
      .never_null()
      .struct_type("MovieClipUser")
      .sdna("user")
      .label("Movie Clip User")
      .description("Parameters defining which frame of the movie clip is displayed")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* mask */
  rna_def_space_mask_info(srna, NC_SPACE | ND_SPACE_CLIP, "rna_SpaceClipEditor_mask_set");

  /* mode */
  srna.add_enum("mode")
      .sdna("mode")
      .items(rna_enum_clip_editor_mode_items)
      .label("Mode")
      .description("Editing context being displayed")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_SPACE | ND_SPACE_CLIP, "rna_SpaceClipEditor_clip_mode_update");

  /* view */
  srna.add_enum("view")
      .sdna("view")
      .items(view_items)
      .label("View")
      .description("Type of the clip editor view")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_SPACE | ND_SPACE_CLIP, "rna_SpaceClipEditor_view_type_update");

  /* show pattern */
  srna.add_bool("show_marker_pattern")
      .label("Show Marker Pattern")
      .description("Show pattern boundbox for markers")
      .sdna("flag", SC_SHOW_MARKER_PATTERN)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show search */
  srna.add_bool("show_marker_search")
      .label("Show Marker Search")
      .description("Show search boundbox for markers")
      .sdna("flag", SC_SHOW_MARKER_SEARCH)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* lock to selection */
  srna.add_bool("lock_selection")
      .label("Lock to Selection")
      .description("Lock viewport to selected markers during playback")
      .sdna("flag", SC_LOCK_SELECTION)
      .update(NC_SPACE | ND_SPACE_CLIP, "rna_SpaceClipEditor_lock_selection_update");

  /* lock to time cursor */
  srna.add_bool("lock_time_cursor")
      .label("Lock to Time Cursor")
      .description("Lock curves view to time cursor during playback and tracking")
      .sdna("flag", SC_LOCK_TIMECURSOR)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show markers paths */
  srna.add_bool("show_track_path")
      .sdna("flag", SC_SHOW_TRACK_PATH)
      .label("Show Track Path")
      .description("Show path of how track moves")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* path length */
  srna.add_int("path_length")
      .sdna("path_length")
      .range(0, INT_MAX)
      .label("Path Length")
      .description("Length of displaying path, in frames")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show tiny markers */
  srna.add_bool("show_tiny_markers")
      .label("Show Tiny Markers")
      .description("Show markers in a more compact manner")
      .sdna("flag", SC_SHOW_TINY_MARKER)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show bundles */
  srna.add_bool("show_bundles")
      .label("Show Bundles")
      .description("Show projection of 3D markers into footage")
      .sdna("flag", SC_SHOW_BUNDLES)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* mute footage */
  srna.add_bool("use_mute_footage")
      .label("Mute Footage")
      .description("Mute footage and show black background instead")
      .sdna("flag", SC_MUTE_FOOTAGE)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* hide disabled */
  srna.add_bool("show_disabled")
      .label("Show Disabled")
      .description("Show disabled tracks from the footage")
      .sdna_negative("flag", SC_HIDE_DISABLED)
      .update(NC_SPACE | ND_SPACE_CLIP);

  srna.add_bool("show_metadata")
      .sdna("flag", SC_SHOW_METADATA)
      .label("Show Metadata")
      .description("Show metadata of clip")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* scopes */
  srna.add_pointer("scopes")
      .never_null()
      .sdna("scopes")
      .struct_type("MovieClipScopes")
      .label("Scopes")
      .description("Scopes to visualize movie clip statistics");

  /* show names */
  srna.add_bool("show_names")
      .sdna("flag", SC_SHOW_NAMES)
      .label("Show Names")
      .description("Show track names and status")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show grid */
  srna.add_bool("show_grid")
      .sdna("flag", SC_SHOW_GRID)
      .label("Show Grid")
      .description("Show grid showing lens distortion")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show stable */
  srna.add_bool("show_stable")
      .sdna("flag", SC_SHOW_STABLE)
      .label("Show Stable")
      .description("Show stable footage in editor (if stabilization is enabled)")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* manual calibration */
  srna.add_bool("use_manual_calibration")
      .sdna("flag", SC_MANUAL_CALIBRATION)
      .label("Manual Calibration")
      .description("Use manual calibration helpers")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show annotation */
  srna.add_bool("show_annotation")
      .sdna("flag", SC_SHOW_ANNOTATION)
      .label("Show Annotation")
      .description("Show annotations for this view")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show filters */
  srna.add_bool("show_filters")
      .sdna("flag", SC_SHOW_FILTERS)
      .label("Show Filters")
      .description("Show filters for graph editor")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show graph_frames */
  srna.add_bool("show_graph_frames")
      .sdna("flag", SC_SHOW_GRAPH_FRAMES)
      .label("Show Frames")
      .description("Show curve for per-frame average error (camera motion should be solved first)")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show graph tracks motion */
  srna.add_bool("show_graph_tracks_motion")
      .sdna("flag", SC_SHOW_GRAPH_TRACKS_MOTION)
      .label("Show Tracks Motion")
      .description("Display speed curves for the selected tracks")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show graph tracks motion */
  srna.add_bool("show_graph_tracks_error")
      .sdna("flag", SC_SHOW_GRAPH_TRACKS_ERROR)
      .label("Show Tracks Error")
      .description("Display the reprojection error curve for selected tracks")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show_only_selected */
  srna.add_bool("show_graph_only_selected")
      .sdna("flag", SC_SHOW_GRAPH_SEL_ONLY)
      .label("Only Show Selected")
      .description("Only include channels relating to selected objects and data")
      .icon(ICON_RESTRICT_SELECT_OFF)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show_hidden */
  srna.add_bool("show_graph_hidden")
      .sdna("flag", SC_SHOW_GRAPH_HIDDEN)
      .label("Display Hidden")
      .description("Include channels from objects/bone that are not visible")
      .icon(ICON_GHOST_ENABLED)
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* ** channels ** */

  /* show_red_channel */
  srna.add_bool("show_red_channel")
      .sdna_negative("postproc_flag", int(MovieClipPostprocFlag::DisableRed))
      .label("Show Red Channel")
      .description("Show red channel in the frame")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show_green_channel */
  srna.add_bool("show_green_channel")
      .sdna_negative("postproc_flag", int(MovieClipPostprocFlag::DisableGreen))
      .label("Show Green Channel")
      .description("Show green channel in the frame")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* show_blue_channel */
  srna.add_bool("show_blue_channel")
      .sdna_negative("postproc_flag", int(MovieClipPostprocFlag::DisableBlue))
      .label("Show Blue Channel")
      .description("Show blue channel in the frame")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* preview_grayscale */
  srna.add_bool("use_grayscale_preview")
      .sdna("postproc_flag", int(MovieClipPostprocFlag::PreviewGray))
      .label("Grayscale")
      .description("Display frame in grayscale mode")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* timeline */
  srna.add_bool("show_seconds")
      .sdna("flag", SC_SHOW_SECONDS)
      .label("Use Timecode")
      .description("Show timing as a timecode instead of frames")
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* grease pencil source */
  srna.add_enum("annotation_source")
      .sdna("gpencil_src")
      .items(annotation_source_items)
      .label("Annotation Source")
      .description("Where the annotation comes from")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update(NC_MOVIECLIP | ND_DISPLAY);

  /* transform */
  srna.add_float_array("cursor_location", 2, PROP_XYZ)
      .sdna("cursor")
      .label("2D Cursor Location")
      .description("2D cursor location for this view")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* pivot point */
  srna.add_enum("pivot_point")
      .sdna("around")
      .items(pivot_items)
      .label("Pivot Point")
      .description("Pivot center for rotation/scaling")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* Gizmo Toggles. */
  srna.add_bool("show_gizmo")
      .sdna_negative("gizmo_flag", SCLIP_GIZMO_HIDE)
      .label("Show Gizmo")
      .description("Show gizmos of all types")
      .update(NC_SPACE | ND_SPACE_CLIP);

  srna.add_bool("show_gizmo_navigate")
      .sdna_negative("gizmo_flag", SCLIP_GIZMO_HIDE_NAVIGATE)
      .label("Navigate Gizmo")
      .description("Viewport navigation gizmo")
      .update(NC_SPACE | ND_SPACE_CLIP);

  /* Zoom. */
  srna.add_float("zoom_percentage", PROP_PERCENTAGE)
      .funcs("rna_SpaceClipEditor_zoom_percentage_get", "rna_SpaceClipEditor_zoom_percentage_set")
      .default_value(100.0)
      .range(.4f, 80000)
      .soft_range(25, 400)
      .step(100)
      .precision(0)
      .label("Zoom")
      .description("Zoom percentage");

  /* Overlays */
  srna.add_pointer("overlay")
      .never_null()
      .struct_type("SpaceClipOverlay")
      .funcs("rna_SpaceClip_overlay_get")
      .label("Overlay Settings")
      .description("Settings for display of overlays in the Movie Clip editor");

  rna_def_space_clip_overlay(brna);
}

static void rna_def_spreadsheet_column_id(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetColumnID");
  srna.sdna("SpreadsheetColumnID")
      .label("Spreadsheet Column ID")
      .description("Data used to identify a spreadsheet column");

  srna.add_string("name").label("Column Name").update(NC_SPACE | ND_SPACE_SPREADSHEET);
}

static void rna_def_spreadsheet_column(BlenderRNA *brna)
{
  static const EnumPropertyItem data_type_items[] = {
      {SPREADSHEET_VALUE_TYPE_INT32, "INT32", ICON_NONE, "Integer", ""},
      {SPREADSHEET_VALUE_TYPE_FLOAT, "FLOAT", ICON_NONE, "Float", ""},
      {SPREADSHEET_VALUE_TYPE_BOOL, "BOOLEAN", ICON_NONE, "Boolean", ""},
      {SPREADSHEET_VALUE_TYPE_INSTANCES, "INSTANCES", ICON_NONE, "Instances", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetColumn");
  srna.sdna("SpreadsheetColumn")
      .label("Spreadsheet Column")
      .description("Persistent data associated with a spreadsheet column");

  srna.add_enum("data_type")
      .sdna("data_type")
      .items(data_type_items)
      .label("Data Type")
      .description("The data type of the corresponding column visible in the spreadsheet")
      .editable(false)
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  rna_def_spreadsheet_column_id(brna);

  srna.add_pointer("id")
      .struct_type("SpreadsheetColumnID")
      .label("ID")
      .description("Data used to identify the corresponding data from the data source");
}

static void rna_def_spreadsheet_table_id(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetTableID");
  srna.label("Spreadsheet Table ID")
      .description("Data used to identify a spreadsheet table")
      .refine_func("rna_SpreadsheetTableID_refine");

  srna.add_enum("type")
      .items(spreadsheet_table_id_type_items)
      .editable(false)
      .label("Type")
      .description("The type of the table identifier");
}

static void rna_def_spreadsheet_table_id_geometry(BlenderRNA *brna)
{
  /* The properties below are read-only, because they are used as key for a table. */
  rna::StructBuilder srna = rna::add_struct(
      brna, "SpreadsheetTableIDGeometry", "SpreadsheetTableID");

  srna.add_enum("object_eval_state")
      .editable(false)
      .items(spreadsheet_object_eval_state_items)
      .label("Object Evaluation State");

  srna.add_enum("geometry_component_type")
      .editable(false)
      .items(rna_enum_geometry_component_type_items)
      .label("Geometry Component")
      .description("Part of the geometry to display data from");

  srna.add_enum("attribute_domain")
      .editable(false)
      .items(rna_enum_attribute_domain_items)
      .label("Attribute Domain")
      .description("Attribute domain to display");

  srna.add_enum("geometry_item_type")
      .editable(false)
      .items(rna_enum_geometry_item_type_items)
      .label("Geometry Item Type")
      .description("Item Type");

  srna.add_pointer("viewer_path")
      .never_null()
      .label("Viewer Path")
      .description("Path to the data that is displayed");

  srna.add_int("layer_index")
      .editable(false)
      .label("Layer Index")
      .description("Index of the Grease Pencil layer");
}

static void rna_def_spreadsheet_table(BlenderRNA *brna)
{
  rna_def_spreadsheet_table_id(brna);
  rna_def_spreadsheet_table_id_geometry(brna);
  rna_def_spreadsheet_column(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetTable");
  srna.label("Spreadsheet Table").description("Persistent data associated with a table");

  srna.add_pointer("id")
      .struct_type("SpreadsheetTableID")
      .label("ID")
      .description("Data used to identify the table");

  srna.add_collection("columns")
      .struct_type("SpreadsheetColumn")
      .funcs("rna_iterator_SpreadsheetTable_columns_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get",
             "rna_iterator_SpreadsheetTable_columns_length")
      .label("Columns")
      .description("Columns within the table");
}

static void rna_def_spreadsheet_tables(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetTables");
  srna.sdna("SpaceSpreadsheet")
      .label("Spreadsheet Tables")
      .description("Active table and persisted state of previously displayed tables");

  srna.add_pointer("active")
      .struct_type("SpreadsheetTable")
      .funcs("rna_SpreadsheetTables_active_get")
      .label("Active Table");
}

static void rna_def_spreadsheet_row_filter(BlenderRNA *brna)
{
  static const EnumPropertyItem rule_operation_items[] = {
      {SPREADSHEET_ROW_FILTER_EQUAL, "EQUAL", ICON_NONE, "Equal To", ""},
      {SPREADSHEET_ROW_FILTER_GREATER, "GREATER", ICON_NONE, "Greater Than", ""},
      {SPREADSHEET_ROW_FILTER_LESS, "LESS", ICON_NONE, "Less Than", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SpreadsheetRowFilter");
  srna.sdna("SpreadsheetRowFilter").label("Spreadsheet Row Filter");

  srna.add_bool("enabled")
      .sdna("flag", SPREADSHEET_ROW_FILTER_ENABLED)
      .label("Enabled")
      .icon(ICON_CHECKBOX_DEHLT, 1)
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_bool("show_expanded")
      .sdna("flag", SPREADSHEET_ROW_FILTER_UI_EXPAND)
      .label("Show Expanded")
      .icon(ICON_RIGHTARROW, 1)
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_string("column_name").label("Column Name").update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_enum("operation")
      .items(rule_operation_items)
      .label("Operation")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float("value_float").label("Float Value").update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float_array("value_float2", 2)
      .label("2D Vector Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float_array("value_float3", 3)
      .label("Vector Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float_array("value_float4", 4)
      .label("4D Vector Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float_array("value_color", 4)
      .label("Color Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_string("value_string").label("Text Value").update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_float("threshold")
      .label("Threshold")
      .description("How close float values need to be to be equal")
      .range(0.0, FLT_MAX)
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_int("value_int")
      .sdna("value_int")
      .label("Integer Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_int("value_int8")
      .sdna("value_int")
      .range(-128, 127)
      .label("8-Bit Integer Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_int_array("value_int2", 2)
      .label("2D Vector Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_int_array("value_int3", 3)
      .label("3D Vector Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_bool("value_boolean")
      .sdna("flag", SPREADSHEET_ROW_FILTER_BOOL_VALUE)
      .label("Boolean Value")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);
}

static const EnumPropertyItem viewer_path_elem_type_items[] = {
    {VIEWER_PATH_ELEM_TYPE_ID, "ID", ICON_NONE, "ID", ""},
    {VIEWER_PATH_ELEM_TYPE_MODIFIER, "MODIFIER", ICON_NONE, "Modifier", ""},
    {VIEWER_PATH_ELEM_TYPE_GROUP_NODE, "GROUP_NODE", ICON_NONE, "Group Node", ""},
    {VIEWER_PATH_ELEM_TYPE_SIMULATION_ZONE, "SIMULATION_ZONE", ICON_NONE, "Simulation Zone", ""},
    {VIEWER_PATH_ELEM_TYPE_VIEWER_NODE, "VIEWER_NODE", ICON_NONE, "Viewer Node", ""},
    {VIEWER_PATH_ELEM_TYPE_REPEAT_ZONE, "REPEAT_ZONE", ICON_NONE, "Repeat", ""},
    {VIEWER_PATH_ELEM_TYPE_FOREACH_GEOMETRY_ELEMENT_ZONE,
     "FOREACH_GEOMETRY_ELEMENT_ZONE",
     ICON_NONE,
     "For Each Geometry Element",
     ""},
    {VIEWER_PATH_ELEM_TYPE_EVALUATE_CLOSURE, "EVALUATE_CLOSURE", ICON_NONE, "EvaluateClosure", ""},
};

static void rna_def_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ViewerPathElem");
  srna.label("Viewer Path Element")
      .description("Element of a viewer path")
      .refine_func("rna_viewer_path_elem_refine");

  srna.add_enum("type")
      .items(viewer_path_elem_type_items)
      .label("Type")
      .description("Type of the path element")
      .editable(false);

  srna.add_string("ui_name")
      .label("UI Name")
      .description("Name that can be displayed in the UI for this element")
      .editable(false);
}

static void rna_def_id_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "IDViewerPathElem", "ViewerPathElem");

  srna.add_pointer("id").label("ID");
}

static void rna_def_modifier_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ModifierViewerPathElem", "ViewerPathElem");

  srna.add_int("modifier_uid")
      .label("Modifier UID")
      .description("The persistent UID of the modifier");
}

static void rna_def_group_node_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GroupNodeViewerPathElem", "ViewerPathElem");

  srna.add_int("node_id").label("Node ID");
}

static void rna_def_simulation_zone_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "SimulationZoneViewerPathElem", "ViewerPathElem");

  srna.add_int("sim_output_node_id").label("Simulation Output Node ID");
}

static void rna_def_repeat_zone_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RepeatZoneViewerPathElem", "ViewerPathElem");

  srna.add_int("repeat_output_node_id").label("Repeat Output Node ID");
}

static void rna_def_foreach_geometry_element_zone_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "ForeachGeometryElementZoneViewerPathElem", "ViewerPathElem");

  srna.add_int("zone_output_node_id").label("Zone Output Node ID");
}

static void rna_def_evaluate_closure_node_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "EvaluateClosureNodeViewerPathElem", "ViewerPathElem");

  srna.add_int("evaluate_node_id").label("Evaluate Node ID");

  srna.add_int("source_output_node_id").label("Closure Node ID");

  srna.add_pointer("source_node_tree").label("Source Tree");
}

static void rna_def_viewer_node_viewer_path_elem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ViewerNodeViewerPathElem", "ViewerPathElem");

  srna.add_int("node_id").label("Node ID");
}

static void rna_def_viewer_path(BlenderRNA *brna)
{
  rna_def_viewer_path_elem(brna);
  rna_def_id_viewer_path_elem(brna);
  rna_def_modifier_viewer_path_elem(brna);
  rna_def_group_node_viewer_path_elem(brna);
  rna_def_simulation_zone_viewer_path_elem(brna);
  rna_def_repeat_zone_viewer_path_elem(brna);
  rna_def_foreach_geometry_element_zone_viewer_path_elem(brna);
  rna_def_evaluate_closure_node_viewer_path_elem(brna);
  rna_def_viewer_node_viewer_path_elem(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ViewerPath");
  srna.label("Viewer Path").description("Path to data that is viewed");

  srna.add_collection("path")
      .struct_type("ViewerPathElem")
      .label("Viewer Path")
      .description(nullptr);
}

static void rna_def_space_spreadsheet(BlenderRNA *brna)
{
  rna_def_spreadsheet_table(brna);
  rna_def_spreadsheet_tables(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "SpaceSpreadsheet", "Space");
  srna.label("Space Spreadsheet").description("Spreadsheet space data");

  rna_def_space_generic_show_region_toggles(srna,
                                            (1 << RGN_TYPE_TOOLS) | (1 << RGN_TYPE_UI) |
                                                (1 << RGN_TYPE_CHANNELS) | (1 << RGN_TYPE_FOOTER));

  srna.add_bool("is_pinned")
      .sdna("flag", SPREADSHEET_FLAG_PINNED)
      .label("Is Pinned")
      .description("Context path is pinned")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_bool("show_internal_attributes")
      .sdna("flag", SPREADSHEET_FLAG_SHOW_INTERNAL_ATTRIBUTES)
      .label("Show Internal Attributes")
      .description(
          "Display attributes with names starting with a period that are meant for internal use")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_bool("use_filter")
      .sdna("filter_flag", SPREADSHEET_FILTER_ENABLE)
      .label("Use Filter")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_pointer("viewer_path")
      .never_null()
      .sdna("geometry_id.viewer_path")
      .label("Viewer Path")
      .description("Path to the data that is displayed in the spreadsheet");

  srna.add_bool("show_only_selected")
      .sdna("filter_flag", SPREADSHEET_FILTER_SELECTED_ONLY)
      .label("Show Only Selected")
      .description("Only include rows that correspond to selected elements")
      .icon(ICON_RESTRICT_SELECT_OFF)
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_enum("geometry_item_type")
      .sdna("geometry_id.geometry_item_type")
      .items(rna_enum_geometry_item_type_items)
      .label("Geometry Item Type")
      .description("Item Type")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_enum("geometry_component_type")
      .sdna("geometry_id.geometry_component_type")
      .items(rna_enum_geometry_component_type_items)
      .label("Geometry Component")
      .description("Part of the geometry to display data from")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET,
              "rna_SpaceSpreadsheet_geometry_component_type_update");

  srna.add_enum("attribute_domain")
      .sdna("geometry_id.attribute_domain")
      .items(rna_enum_attribute_domain_items)
      .funcs(nullptr, nullptr, "rna_SpaceSpreadsheet_attribute_domain_itemf")
      .label("Attribute Domain")
      .description("Attribute domain to display")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_enum("object_eval_state")
      .sdna("geometry_id.object_eval_state")
      .items(spreadsheet_object_eval_state_items)
      .label("Object Evaluation State")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);

  srna.add_collection("tables")
      .struct_type("SpreadsheetTable")
      .srna("SpreadsheetTables")
      .funcs("rna_iterator_SpaceSpreadsheet_tables_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_dereference_get",
             "rna_iterator_SpaceSpreadsheet_tables_length")
      .label("Tables")
      .description("Persistent data for the tables shown in this spreadsheet editor");

  rna_def_spreadsheet_row_filter(brna);

  srna.add_collection("row_filters")
      .sdna("row_filters")
      .struct_type("SpreadsheetRowFilter")
      .label("Row Filters")
      .description("Filters to remove rows from the displayed data")
      .update(NC_SPACE | ND_SPACE_SPREADSHEET);
}

static void rna_def_space_project(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SpaceProject", "Space");
  srna.sdna("SpaceProject").label("Space Project").description("Project space data");

  rna_def_space_generic_show_region_toggles(srna, 1 << RGN_TYPE_UI);

  srna.add_enum("active_section")
      .items(rna_enum_region_panel_category_items)
      .funcs("rna_SpaceProject_active_section_get",
             "rna_SpaceProject_active_section_set",
             "rna_SpaceProject_active_section_itemf")
      .label("Active Section")
      .description("Choose the category of options to display");
}

void RNA_def_space(BlenderRNA *brna)
{
  rna_def_space(brna);
  rna_def_viewer_path(brna);
  rna_def_space_image(brna);
  rna_def_space_sequencer(brna);
  rna_def_space_text(brna);
  rna_def_fileselect_entry(brna);
  rna_def_fileselect_params(brna);
  rna_def_fileselect_asset_params(brna);
  rna_def_fileselect_idfilter(brna);
  rna_def_fileselect_asset_idfilter(brna);
  rna_def_filemenu_entry(brna);
  rna_def_space_filebrowser(brna);
  rna_def_space_outliner(brna);
  rna_def_space_view3d(brna);
  rna_def_space_properties(brna);
  rna_def_space_dopesheet(brna);
  rna_def_space_graph(brna);
  rna_def_space_nla(brna);
  rna_def_space_console(brna);
  rna_def_console_line(brna);
  rna_def_space_info(brna);
  rna_def_space_userpref(brna);
  rna_def_node_tree_path(brna);
  rna_def_space_node(brna);
  rna_def_space_clip(brna);
  rna_def_space_spreadsheet(brna);
  rna_def_space_project(brna);
}

}  // namespace blender

#endif
