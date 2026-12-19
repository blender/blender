/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <algorithm>
#include <cstdlib>

#include "DNA_curve_types.h"
#include "DNA_layer_types.h"
#include "DNA_scene_types.h"
#include "DNA_userdef_types.h"
#include "DNA_view3d_types.h"

#include "IMB_colormanagement.hh"

#include "MOV_enums.hh"

#include "BLI_math_rotation_c.hh"
#include "BLI_string_utf8_symbols.hh"

#include "BLT_translation.hh"

#include "BKE_image_render.hh"
#include "BKE_paint.hh"

#include "ED_object.hh"
#include "ED_sequencer.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

/* Include for Bake Options */
#include "RE_pipeline.h"

#include "WM_api.hh"
#include "WM_types.hh"

#include "BLI_threads.hh"

namespace blender {

static const EnumPropertyItem rna_enum_exr_codec_items_data[] = {
    {R_IMF_EXR_CODEC_NONE, "NONE", 0, "None", "No compression"},
    {R_IMF_EXR_CODEC_ZIP, "ZIP", 0, "ZIP", "Lossless zip compression of 16 row image blocks"},
    {R_IMF_EXR_CODEC_PIZ,
     "PIZ",
     0,
     "PIZ",
     "Lossless wavelet compression, effective for noisy/grainy images"},
    {R_IMF_EXR_CODEC_DWAA,
     "DWAA",
     0,
     "DWAA (lossy)",
     "JPEG-like lossy compression on 32 row image blocks"},
    {R_IMF_EXR_CODEC_DWAB,
     "DWAB",
     0,
     "DWAB (lossy)",
     "JPEG-like lossy compression on 256 row image blocks"},
    {R_IMF_EXR_CODEC_HTJ2K,
     "HTJ2K",
     0,
     "HTJ2K",
     "Lossless compression based on high throughput JPEG 2000 encoding. It produces smaller "
     "files, but it is new and not widely supported by other software yet."},
    {R_IMF_EXR_CODEC_ZIPS,
     "ZIPS",
     0,
     "ZIPS",
     "Lossless zip compression, each image row compressed separately"},
    {R_IMF_EXR_CODEC_RLE, "RLE", 0, "RLE", "Lossless run length encoding compression"},
    {R_IMF_EXR_CODEC_PXR24,
     "PXR24",
     0,
     "Pxr24 (lossy)",
     "Lossy compression for 32 bit float images (stores 24 bits of each float)"},
    {R_IMF_EXR_CODEC_B44,
     "B44",
     0,
     "B44 (lossy)",
     "Lossy compression for 16 bit float images, at fixed 2.3:1 ratio"},
    {R_IMF_EXR_CODEC_B44A,
     "B44A",
     0,
     "B44A (lossy)",
     "Lossy compression for 16 bit float images, at fixed 2.3:1 ratio"},
};

const Span<EnumPropertyItem> rna_enum_exr_codec_items = rna_enum_exr_codec_items_data;

static const EnumPropertyItem rna_enum_snap_source_items_data[] = {
    {SCE_SNAP_SOURCE_CLOSEST, "CLOSEST", 0, "Closest", "Snap closest point onto target"},
    {SCE_SNAP_SOURCE_CENTER, "CENTER", 0, "Center", "Snap transformation center onto target"},
    {SCE_SNAP_SOURCE_MEDIAN, "MEDIAN", 0, "Median", "Snap median onto target"},
    {SCE_SNAP_SOURCE_ACTIVE, "ACTIVE", 0, "Active", "Snap active onto target"},
};

const Span<EnumPropertyItem> rna_enum_snap_source_items = rna_enum_snap_source_items_data;

static const EnumPropertyItem rna_enum_proportional_falloff_items_data[] = {
    {PROP_SMOOTH, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", "Smooth falloff"},
    {PROP_SPHERE, "SPHERE", ICON_SPHERECURVE, "Sphere", "Spherical falloff"},
    {PROP_ROOT, "ROOT", ICON_ROOTCURVE, "Root", "Root falloff"},
    {PROP_INVSQUARE,
     "INVERSE_SQUARE",
     ICON_INVERSESQUARECURVE,
     "Inverse Square",
     "Inverse Square falloff"},
    {PROP_SHARP, "SHARP", ICON_SHARPCURVE, "Sharp", "Sharp falloff"},
    {PROP_LIN, "LINEAR", ICON_LINCURVE, "Linear", "Linear falloff"},
    {PROP_CONST, "CONSTANT", ICON_NOCURVE, "Constant", "Constant falloff"},
    {PROP_RANDOM, "RANDOM", ICON_RNDCURVE, "Random", "Random falloff"},
};

const Span<EnumPropertyItem> rna_enum_proportional_falloff_items =
    rna_enum_proportional_falloff_items_data;

/* subset of the enum - only curves, missing random and const */
static const EnumPropertyItem rna_enum_proportional_falloff_curve_only_items_data[] = {
    {PROP_SMOOTH, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", "Smooth falloff"},
    {PROP_SPHERE, "SPHERE", ICON_SPHERECURVE, "Sphere", "Spherical falloff"},
    {PROP_ROOT, "ROOT", ICON_ROOTCURVE, "Root", "Root falloff"},
    {PROP_INVSQUARE,
     "INVERSE_SQUARE",
     ICON_INVERSESQUARECURVE,
     "Inverse Square",
     "Inverse Square falloff"},
    {PROP_SHARP, "SHARP", ICON_SHARPCURVE, "Sharp", "Sharp falloff"},
    {PROP_LIN, "LINEAR", ICON_LINCURVE, "Linear", "Linear falloff"},
};
const Span<EnumPropertyItem> rna_enum_proportional_falloff_curve_only_items =
    rna_enum_proportional_falloff_curve_only_items_data;

/* Keep for operators, not used here. */

static const EnumPropertyItem rna_enum_mesh_select_mode_items_data[] = {
    {SCE_SELECT_VERTEX, "VERT", ICON_VERTEXSEL, "Vertex", "Vertex selection mode"},
    {SCE_SELECT_EDGE, "EDGE", ICON_EDGESEL, "Edge", "Edge selection mode"},
    {SCE_SELECT_FACE, "FACE", ICON_FACESEL, "Face", "Face selection mode"},
};

const Span<EnumPropertyItem> rna_enum_mesh_select_mode_items =
    rna_enum_mesh_select_mode_items_data;

static const EnumPropertyItem rna_enum_mesh_select_mode_uv_items_data[] = {
    {UV_SELECT_VERT, "VERTEX", ICON_UV_VERTEXSEL, "Vertex", "Vertex selection mode"},
    {UV_SELECT_EDGE, "EDGE", ICON_UV_EDGESEL, "Edge", "Edge selection mode"},
    {UV_SELECT_FACE, "FACE", ICON_UV_FACESEL, "Face", "Face selection mode"},
};

const Span<EnumPropertyItem> rna_enum_mesh_select_mode_uv_items =
    rna_enum_mesh_select_mode_uv_items_data;

/* clang-format off */
#define RNA_SNAP_ELEMENTS_BASE \
  {SCE_SNAP_TO_INCREMENT, "INCREMENT", ICON_SNAP_INCREMENT, "Increment", "Snap to increments"}, \
  {SCE_SNAP_TO_GRID, "GRID", ICON_SNAP_GRID, "Grid", "Snap to grid"}, \
  {SCE_SNAP_TO_ORIGIN, "ORIGIN", ICON_OBJECT_ORIGIN, "Origin", "Snap to origins"}, \
  {SCE_SNAP_TO_VERTEX, "VERTEX", ICON_SNAP_VERTEX, "Vertex", "Snap to vertices"}, \
  {SCE_SNAP_TO_EDGE, "EDGE", ICON_SNAP_EDGE, "Edge", "Snap to edges"}, \
  {SCE_SNAP_TO_FACE, "FACE", ICON_SNAP_FACE, "Face", "Snap by projecting onto faces"}, \
  {SCE_SNAP_TO_VOLUME, "VOLUME", ICON_SNAP_VOLUME, "Volume", "Snap to volume"}, \
  {SCE_SNAP_TO_EDGE_MIDPOINT, "EDGE_MIDPOINT", ICON_SNAP_MIDPOINT, "Edge Center", "Snap to the middle of edges"}, \
  {SCE_SNAP_TO_EDGE_PERPENDICULAR, "EDGE_PERPENDICULAR", ICON_SNAP_PERPENDICULAR, "Edge Perpendicular", "Snap to the nearest point on an edge"}, \
  {SCE_SNAP_TO_FACE_MIDPOINT, "FACE_MIDPOINT", ICON_SNAP_FACE_CENTER,"Face Center","Snap to the middle of faces"}
/* clang-format on */

static const EnumPropertyItem rna_enum_snap_element_items_data[] = {
    RNA_SNAP_ELEMENTS_BASE,
    {SCE_SNAP_INDIVIDUAL_PROJECT,
     "FACE_PROJECT",
     ICON_SNAP_FACE,
     "Face Project",
     "Snap by projecting onto faces"},
    {SCE_SNAP_INDIVIDUAL_NEAREST,
     "FACE_NEAREST",
     ICON_SNAP_FACE_NEAREST,
     "Face Nearest",
     "Snap to nearest point on faces"},
};

const Span<EnumPropertyItem> rna_enum_snap_element_items = rna_enum_snap_element_items_data;

static const EnumPropertyItem rna_enum_snap_element_base_items[] = {
    RNA_SNAP_ELEMENTS_BASE,
};

#ifndef RNA_RUNTIME
/* Last two snap elements from #rna_enum_snap_element_items. */
static const Span<EnumPropertyItem> rna_enum_snap_element_individual_items =
    Span<EnumPropertyItem>(rna_enum_snap_element_items_data).take_back(2);
#endif

static const EnumPropertyItem rna_enum_snap_animation_element_items_data[] = {
    {SCE_SNAP_TO_FRAME, "FRAME", 0, "Frame", "Snap to frame"},
    {SCE_SNAP_TO_SECOND, "SECOND", 0, "Second", "Snap to seconds"},
    {SCE_SNAP_TO_MARKERS, "MARKER", 0, "Nearest Marker", "Snap to nearest marker"},
};

const Span<EnumPropertyItem> rna_enum_snap_animation_element_items =
    rna_enum_snap_animation_element_items_data;

#ifndef RNA_RUNTIME
static const EnumPropertyItem snap_uv_element_items[] = {
    {SCE_SNAP_TO_INCREMENT,
     "INCREMENT",
     ICON_SNAP_INCREMENT,
     "Increment",
     "Snap to increments of grid"},
    {SCE_SNAP_TO_GRID, "GRID", ICON_SNAP_GRID, "Grid", "Snap to grid"},
    {SCE_SNAP_TO_VERTEX, "VERTEX", ICON_SNAP_VERTEX, "Vertex", "Snap to vertices"},
};

const EnumPropertyItem rna_enum_snap_playhead_element_items[] = {
    {SCE_SNAP_TO_FRAME, "FRAME", 0, "Frames", "Snap to frame increments"},
    {SCE_SNAP_TO_SECOND, "SECOND", 0, "Seconds", "Snap to second increments"},
    {SCE_SNAP_TO_MARKERS, "MARKER", 0, "Markers", "Snap to markers"},
    {SCE_SNAP_TO_KEYS, "KEY", 0, "Keyframes", "Snap to keyframes"},
    {SCE_SNAP_TO_STRIPS, "Strip", 0, "Strips", "Snap to Strips"},
};

static const EnumPropertyItem rna_enum_scene_display_aa_methods[] = {
    {SCE_DISPLAY_AA_OFF,
     "OFF",
     0,
     "No Anti-Aliasing",
     "Scene will be rendering without any anti-aliasing"},
    {SCE_DISPLAY_AA_FXAA,
     "FXAA",
     0,
     "Single Pass Anti-Aliasing",
     "Scene will be rendered using a single pass anti-aliasing method (FXAA)"},
    {SCE_DISPLAY_AA_SAMPLES_5,
     "5",
     0,
     "5 Samples",
     "Scene will be rendered using 5 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_8,
     "8",
     0,
     "8 Samples",
     "Scene will be rendered using 8 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_11,
     "11",
     0,
     "11 Samples",
     "Scene will be rendered using 11 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_16,
     "16",
     0,
     "16 Samples",
     "Scene will be rendered using 16 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_32,
     "32",
     0,
     "32 Samples",
     "Scene will be rendered using 32 anti-aliasing samples"},
};
#endif

static const EnumPropertyItem rna_enum_curve_fit_method_items_data[] = {
    {CURVE_PAINT_FIT_METHOD_REFIT,
     "REFIT",
     0,
     "Refit",
     "Incrementally refit the curve (high quality)"},
    {CURVE_PAINT_FIT_METHOD_SPLIT,
     "SPLIT",
     0,
     "Split",
     "Split the curve until the tolerance is met (fast)"},
};

const Span<EnumPropertyItem> rna_enum_curve_fit_method_items =
    rna_enum_curve_fit_method_items_data;

#define MEDIA_TYPE_ENUM_IMAGE {MEDIA_TYPE_IMAGE, "IMAGE", ICON_NONE, "Image", ""}
#define MEDIA_TYPE_ENUM_MULTI_LAYER_IMAGE \
  {MEDIA_TYPE_MULTI_LAYER_IMAGE, "MULTI_LAYER_IMAGE", ICON_NONE, "Multi-Layer EXR", ""}
#define MEDIA_TYPE_ENUM_VIDEO {MEDIA_TYPE_VIDEO, "VIDEO", ICON_NONE, "Video", ""}

static const EnumPropertyItem rna_enum_media_type_all_items[] = {
    MEDIA_TYPE_ENUM_IMAGE,
    MEDIA_TYPE_ENUM_MULTI_LAYER_IMAGE,
    MEDIA_TYPE_ENUM_VIDEO,
};

#ifdef RNA_RUNTIME
static const EnumPropertyItem rna_enum_media_type_image_items[] = {
    MEDIA_TYPE_ENUM_IMAGE,
    MEDIA_TYPE_ENUM_MULTI_LAYER_IMAGE,
};
#endif

/* workaround for duplicate enums,
 * have each enum line as a define then conditionally set it or not
 */

#define R_IMF_ENUM_BMP \
  {R_IMF_IMTYPE_BMP, "BMP", 0, "Bitmap (.bmp)", "Output image in bitmap format"},
#define R_IMF_ENUM_IRIS \
  {R_IMF_IMTYPE_IRIS, "IRIS", 0, "Iris (.rgb)", "Output image in SGI IRIS format"},
#define R_IMF_ENUM_PNG {R_IMF_IMTYPE_PNG, "PNG", 0, "PNG (.png)", "Output image in PNG format"},
#define R_IMF_ENUM_JPEG \
  {R_IMF_IMTYPE_JPEG90, "JPEG", 0, "JPEG (.jpg)", "Output image in JPEG format"},
#define R_IMF_ENUM_TAGA \
  {R_IMF_IMTYPE_TARGA, "TARGA", 0, "Targa (.tga)", "Output image in Targa format"},
#define R_IMF_ENUM_TAGA_RAW \
  {R_IMF_IMTYPE_RAWTGA, \
   "TARGA_RAW", \
   0, \
   "Targa Raw (.tga)", \
   "Output image in uncompressed Targa format"},

#if 0 /* UNUSED (so far) */
#  define R_IMF_ENUM_DDS \
    {R_IMF_IMTYPE_DDS, "DDS", 0, "DirectDraw Surface (.dds)", "Output image in DDS format"},
#endif

#ifdef WITH_IMAGE_OPENJPEG
#  define R_IMF_ENUM_JPEG2K \
    {R_IMF_IMTYPE_JP2, "JPEG2000", 0, "JPEG 2000 (.jp2)", "Output image in JPEG 2000 format"},
#else
#  define R_IMF_ENUM_JPEG2K
#endif

#ifdef WITH_IMAGE_CINEON
#  define R_IMF_ENUM_CINEON \
    {R_IMF_IMTYPE_CINEON, "CINEON", 0, "Cineon (.cin)", "Output image in Cineon format"},
#  define R_IMF_ENUM_DPX {R_IMF_IMTYPE_DPX, "DPX", 0, "DPX (.dpx)", "Output image in DPX format"},
#else
#  define R_IMF_ENUM_CINEON
#  define R_IMF_ENUM_DPX
#endif

#define R_IMF_ENUM_EXR_MULTILAYER \
  {R_IMF_IMTYPE_MULTILAYER, \
   "OPEN_EXR_MULTILAYER", \
   0, \
   "OpenEXR MultiLayer (.exr)", \
   "Output image in multilayer OpenEXR format"},
#define R_IMF_ENUM_EXR \
  {R_IMF_IMTYPE_OPENEXR, "OPEN_EXR", 0, "OpenEXR (.exr)", "Output image in OpenEXR format"},

#define R_IMF_ENUM_HDR \
  {R_IMF_IMTYPE_RADHDR, "HDR", 0, "Radiance HDR (.hdr)", "Output image in Radiance HDR format"},

#define R_IMF_ENUM_TIFF \
  {R_IMF_IMTYPE_TIFF, "TIFF", 0, "TIFF (.tif)", "Output image in TIFF format"},

#ifdef WITH_IMAGE_WEBP
#  define R_IMF_ENUM_WEBP \
    {R_IMF_IMTYPE_WEBP, "WEBP", 0, "WebP (.webp)", "Output image in WebP format"},
#else
#  define R_IMF_ENUM_WEBP
#endif

#define R_IMF_ENUM_AVIF \
  {R_IMF_IMTYPE_AVIF, "AVIF", 0, "AVIF (.avif)", "Output image in AVIF format"},

#ifdef WITH_FFMPEG
#  define R_IMF_ENUM_FFMPEG {R_IMF_IMTYPE_FFMPEG, "FFMPEG", ICON_FILE_MOVIE, "FFmpeg Video", ""},
#else
#  define R_IMF_ENUM_FFMPEG
#endif

#define IMAGE_TYPE_ITEMS_IMAGE \
  /* DDS save not supported yet R_IMF_ENUM_DDS */ \
  R_IMF_ENUM_AVIF \
  R_IMF_ENUM_JPEG \
  R_IMF_ENUM_EXR \
  R_IMF_ENUM_PNG \
  R_IMF_ENUM_WEBP \
  RNA_ENUM_ITEM_SEPR, \
      R_IMF_ENUM_BMP R_IMF_ENUM_CINEON R_IMF_ENUM_DPX R_IMF_ENUM_IRIS R_IMF_ENUM_JPEG2K \
          R_IMF_ENUM_HDR R_IMF_ENUM_TAGA R_IMF_ENUM_TAGA_RAW R_IMF_ENUM_TIFF

#define IMAGE_TYPE_ITEMS_MULTI_LAYER_IMAGE R_IMF_ENUM_EXR_MULTILAYER

#define IMAGE_TYPE_ITEMS_VIDEO R_IMF_ENUM_FFMPEG

#ifdef RNA_RUNTIME
static const EnumPropertyItem image_type_items[] = {IMAGE_TYPE_ITEMS_IMAGE};

static const EnumPropertyItem multi_layer_image_type_items[] = {
    IMAGE_TYPE_ITEMS_MULTI_LAYER_IMAGE};

#  ifdef WITH_FFMPEG
static const EnumPropertyItem video_image_type_items[] = {IMAGE_TYPE_ITEMS_VIDEO};
#  endif
#endif

static const EnumPropertyItem rna_enum_image_type_all_items_data[] = {
    IMAGE_TYPE_ITEMS_IMAGE IMAGE_TYPE_ITEMS_MULTI_LAYER_IMAGE IMAGE_TYPE_ITEMS_VIDEO};

const Span<EnumPropertyItem> rna_enum_image_type_all_items = rna_enum_image_type_all_items_data;

static const EnumPropertyItem rna_enum_image_color_mode_items_data[] = {
    {int(ImColorMode::BW), "BW", 0, "BW", "Images are saved with grayscale data (if supported)"},
    {int(ImColorMode::BW_A),
     "BW_A",
     0,
     "BW+A",
     "Images are saved with grayscale and alpha data (if supported)"},
    {int(ImColorMode::RGB), "RGB", 0, "RGB", "Images are saved with RGB (color) data"},
    {int(ImColorMode::RGBA),
     "RGBA",
     0,
     "RGBA",
     "Images are saved with RGB and Alpha data (if supported)"},
};

const Span<EnumPropertyItem> rna_enum_image_color_mode_items =
    rna_enum_image_color_mode_items_data;

#ifdef RNA_RUNTIME
#  define IMAGE_COLOR_MODE_BW rna_enum_image_color_mode_items[0]
#  define IMAGE_COLOR_MODE_BW_A rna_enum_image_color_mode_items[1]
#  define IMAGE_COLOR_MODE_RGB rna_enum_image_color_mode_items[2]
#  define IMAGE_COLOR_MODE_RGBA rna_enum_image_color_mode_items[3]
#endif

static const EnumPropertyItem rna_enum_image_color_depth_items_data[] = {
    /* 1 (monochrome) not used */
    {R_IMF_CHAN_DEPTH_8, "8", 0, "8", "8-bit color channels"},
    {R_IMF_CHAN_DEPTH_10, "10", 0, "10", "10-bit color channels"},
    {R_IMF_CHAN_DEPTH_12, "12", 0, "12", "12-bit color channels"},
    {R_IMF_CHAN_DEPTH_16, "16", 0, "16", "16-bit color channels"},
    /* 24 not used */
    {R_IMF_CHAN_DEPTH_32, "32", 0, "32", "32-bit color channels"},
};

const Span<EnumPropertyItem> rna_enum_image_color_depth_items =
    rna_enum_image_color_depth_items_data;

static const EnumPropertyItem rna_enum_normal_space_items_data[] = {
    {R_BAKE_SPACE_OBJECT, "OBJECT", 0, "Object", "Bake the normals in object space"},
    {R_BAKE_SPACE_TANGENT, "TANGENT", 0, "Tangent", "Bake the normals in tangent space"},
};

const Span<EnumPropertyItem> rna_enum_normal_space_items = rna_enum_normal_space_items_data;

static const EnumPropertyItem rna_enum_normal_swizzle_items_data[] = {
    {R_BAKE_POSX, "POS_X", 0, "+X", ""},
    {R_BAKE_POSY, "POS_Y", 0, "+Y", ""},
    {R_BAKE_POSZ, "POS_Z", 0, "+Z", ""},
    {R_BAKE_NEGX, "NEG_X", 0, "-X", ""},
    {R_BAKE_NEGY, "NEG_Y", 0, "-Y", ""},
    {R_BAKE_NEGZ, "NEG_Z", 0, "-Z", ""},
};

const Span<EnumPropertyItem> rna_enum_normal_swizzle_items = rna_enum_normal_swizzle_items_data;

static const EnumPropertyItem rna_enum_bake_margin_type_items_data[] = {
    {R_BAKE_ADJACENT_FACES,
     "ADJACENT_FACES",
     0,
     "Adjacent Faces",
     "Use pixels from adjacent faces across UV seams"},
    {R_BAKE_EXTEND, "EXTEND", 0, "Extend", "Extend border pixels outwards"},
};

const Span<EnumPropertyItem> rna_enum_bake_margin_type_items =
    rna_enum_bake_margin_type_items_data;

static const EnumPropertyItem rna_enum_bake_target_items_data[] = {
    {R_BAKE_TARGET_IMAGE_TEXTURES,
     "IMAGE_TEXTURES",
     0,
     "Image Textures",
     "Bake to image data-blocks associated with active image texture nodes in materials"},
    {R_BAKE_TARGET_VERTEX_COLORS,
     "VERTEX_COLORS",
     0,
     "Active Color Attribute",
     "Bake to the active color attribute on meshes"},
};

const Span<EnumPropertyItem> rna_enum_bake_target_items = rna_enum_bake_target_items_data;

static const EnumPropertyItem rna_enum_bake_save_mode_items_data[] = {
    {R_BAKE_SAVE_INTERNAL,
     "INTERNAL",
     0,
     "Internal",
     "Save the baking map in an internal image data-block"},
    {R_BAKE_SAVE_EXTERNAL, "EXTERNAL", 0, "External", "Save the baking map in an external file"},
};

const Span<EnumPropertyItem> rna_enum_bake_save_mode_items = rna_enum_bake_save_mode_items_data;

static const EnumPropertyItem rna_enum_bake_view_from_items[] = {
    {R_BAKE_VIEW_FROM_ABOVE_SURFACE,
     "ABOVE_SURFACE",
     0,
     "Above Surface",
     "Cast rays from above the surface"},
    {R_BAKE_VIEW_FROM_ACTIVE_CAMERA,
     "ACTIVE_CAMERA",
     0,
     "Active Camera",
     "Use the active camera's position to cast rays"},
};

#define R_IMF_VIEWS_ENUM_IND \
  {R_IMF_VIEWS_INDIVIDUAL, \
   "INDIVIDUAL", \
   0, \
   "Individual", \
   "Individual files for each view with the prefix as defined by the scene views"},
#define R_IMF_VIEWS_ENUM_S3D \
  {R_IMF_VIEWS_STEREO_3D, "STEREO_3D", 0, "Stereo 3D", "Single file with an encoded stereo pair"},
#define R_IMF_VIEWS_ENUM_MV \
  {R_IMF_VIEWS_MULTIVIEW, "MULTIVIEW", 0, "Multi-View", "Single file with all the views"},

static const EnumPropertyItem rna_enum_views_format_items_data[] = {
    R_IMF_VIEWS_ENUM_IND R_IMF_VIEWS_ENUM_S3D};

const Span<EnumPropertyItem> rna_enum_views_format_items = rna_enum_views_format_items_data;

static const EnumPropertyItem rna_enum_views_format_multilayer_items_data[] = {
    R_IMF_VIEWS_ENUM_IND R_IMF_VIEWS_ENUM_MV};

const Span<EnumPropertyItem> rna_enum_views_format_multilayer_items =
    rna_enum_views_format_multilayer_items_data;

static const EnumPropertyItem rna_enum_views_format_multiview_items_data[] = {
    R_IMF_VIEWS_ENUM_IND R_IMF_VIEWS_ENUM_S3D R_IMF_VIEWS_ENUM_MV};

const Span<EnumPropertyItem> rna_enum_views_format_multiview_items =
    rna_enum_views_format_multiview_items_data;

#undef R_IMF_VIEWS_ENUM_IND
#undef R_IMF_VIEWS_ENUM_S3D
#undef R_IMF_VIEWS_ENUM_MV

static const EnumPropertyItem rna_enum_stereo3d_display_items_data[] = {
    {S3D_DISPLAY_ANAGLYPH,
     "ANAGLYPH",
     0,
     "Anaglyph",
     "Render views for left and right eyes as two differently filtered colors in a single image "
     "(anaglyph glasses are required)"},
    {S3D_DISPLAY_INTERLACE,
     "INTERLACE",
     0,
     "Interlace",
     "Render views for left and right eyes interlaced in a single image (3D-ready monitor is "
     "required)"},
    {S3D_DISPLAY_PAGEFLIP,
     "TIMESEQUENTIAL",
     0,
     "Time Sequential",
     "Render alternate eyes (also known as page flip, quad buffer support in the graphic card is "
     "required)"},
    {S3D_DISPLAY_SIDEBYSIDE,
     "SIDEBYSIDE",
     0,
     "Side-by-Side",
     "Render views for left and right eyes side-by-side"},
    {S3D_DISPLAY_TOPBOTTOM,
     "TOPBOTTOM",
     0,
     "Top-Bottom",
     "Render views for left and right eyes one above another"},
};

const Span<EnumPropertyItem> rna_enum_stereo3d_display_items =
    rna_enum_stereo3d_display_items_data;

static const EnumPropertyItem rna_enum_stereo3d_anaglyph_type_items_data[] = {
    {S3D_ANAGLYPH_REDCYAN, "RED_CYAN", 0, "Red-Cyan", ""},
    {S3D_ANAGLYPH_GREENMAGENTA, "GREEN_MAGENTA", 0, "Green-Magenta", ""},
    {S3D_ANAGLYPH_YELLOWBLUE, "YELLOW_BLUE", 0, "Yellow-Blue", ""},
};

const Span<EnumPropertyItem> rna_enum_stereo3d_anaglyph_type_items =
    rna_enum_stereo3d_anaglyph_type_items_data;

static const EnumPropertyItem rna_enum_stereo3d_interlace_type_items_data[] = {
    {S3D_INTERLACE_ROW, "ROW_INTERLEAVED", 0, "Row Interleaved", ""},
    {S3D_INTERLACE_COLUMN, "COLUMN_INTERLEAVED", 0, "Column Interleaved", ""},
    {S3D_INTERLACE_CHECKERBOARD, "CHECKERBOARD_INTERLEAVED", 0, "Checkerboard Interleaved", ""},
};

const Span<EnumPropertyItem> rna_enum_stereo3d_interlace_type_items =
    rna_enum_stereo3d_interlace_type_items_data;

static const EnumPropertyItem rna_enum_bake_pass_filter_type_items_data[] = {
    {R_BAKE_PASS_FILTER_NONE, "NONE", 0, "None", ""},
    {R_BAKE_PASS_FILTER_EMIT, "EMIT", 0, "Emit", ""},
    {R_BAKE_PASS_FILTER_DIRECT, "DIRECT", 0, "Direct", ""},
    {R_BAKE_PASS_FILTER_INDIRECT, "INDIRECT", 0, "Indirect", ""},
    {R_BAKE_PASS_FILTER_COLOR, "COLOR", 0, "Color", ""},
    {R_BAKE_PASS_FILTER_DIFFUSE, "DIFFUSE", 0, "Diffuse", ""},
    {R_BAKE_PASS_FILTER_GLOSSY, "GLOSSY", 0, "Glossy", ""},
    {R_BAKE_PASS_FILTER_TRANSM, "TRANSMISSION", 0, "Transmission", ""},
};

const Span<EnumPropertyItem> rna_enum_bake_pass_filter_type_items =
    rna_enum_bake_pass_filter_type_items_data;

static const EnumPropertyItem rna_enum_view_layer_aov_type_items[] = {
    {AOV_TYPE_COLOR, "COLOR", 0, "Color", ""},
    {AOV_TYPE_VALUE, "VALUE", 0, "Value", ""},
};

static const EnumPropertyItem rna_enum_transform_pivot_full_items_data[] = {
    {V3D_AROUND_CENTER_BOUNDS,
     "BOUNDING_BOX_CENTER",
     ICON_PIVOT_BOUNDBOX,
     "Bounding Box Center",
     "Pivot around bounding box center of selected object(s)"},
    {V3D_AROUND_CURSOR, "CURSOR", ICON_PIVOT_CURSOR, "3D Cursor", "Pivot around the 3D cursor"},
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
    {V3D_AROUND_ACTIVE,
     "ACTIVE_ELEMENT",
     ICON_PIVOT_ACTIVE,
     "Active Element",
     "Pivot around active object"},
};

const Span<EnumPropertyItem> rna_enum_transform_pivot_full_items =
    rna_enum_transform_pivot_full_items_data;

/* Icons could be made a consistent set of images. */
static const EnumPropertyItem rna_enum_transform_orientation_items_data[] = {
    {V3D_ORIENT_GLOBAL,
     "GLOBAL",
     ICON_ORIENTATION_GLOBAL,
     "Global",
     "Align the transformation axes to world space"},
    {V3D_ORIENT_LOCAL,
     "LOCAL",
     ICON_ORIENTATION_LOCAL,
     "Local",
     "Align the transformation axes to the selected objects' local space"},
    {V3D_ORIENT_NORMAL,
     "NORMAL",
     ICON_ORIENTATION_NORMAL,
     "Normal",
     "Align the transformation axes to average normal of selected elements "
     "(bone Y axis for pose mode)"},
    {V3D_ORIENT_GIMBAL,
     "GIMBAL",
     ICON_ORIENTATION_GIMBAL,
     "Gimbal",
     "Align each axis to the Euler rotation axis as used for input"},
    {V3D_ORIENT_VIEW,
     "VIEW",
     ICON_ORIENTATION_VIEW,
     "View",
     "Align the transformation axes to the window"},
    {V3D_ORIENT_CURSOR,
     "CURSOR",
     ICON_ORIENTATION_CURSOR,
     "Cursor",
     "Align the transformation axes to the 3D cursor"},
    {V3D_ORIENT_PARENT,
     "PARENT",
     ICON_ORIENTATION_PARENT,
     "Parent",
     "Align the transformation axes to the object's parent space"},
    // {V3D_ORIENT_CUSTOM, "CUSTOM", 0, "Custom", "Use a custom transform orientation"},
};
const Span<EnumPropertyItem> rna_enum_transform_orientation_items =
    rna_enum_transform_orientation_items_data;

static const EnumPropertyItem plane_depth_items[] = {
    {V3D_PLACE_DEPTH_SURFACE,
     "SURFACE",
     0,
     "Surface",
     "Start placing on the surface, using the 3D cursor position as a fallback"},
    {V3D_PLACE_DEPTH_CURSOR_PLANE,
     "CURSOR_PLANE",
     0,
     "Cursor Plane",
     "Start placement using a point projected onto the orientation axis "
     "at the 3D cursor position"},
    {V3D_PLACE_DEPTH_CURSOR_VIEW,
     "CURSOR_VIEW",
     0,
     "Cursor View",
     "Start placement using a point projected onto the view plane at the 3D cursor position"},
};

static const EnumPropertyItem plane_orientation_items[] = {
    {V3D_PLACE_ORIENT_SURFACE,
     "SURFACE",
     ICON_SNAP_NORMAL,
     "Surface",
     "Use the surface normal (using the transform orientation as a fallback)"},
    {V3D_PLACE_ORIENT_DEFAULT,
     "DEFAULT",
     ICON_ORIENTATION_GLOBAL,
     "Default",
     "Use the current transform orientation"},
};

static const EnumPropertyItem snap_to_items[] = {
    {SCE_SNAP_TO_GEOM, "GEOMETRY", 0, "Geometry", "Snap to all geometry"},
    {SCE_SNAP_TO_NONE, "DEFAULT", 0, "Default", "Use the current snap settings"},
};

static const EnumPropertyItem rna_enum_grease_pencil_selectmode_items_data[] = {
    {GP_SELECTMODE_POINT, "POINT", ICON_GP_SELECT_POINTS, "Point", "Select only points"},
    {GP_SELECTMODE_STROKE, "STROKE", ICON_GP_SELECT_STROKES, "Stroke", "Select all stroke points"},
    {GP_SELECTMODE_SEGMENT,
     "SEGMENT",
     ICON_GP_SELECT_BETWEEN_STROKES,
     "Segment",
     "Select all stroke points between other strokes"},
};

const Span<EnumPropertyItem> rna_enum_grease_pencil_selectmode_items =
    rna_enum_grease_pencil_selectmode_items_data;

static const EnumPropertyItem eevee_resolution_scale_items[] = {
    {1, "1", 0, "1:1", "Full resolution"},
    {2, "2", 0, "1:2", "Render this effect at 50% render resolution"},
    {4, "4", 0, "1:4", "Render this effect at 25% render resolution"},
    {8, "8", 0, "1:8", "Render this effect at 12.5% render resolution"},
    {16, "16", 0, "1:16", "Render this effect at 6.25% render resolution"},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>

#  include <fmt/format.h>

#  include "BLI_index_range.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "DNA_anim_types.h"
#  include "DNA_cachefile_types.h"
#  include "DNA_color_types.h"
#  include "DNA_grease_pencil_types.h"
#  include "DNA_linestyle_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_node_types.h"
#  include "DNA_object_types.h"
#  include "DNA_particle_types.h"
#  include "DNA_text_types.h"
#  include "DNA_workspace_types.h"
#  include "DNA_world_types.h"

#  include "RNA_access.hh"

#  include "MEM_guardedalloc.h"

#  include "MOV_util.hh"

#  include "BKE_animsys.hh"
#  include "BKE_armature.hh"
#  include "BKE_bake_geometry_nodes_modifier.hh"
#  include "BKE_brush.hh"
#  include "BKE_collection.hh"
#  include "BKE_compositor.hh"
#  include "BKE_context.hh"
#  include "BKE_editmesh.hh"
#  include "BKE_freestyle.h"
#  include "BKE_global.hh"
#  include "BKE_idprop.hh"
#  include "BKE_image.hh"
#  include "BKE_image_format.hh"
#  include "BKE_layer.hh"
#  include "BKE_lib_id.hh"
#  include "BKE_main.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_mesh.hh"
#  include "BKE_node.hh"
#  include "BKE_node_legacy_types.hh"
#  include "BKE_node_runtime.hh"
#  include "BKE_pointcache.h"
#  include "BKE_render_slots.hh"
#  include "BKE_scene.hh"
#  include "BKE_screen.hh"
#  include "BKE_unit.hh"

#  include "NOD_composite.hh"
#  include "NOD_compositor_file_output.hh"
#  include "NOD_nodes_srna.hh"

#  include "ED_grease_pencil.hh"
#  include "ED_image.hh"
#  include "ED_info.hh"
#  include "ED_keyframing.hh"
#  include "ED_mesh.hh"
#  include "ED_node.hh"
#  include "ED_render.hh"
#  include "ED_scene.hh"
#  include "ED_sequencer.hh"
#  include "ED_uvedit.hh"
#  include "ED_view3d.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "SEQ_iterator.hh"
#  include "SEQ_relations.hh"
#  include "SEQ_sequencer.hh"
#  include "SEQ_sound.hh"

#  ifdef WITH_FREESTYLE
#    include "FRS_freestyle.h"
#  endif

#  ifdef WITH_ALEMBIC
#    include "ABC_alembic.h"
#  endif

#  include "RE_engine.h"

#  include "ANIM_keyingsets.hh"

namespace blender {

using nodes::FileOutputItemsAccessor;

static int rna_ToolSettings_snap_mode_get(PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);
  return ts->snap_mode;
}

static void rna_ToolSettings_snap_mode_set(PointerRNA *ptr, int value)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);
  if (value != 0) {
    ts->snap_mode = eSnapMode(value);
  }
}

static void rna_ToolSettings_snap_uv_mode_set(PointerRNA *ptr, int value)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);
  if (value != 0) {
    ts->snap_uv_mode = eSnapMode(value);
  }
}

static void rna_Gpencil_mask_point_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_STROKE;
  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_SEGMENT;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_Gpencil_mask_stroke_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_POINT;
  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_SEGMENT;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_Gpencil_mask_segment_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_POINT;
  ts->gpencil_selectmode_sculpt &= ~GP_SCULPT_MASK_SELECTMODE_STROKE;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_Gpencil_vertex_mask_point_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_STROKE;
  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_SEGMENT;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_Gpencil_vertex_mask_stroke_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_POINT;
  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_SEGMENT;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_Gpencil_vertex_mask_segment_update(bContext *C, PointerRNA *ptr)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);

  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_POINT;
  ts->gpencil_selectmode_vertex &= ~GP_VERTEX_MASK_SELECTMODE_STROKE;

  Object *ob = CTX_data_active_object(C);
  if (ob && ob->type == OB_GREASE_PENCIL) {
    ed::greasepencil::ensure_selection_domain(ts, ob);
  }
}

static void rna_all_grease_pencil_update(bContext *C, PointerRNA * /*ptr*/)
{
  /* FIXME: We shouldn't have to tag all the Grease Pencil IDs for an update! */
  Main *bmain = CTX_data_main(C);
  for (GreasePencil &grease_pencil : bmain->grease_pencils) {
    DEG_id_tag_update(&grease_pencil.id, ID_RECALC_GEOMETRY);
  }
  WM_main_add_notifier(NC_GPENCIL | NA_EDITED, nullptr);
}

/* Read-only Iterator of all the scene objects. */

static void rna_Scene_objects_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  iter->internal.custom = MEM_new_zeroed<BLI_Iterator>(__func__);

  BKE_scene_objects_iterator_begin(static_cast<BLI_Iterator *>(iter->internal.custom),
                                   static_cast<void *>(scene));
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Scene_objects_next(CollectionPropertyIterator *iter)
{
  BKE_scene_objects_iterator_next(static_cast<BLI_Iterator *>(iter->internal.custom));
  iter->valid = (static_cast<BLI_Iterator *>(iter->internal.custom))->valid;
}

static void rna_Scene_objects_end(CollectionPropertyIterator *iter)
{
  BKE_scene_objects_iterator_end(static_cast<BLI_Iterator *>(iter->internal.custom));
  MEM_delete(static_cast<BLI_Iterator *>(iter->internal.custom));
}

static PointerRNA rna_Scene_objects_get(CollectionPropertyIterator *iter)
{
  Object *ob = static_cast<Object *>(
      (static_cast<BLI_Iterator *>(iter->internal.custom))->current);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ob));
}

/* End of read-only Iterator of all the scene objects. */

static void rna_Scene_set_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  Scene *set = static_cast<Scene *>(value.data);
  Scene *nested_set;

  for (nested_set = set; nested_set; nested_set = nested_set->set) {
    if (nested_set == scene) {
      return;
    }
    /* prevent eternal loops, set can point to next, and next to set, without problems usually */
    if (nested_set->set == set) {
      return;
    }
  }

  id_lib_extern(id_cast<ID *>(set));
  scene->set = set;
}

void rna_Scene_set_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update_ex(bmain, &scene->id, ID_RECALC_BASE_FLAGS);
  if (scene->set != nullptr) {
    /* Objects which are pulled into main scene's depsgraph needs to have
     * their base flags updated.
     */
    DEG_id_tag_update_ex(bmain, &scene->set->id, ID_RECALC_BASE_FLAGS);
  }
}

static void rna_Scene_camera_update(Main *bmain, Scene * /*scene_unused*/, PointerRNA *ptr)
{
  wmWindowManager *wm = bmain->wm.first();
  Scene *scene = static_cast<Scene *>(ptr->data);

  WM_windows_scene_data_sync(&wm->windows, scene);
  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
  DEG_relations_tag_update(bmain);
}

static void rna_Scene_render_keep_previous_update(Main * /*bmain*/,
                                                  Scene * /*active_scene*/,
                                                  PointerRNA *ptr)
{
  BKE_render_slots_keep_previous_update(static_cast<Scene *>(ptr->data));
}

static void rna_Scene_fps_update(Main *bmain, Scene * /*active_scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_FPS | ID_RECALC_SEQUENCER_STRIPS);
  /* NOTE: Tag via dependency graph will take care of all the updates ion the evaluated domain,
   * however, changes in FPS actually modifies an original skip length,
   * so this we take care about here. */
  seq::sound_update_length(bmain, scene);
  /* Reset simulation states because new frame interval doesn't apply anymore. */
  bke::bake::scene_simulation_states_reset(*scene);
}

static void rna_Scene_listener_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_AUDIO_LISTENER);
}

static void rna_Scene_volume_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_VOLUME | ID_RECALC_SEQUENCER_STRIPS);
}

static const char *rna_Scene_statistics_string_get(Scene *scene,
                                                   Main *bmain,
                                                   ReportList *reports,
                                                   ViewLayer *view_layer)
{
  if (!BKE_scene_has_view_layer(scene, view_layer)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "View Layer '%s' not found in scene '%s'",
                view_layer->name,
                scene->id.name + 2);
    return "";
  }

  return ED_info_statistics_string(bmain, scene, view_layer);
}

static void rna_Scene_framelen_update(Main * /*bmain*/, Scene * /*active_scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  scene->r.framelen = float(scene->r.framapto) / float(scene->r.images);
  DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_VOLUME | ID_RECALC_SEQUENCER_STRIPS);
}

static void rna_Scene_frame_current_set(PointerRNA *ptr, int value)
{
  Scene *data = static_cast<Scene *>(ptr->data);

  /* if negative frames aren't allowed, then we can't use them */
  FRAMENUMBER_MIN_CLAMP(value);
  data->r.cfra = value;
}

static float rna_Scene_frame_float_get(PointerRNA *ptr)
{
  Scene *data = static_cast<Scene *>(ptr->data);
  return float(data->r.cfra) + data->r.subframe;
}

static void rna_Scene_frame_float_set(PointerRNA *ptr, float value)
{
  Scene *data = static_cast<Scene *>(ptr->data);
  /* if negative frames aren't allowed, then we can't use them */
  FRAMENUMBER_MIN_CLAMP(value);
  data->r.cfra = int(value);
  data->r.subframe = value - data->r.cfra;
}

static float rna_Scene_frame_current_final_get(PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);

  return BKE_scene_frame_to_ctime(scene, float(scene->r.cfra));
}

static void rna_Scene_start_frame_set(PointerRNA *ptr, int value)
{
  Scene *data = static_cast<Scene *>(ptr->data);
  /* MINFRAME not MINAFRAME, since some output formats can't taken negative frames */
  CLAMP(value, MINFRAME, MAXFRAME);
  data->r.sfra = value;

  if (value > data->r.efra) {
    data->r.efra = std::min(value, MAXFRAME);
  }
}

static void rna_Scene_end_frame_set(PointerRNA *ptr, int value)
{
  Scene *data = static_cast<Scene *>(ptr->data);
  CLAMP(value, MINFRAME, MAXFRAME);
  data->r.efra = value;

  if (data->r.sfra > value) {
    data->r.sfra = std::max(value, MINFRAME);
  }
}

static void rna_Scene_use_preview_range_set(PointerRNA *ptr, bool value)
{
  Scene *data = static_cast<Scene *>(ptr->data);

  if (value) {
    /* copy range from scene if not set before */
    if ((data->r.psfra == data->r.pefra) && (data->r.psfra == 0)) {
      data->r.psfra = data->r.sfra;
      data->r.pefra = data->r.efra;
    }

    data->r.flag |= SCER_PRV_RANGE;
  }
  else {
    data->r.flag &= ~SCER_PRV_RANGE;
  }
}

static void rna_Scene_preview_range_start_frame_set(PointerRNA *ptr, int value)
{
  Scene *data = static_cast<Scene *>(ptr->data);

  /* check if enabled already */
  if ((data->r.flag & SCER_PRV_RANGE) == 0) {
    /* set end of preview range to end frame, then clamp as per normal */
    /* TODO: or just refuse to set instead? */
    data->r.pefra = data->r.efra;
  }
  CLAMP(value, MINAFRAME, MAXFRAME);
  data->r.psfra = value;

  if (value > data->r.pefra) {
    data->r.pefra = std::min(value, MAXFRAME);
  }
}

static void rna_Scene_preview_range_end_frame_set(PointerRNA *ptr, int value)
{
  Scene *data = static_cast<Scene *>(ptr->data);

  /* check if enabled already */
  if ((data->r.flag & SCER_PRV_RANGE) == 0) {
    /* set start of preview range to start frame, then clamp as per normal */
    /* TODO: or just refuse to set instead? */
    data->r.psfra = data->r.sfra;
  }
  CLAMP(value, MINAFRAME, MAXFRAME);
  data->r.pefra = value;

  if (data->r.psfra > value) {
    data->r.psfra = std::max(value, MINAFRAME);
  }
}

static void rna_Scene_show_subframe_update(Main * /*bmain*/,
                                           Scene * /*current_scene*/,
                                           PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  scene->r.subframe = 0.0f;
}

static void rna_Scene_frame_update_context(bContext *C, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  ed::vse::sync_active_scene_and_time_with_scene_strip(*C);
  DEG_id_tag_update(&scene->id, ID_RECALC_FRAME_CHANGE);
  WM_main_add_notifier(NC_SCENE | ND_FRAME, scene);
}

static void rna_Scene_frame_update(Main * /*bmain*/, Scene * /*current_scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  DEG_id_tag_update(&scene->id, ID_RECALC_FRAME_CHANGE);
  WM_main_add_notifier(NC_SCENE | ND_FRAME, scene);
}

static void rna_Scene_render_output_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  if (ptr->owner_id && GS(ptr->owner_id->name) == ID_SCE) {
    BKE_render_slots_animation_output_tag_update(id_cast<Scene *>(ptr->owner_id));
  }
}

static void rna_Scene_frame_range_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  seq::relations_invalidate_scene_strips(bmain, scene);
  BKE_render_slots_animation_output_tag_update(scene);
  WM_main_add_notifier(NC_SCENE | ND_SEQUENCER, scene);
}

static PointerRNA rna_Scene_active_keying_set_get(PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  return RNA_pointer_create_with_parent(
      *ptr, RNA_KeyingSet, animrig::scene_get_active_keyingset(scene));
}

static void rna_Scene_active_keying_set_set(PointerRNA *ptr,
                                            PointerRNA value,
                                            ReportList * /*reports*/)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  KeyingSet *ks = static_cast<KeyingSet *>(value.data);

  scene->active_keyingset = ANIM_scene_get_keyingset_index(scene, ks);
}

/* get KeyingSet index stuff for list of Keying Sets editing UI
 * - active_keyingset-1 since 0 is reserved for 'none'
 * - don't clamp, otherwise can never set builtin's types as active...
 */
static int rna_Scene_active_keying_set_index_get(PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  return scene->active_keyingset - 1;
}

/* get KeyingSet index stuff for list of Keying Sets editing UI
 * - value+1 since 0 is reserved for 'none'
 */
static void rna_Scene_active_keying_set_index_set(PointerRNA *ptr, int value)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  scene->active_keyingset = value + 1;
}

/* XXX: evil... builtin_keyingsets is defined in `animrig::keyingsets.cc`! */
/* TODO: make API function to retrieve this... */
extern ListBaseT<KeyingSet> builtin_keyingsets;

static void rna_Scene_all_keyingsets_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);

  /* start going over the scene KeyingSets first, while we still have pointer to it
   * but only if we have any Keying Sets to use...
   */
  if (scene->keyingsets.first()) {
    rna_iterator_listbase_begin(iter, ptr, &scene->keyingsets, nullptr);
  }
  else {
    rna_iterator_listbase_begin(iter, ptr, &builtin_keyingsets, nullptr);
  }
}

static void rna_Scene_all_keyingsets_next(CollectionPropertyIterator *iter)
{
  ListBaseIterator *internal = &iter->internal.listbase;
  KeyingSet *ks = reinterpret_cast<KeyingSet *>(internal->link);

  /* If we've run out of links in Scene list,
   * jump over to the builtins list unless we're there already. */
  if ((ks->next == nullptr) && (ks != builtin_keyingsets.last())) {
    internal->link = builtin_keyingsets.first_as<Link>();
  }
  else {
    internal->link = reinterpret_cast<Link *>(ks->next);
  }

  iter->valid = (internal->link != nullptr);
}

static bool rna_Scene_compositing_node_group_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  bNodeTree *ntree = static_cast<bNodeTree *>(value.data);
  return ntree->type == NTREE_COMPOSIT;
}

static PointerRNA rna_Scene_render_image_get(PointerRNA *ptr)
{
  Image *ima = BKE_image_scene_render_get(id_cast<Scene *>(ptr->owner_id));
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ima));
}

static PointerRNA rna_Scene_viewer_image_get(PointerRNA *ptr)
{
  Image *ima = BKE_image_scene_viewer_get(id_cast<Scene *>(ptr->owner_id));
  return RNA_id_pointer_create(reinterpret_cast<ID *>(ima));
}

static PointerRNA rna_Scene_compositing_node_group_get(PointerRNA *scene_ptr)
{
  Scene *scene = scene_ptr->data_as<Scene>();
  SceneCompositorEffect *effect = bke::compositor::get_active_effect(*scene);
  if (!effect) {
    return RNA_pointer_create_with_parent(*scene_ptr, RNA_NodeTree, nullptr);
  }
  return RNA_pointer_create_with_parent(*scene_ptr, RNA_NodeTree, effect->node_group);
}

static void rna_Scene_compositing_node_group_set(PointerRNA *scene_ptr,
                                                 const PointerRNA value,
                                                 ReportList *reports)
{
  Scene *scene = scene_ptr->data_as<Scene>();
  bNodeTree *node_tree = value.data_as<bNodeTree>();
  if (node_tree && node_tree->type != NTREE_COMPOSIT) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Node tree '%s' is not a compositing node group.",
                node_tree->id.name + 2);
    return;
  }

  SceneCompositorEffect *effect = bke::compositor::get_active_effect(*scene);
  if (!effect) {
    effect = &bke::compositor::new_effect(*scene, "Scene Effect");
  }

  if (effect->node_group) {
    id_us_min(&effect->node_group->id);
  }
  effect->node_group = node_tree;
  if (effect->node_group) {
    id_us_plus(&effect->node_group->id);
  }
}

void rna_Scene_compositing_node_group_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);

  SceneCompositorEffect *effect = bke::compositor::get_active_effect(*scene);
  if (effect) {
    bke::compositor::update_effect_node_group_interface(*bmain, *scene, *effect);
  }
}

static std::optional<std::string> rna_SceneEEVEE_path(const PointerRNA * /*ptr*/)
{
  return "eevee";
}

static std::optional<std::string> rna_RaytraceEEVEE_path(const PointerRNA * /*ptr*/)
{
  return "eevee.ray_tracing_options";
}

static std::optional<std::string> rna_SceneGpencil_path(const PointerRNA * /*ptr*/)
{
  return "grease_pencil_settings";
}

static std::optional<std::string> rna_SceneHydra_path(const PointerRNA * /*ptr*/)
{
  return "hydra";
}

static bool rna_RenderSettings_stereoViews_skip(CollectionPropertyIterator *iter, void * /*data*/)
{
  ListBaseIterator *internal = &iter->internal.listbase;
  SceneRenderView *srv = reinterpret_cast<SceneRenderView *>(internal->link);

  if (STR_ELEM(srv->name, STEREO_LEFT_NAME, STEREO_RIGHT_NAME)) {
    return false;
  }

  return true;
};

static void rna_RenderSettings_stereoViews_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &rd->views, rna_RenderSettings_stereoViews_skip);
}

static std::optional<std::string> rna_RenderSettings_path(const PointerRNA * /*ptr*/)
{
  return "render";
}

static std::optional<std::string> rna_BakeSettings_path(const PointerRNA * /*ptr*/)
{
  return "render.bake";
}

Strip *rna_strip_find_by_colorspace_settings(
    Editing *ed, const ColorManagedColorspaceSettings *colorspace_settings)
{
  Strip *found_strip = nullptr;

  seq::foreach_strip(&ed->seqbase, [&](Strip *strip) -> bool {
    if (strip->data && &strip->data->colorspace_settings == colorspace_settings) {
      found_strip = strip;
      return false;
    }
    return true;
  });

  return found_strip;
}

static std::optional<std::string> rna_ImageFormatSettings_path(
    const PointerRNA *ptr, FunctionRef<bool(ImageFormatData *)> match)
{
  ID *id = ptr->owner_id;

  switch (GS(id->name)) {
    case ID_SCE: {
      Scene *scene = id_cast<Scene *>(id);

      if (match(&scene->r.im_format)) {
        return "render.image_settings";
      }
      else if (match(&scene->r.bake.im_format)) {
        return "render.bake.image_settings";
      }
      return std::nullopt;
    }
    case ID_NT: {
      bNodeTree *ntree = id_cast<bNodeTree *>(id);

      for (bNode *node : ntree->all_nodes()) {
        if (node->type_legacy == CMP_NODE_OUTPUT_FILE) {
          NodeCompositorFileOutput &storage = *static_cast<NodeCompositorFileOutput *>(
              node->storage);
          if (match(&storage.format)) {
            char node_name_esc[sizeof(node->name) * 2];
            BLI_str_escape(node_name_esc, node->name);
            return fmt::format("nodes[\"{}\"].format", node_name_esc);
          }
          else {
            for (const int i : IndexRange(storage.items_count)) {
              NodeCompositorFileOutputItem &item = storage.items[i];
              if (match(&item.format)) {
                char node_name_esc[sizeof(node->name) * 2];
                BLI_str_escape(node_name_esc, node->name);

                const std::string identifier = FileOutputItemsAccessor::socket_identifier_for_item(
                    item);
                const std::string escaped_identifier = BLI_str_escape(identifier);
                return fmt::format("nodes[\"{}\"].file_output_items[\"{}\"].format",
                                   node_name_esc,
                                   escaped_identifier.c_str());
              }
            }
          }
        }
      }
      return std::nullopt;
    }
    default:
      return std::nullopt;
  }
}

static std::optional<std::string> rna_ImageFormatSettings_path(const PointerRNA *ptr)
{
  ImageFormatData *data = static_cast<ImageFormatData *>(ptr->data);
  return rna_ImageFormatSettings_path(ptr, [&](ImageFormatData *imf) { return imf == data; });
}

std::optional<std::string> rna_ColorManagedDisplaySettings_path(const PointerRNA *ptr)
{
  ColorManagedDisplaySettings *data = static_cast<ColorManagedDisplaySettings *>(ptr->data);
  std::optional<std::string> path = rna_ImageFormatSettings_path(
      ptr, [&](ImageFormatData *imf) { return &imf->display_settings == data; });
  if (path) {
    return *path + ".display_settings";
  }
  if (GS(ptr->owner_id->name) == ID_SCE) {
    return "display_settings";
  }

  return std::nullopt;
}

std::optional<std::string> rna_ColorManagedViewSettings_path(const PointerRNA *ptr)
{
  ColorManagedViewSettings *data = static_cast<ColorManagedViewSettings *>(ptr->data);
  std::optional<std::string> path = rna_ImageFormatSettings_path(
      ptr, [&](ImageFormatData *imf) { return &imf->view_settings == data; });
  if (path) {
    return *path + ".view_settings";
  }
  if (GS(ptr->owner_id->name) == ID_SCE) {
    return "view_settings";
  }
  return std::nullopt;
}

std::optional<std::string> rna_ColorManagedInputColorspaceSettings_path(const PointerRNA *ptr)
{
  ColorManagedColorspaceSettings *data = static_cast<ColorManagedColorspaceSettings *>(ptr->data);
  std::optional<std::string> path = rna_ImageFormatSettings_path(
      ptr, [&](ImageFormatData *imf) { return &imf->linear_colorspace_settings == data; });
  if (path) {
    return *path + ".linear_colorspace_settings";
  }

  /* Images and Movieclips have this directly. */
  if (ELEM(GS(ptr->owner_id->name), ID_IM, ID_MC)) {
    return "colorspace_settings";
  }

  /* Search VSE for ImageStrips/MovieStrips. */
  if (GS(ptr->owner_id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(ptr->owner_id);
    if (scene->ed) {
      Strip *strip = rna_strip_find_by_colorspace_settings(scene->ed, data);

      if (strip) {
        char name_esc[(sizeof(strip->name) - 2) * 2];
        BLI_str_escape(name_esc, strip->name + 2);
        return fmt::format("sequence_editor.strips_all[\"{}\"].colorspace_settings", name_esc);
      }
    }
  }

  return std::nullopt;
}

static int rna_RenderSettings_threads_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  return BKE_render_num_threads(rd);
}

static int rna_RenderSettings_threads_mode_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  int override = BLI_system_num_threads_override_get();

  if (override > 0) {
    return R_FIXED_THREADS;
  }
  else {
    return (rd->mode & R_FIXED_THREADS);
  }
}

static bool rna_RenderSettings_is_movie_format_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  return BKE_imtype_is_movie(rd->im_format.imtype);
}

static Span<EnumPropertyItem> rna_ImageFormatSettings_media_type_itemf(
    bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  ID *id = ptr->owner_id;
  /* Scene format setting include video, so we return all items. Otherwise, only image types are
   * returned. */
  if (id && GS(id->name) == ID_SCE) {
    return rna_enum_media_type_all_items;
  }
  else {
    return rna_enum_media_type_image_items;
  }
}

/* If the existing imtype does not match the new media type, assign an appropriate default media
 * type. */
static void rna_ImageFormatSettings_media_type_set(PointerRNA *ptr, int value)
{
  ImageFormatData *format = ptr->data_as<ImageFormatData>();
  BKE_image_format_media_type_set(format, ptr->owner_id, static_cast<MediaType>(value));
}

static void rna_ImageFormatSettings_file_format_set(PointerRNA *ptr, int value)
{
  BKE_image_format_set(static_cast<ImageFormatData *>(ptr->data), ptr->owner_id, value);
}

static Span<EnumPropertyItem> rna_ImageFormatSettings_file_format_itemf(
    bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  const ImageFormatData *format = ptr->data_as<ImageFormatData>();
  switch (static_cast<MediaType>(format->media_type)) {
    case MEDIA_TYPE_IMAGE:
      return image_type_items;
    case MEDIA_TYPE_MULTI_LAYER_IMAGE:
      return multi_layer_image_type_items;
    case MEDIA_TYPE_VIDEO:
#  ifdef WITH_FFMPEG
      return video_image_type_items;
#  else
      return {};
#  endif
  }

  return rna_enum_image_type_all_items;
}

static Span<EnumPropertyItem> rna_ImageFormatSettings_color_mode_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  ImageFormatData *imf = static_cast<ImageFormatData *>(ptr->data);
  ID *id = ptr->owner_id;
  const bool is_render = (id && GS(id->name) == ID_SCE);

  /* NOTE(@ideasman42): we need to act differently for render
   * where 'BW' will force grayscale even if the output format writes
   * as RGBA, this is age old blender convention and not sure how useful
   * it really is but keep it for now. */
  char chan_flag = BKE_imtype_valid_channels(imf->imtype) | (is_render ? IMA_CHAN_FLAG_BW : 0);

  /* a WAY more crappy case than B&W flag: depending on codec, file format MIGHT support
   * alpha channel. for example MPEG format with h264 codec can't do alpha channel, but
   * the same MPEG format with QTRLE codec can easily handle alpha channel.
   * not sure how to deal with such cases in a nicer way (sergey) */
  if (is_render) {
    Scene *scene = id_cast<Scene *>(ptr->owner_id);
    RenderData *rd = &scene->r;

    if (MOV_codec_supports_alpha(rd->ffcodecdata.codec_id_get(),
                                 rd->ffcodecdata.ffmpeg_prores_profile))
    {
      chan_flag |= IMA_CHAN_FLAG_RGBA;
    }
  }

  if (chan_flag ==
      (IMA_CHAN_FLAG_BW | IMA_CHAN_FLAG_BW_A | IMA_CHAN_FLAG_RGB | IMA_CHAN_FLAG_RGBA))
  {
    return rna_enum_image_color_mode_items;
  }
  else {
    if (chan_flag & IMA_CHAN_FLAG_BW) {
      r_items.append(IMAGE_COLOR_MODE_BW);
    }
    if (chan_flag & IMA_CHAN_FLAG_BW_A) {
      r_items.append(IMAGE_COLOR_MODE_BW_A);
    }
    if (chan_flag & IMA_CHAN_FLAG_RGB) {
      r_items.append(IMAGE_COLOR_MODE_RGB);
    }
    if (chan_flag & IMA_CHAN_FLAG_RGBA) {
      r_items.append(IMAGE_COLOR_MODE_RGBA);
    }

    return r_items;
  }
}

static Span<EnumPropertyItem> rna_ImageFormatSettings_color_depth_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  ImageFormatData *imf = static_cast<ImageFormatData *>(ptr->data);

  if (imf == nullptr) {
    return rna_enum_image_color_depth_items;
  }
  else {
    const eImageFormatDepth depth_ok = BKE_imtype_valid_depths_with_video(imf->imtype,
                                                                          ptr->owner_id);
    const int is_float = ELEM(
        imf->imtype, R_IMF_IMTYPE_RADHDR, R_IMF_IMTYPE_OPENEXR, R_IMF_IMTYPE_MULTILAYER);

    const EnumPropertyItem *item_8bit = &rna_enum_image_color_depth_items[0];
    const EnumPropertyItem *item_10bit = &rna_enum_image_color_depth_items[1];
    const EnumPropertyItem *item_12bit = &rna_enum_image_color_depth_items[2];
    const EnumPropertyItem *item_16bit = &rna_enum_image_color_depth_items[3];
    const EnumPropertyItem *item_32bit = &rna_enum_image_color_depth_items[4];

    EnumPropertyItem tmp = {0, "", 0, "", ""};

    if (depth_ok & R_IMF_CHAN_DEPTH_8) {
      r_items.append(*item_8bit);
    }

    if (depth_ok & R_IMF_CHAN_DEPTH_10) {
      r_items.append(*item_10bit);
    }

    if (depth_ok & R_IMF_CHAN_DEPTH_12) {
      r_items.append(*item_12bit);
    }

    if (depth_ok & R_IMF_CHAN_DEPTH_16) {
      if (is_float) {
        tmp = *item_16bit;
        tmp.name = N_("Float (Half)");
        if (ELEM(imf->imtype, R_IMF_IMTYPE_OPENEXR, R_IMF_IMTYPE_MULTILAYER)) {
          tmp.description = N_(
              "16-bit color channels. Data passes like Depth will still be saved using full "
              "32-bit precision.");
        }
        r_items.append(tmp);
      }
      else {
        r_items.append(*item_16bit);
      }
    }

    if (depth_ok & R_IMF_CHAN_DEPTH_32) {
      if (is_float) {
        tmp = *item_32bit;
        tmp.name = N_("Float (Full)");
        r_items.append(tmp);
      }
      else {
        r_items.append(*item_32bit);
      }
    }

    return r_items;
  }
}

static Span<EnumPropertyItem> rna_ImageFormatSettings_views_format_itemf(
    bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    Vector<EnumPropertyItem> & /*r_items*/)
{
  ImageFormatData *imf = static_cast<ImageFormatData *>(ptr->data);

  if (imf == nullptr) {
    return rna_enum_views_format_items;
  }
  else if (imf->imtype == R_IMF_IMTYPE_OPENEXR) {
    return rna_enum_views_format_multiview_items;
  }
  else if (imf->imtype == R_IMF_IMTYPE_MULTILAYER) {
    return rna_enum_views_format_multilayer_items;
  }
  else {
    return rna_enum_views_format_items;
  }
}

/* OpenEXR */

static Span<EnumPropertyItem> rna_ImageFormatSettings_exr_codec_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, Vector<EnumPropertyItem> &r_items)
{
  ImageFormatData *imf = (ImageFormatData *)ptr->data;

  int i = 1;

  if (imf->depth == 16) {
    return rna_enum_exr_codec_items; /* All compression types are defined for half-float. */
  }

  for (i = 0; i < R_IMF_EXR_CODEC_MAX; i++) {
    if (ELEM(rna_enum_exr_codec_items[i].value, R_IMF_EXR_CODEC_B44, R_IMF_EXR_CODEC_B44A)) {
      continue; /* B44 and B44A are not defined for 32 bit floats */
    }

    r_items.append(rna_enum_exr_codec_items[i]);
  }

  return r_items;
}

static bool rna_ImageFormatSettings_has_linear_colorspace_get(PointerRNA *ptr)
{
  ImageFormatData *imf = static_cast<ImageFormatData *>(ptr->data);
  return BKE_imtype_requires_linear_float(imf->imtype);
}

static void rna_ImageFormatSettings_color_management_set(PointerRNA *ptr, int value)
{
  ImageFormatData *imf = static_cast<ImageFormatData *>(ptr->data);

  if (imf->color_management != value) {
    imf->color_management = value;

    /* Copy from scene when enabling override. */
    if (imf->color_management == R_IMF_COLOR_MANAGEMENT_OVERRIDE) {
      ID *owner_id = ptr->owner_id;
      if (owner_id && GS(owner_id->name) == ID_NT) {
        /* For compositing nodes, find the corresponding scene. */
        owner_id = BKE_id_owner_get(owner_id);
      }
      if (owner_id && GS(owner_id->name) == ID_SCE) {
        BKE_image_format_color_management_copy_from_scene(imf, id_cast<Scene *>(owner_id));
      }
    }
  }
}

static int rna_SceneRender_file_ext_length(PointerRNA *ptr)
{
  const RenderData *rd = static_cast<RenderData *>(ptr->data);
  const char *ext_array[BKE_IMAGE_PATH_EXT_MAX];
  int ext_num = BKE_image_path_ext_from_imformat(&rd->im_format, ext_array);
  return ext_num ? strlen(ext_array[0]) : 0;
}

static void rna_SceneRender_file_ext_get(PointerRNA *ptr, char *value)
{
  const RenderData *rd = static_cast<RenderData *>(ptr->data);
  const char *ext_array[BKE_IMAGE_PATH_EXT_MAX];
  int ext_num = BKE_image_path_ext_from_imformat(&rd->im_format, ext_array);
  strcpy(value, ext_num ? ext_array[0] : "");
}

#  ifdef WITH_FFMPEG
static void rna_FFmpegSettings_lossless_output_set(PointerRNA *ptr, bool value)
{
  Scene *scene = (Scene *)ptr->owner_id;
  RenderData *rd = &scene->r;

  if (value) {
    rd->ffcodecdata.flags |= FFMPEG_LOSSLESS_OUTPUT;
  }
  else {
    rd->ffcodecdata.flags &= ~FFMPEG_LOSSLESS_OUTPUT;
  }
}
#  endif

static int rna_RenderSettings_active_view_index_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  return rd->actview;
}

static void rna_RenderSettings_active_view_index_set(PointerRNA *ptr, int value)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  rd->actview = value;
}

static void rna_RenderSettings_active_view_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);

  *min = 0;
  *max = max_ii(0, rd->views.count() - 1);
}

static PointerRNA rna_RenderSettings_active_view_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  SceneRenderView *srv = static_cast<SceneRenderView *>(BLI_findlink(&rd->views, rd->actview));

  return RNA_pointer_create_with_parent(*ptr, RNA_SceneRenderView, srv);
}

static void rna_RenderSettings_active_view_set(PointerRNA *ptr,
                                               PointerRNA value,
                                               ReportList * /*reports*/)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  SceneRenderView *srv = static_cast<SceneRenderView *>(value.data);
  const int index = BLI_findindex(&rd->views, srv);
  if (index != -1) {
    rd->actview = index;
  }
}

static SceneRenderView *rna_RenderView_new(ID *id, RenderData * /*rd*/, const char *name)
{
  Scene *scene = id_cast<Scene *>(id);
  SceneRenderView *srv = BKE_scene_add_render_view(scene, name);
  BKE_render_slots_animation_output_tag_update(scene);

  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);

  return srv;
}

static void rna_RenderView_remove(
    ID *id, RenderData * /*rd*/, Main * /*bmain*/, ReportList *reports, PointerRNA *srv_ptr)
{
  SceneRenderView *srv = static_cast<SceneRenderView *>(srv_ptr->data);
  Scene *scene = id_cast<Scene *>(id);

  if (!BKE_scene_remove_render_view(scene, srv)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Render view '%s' could not be removed from scene '%s'",
                srv->name,
                scene->id.name + 2);
    return;
  }

  srv_ptr->invalidate();
  BKE_render_slots_animation_output_tag_update(scene);

  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);
}

static void rna_RenderSettings_views_format_set(PointerRNA *ptr, int value)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);

  if (rd->views_format == SCE_VIEWS_FORMAT_MULTIVIEW && value == SCE_VIEWS_FORMAT_STEREO_3D) {
    /* make sure the actview is visible */
    if (rd->actview > 1) {
      rd->actview = 1;
    }
  }

  rd->views_format = eSceneViews_Format(value);
}

static void rna_RenderSettings_engine_set(PointerRNA *ptr, int value)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  RenderEngineType *type = static_cast<RenderEngineType *>(BLI_findlink(&R_engines, value));

  if (type) {
    STRNCPY_UTF8(rd->engine, type->idname);
    DEG_id_tag_update(ptr->owner_id, ID_RECALC_SYNC_TO_EVAL);
  }
}

static Span<EnumPropertyItem> rna_RenderSettings_engine_itemf(bContext * /*C*/,
                                                              PointerRNA * /*ptr*/,
                                                              PropertyRNA * /*prop*/,
                                                              Vector<EnumPropertyItem> &r_items)
{
  RenderEngineType *type;
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int a = 0;

  for (type = R_engines.first(); type; type = type->next, a++) {
    tmp.value = a;
    tmp.identifier = type->idname;
    tmp.name = type->name;
    r_items.append(tmp);
  }

  return r_items;
}

static int rna_RenderSettings_engine_get(PointerRNA *ptr)
{
  RenderData *rd = static_cast<RenderData *>(ptr->data);
  RenderEngineType *type;
  int a = 0;

  for (type = R_engines.first(); type; type = type->next, a++) {
    if (STREQ(type->idname, rd->engine)) {
      return a;
    }
  }

  return 0;
}

static void rna_RenderSettings_engine_update(Main *bmain, Scene * /*unused*/, PointerRNA * /*ptr*/)
{
  ED_render_engine_changed(bmain, true);
}

static void rna_Scene_update_render_engine(Main *bmain)
{
  ED_render_engine_changed(bmain, true);
}

static bool rna_RenderSettings_multiple_engines_get(PointerRNA * /*ptr*/)
{
  return (R_engines.count() > 1);
}

static bool rna_RenderSettings_use_spherical_stereo_get(PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  return BKE_scene_use_spherical_stereo(scene);
}

void rna_Scene_render_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_Scene_world_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Scene *screen = id_cast<Scene *>(ptr->owner_id);

  rna_Scene_render_update(bmain, scene, ptr);
  WM_main_add_notifier(NC_WORLD | ND_WORLD, &screen->id);
  DEG_relations_tag_update(bmain);
}

static void rna_Scene_dynamic_override_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Scene_render_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_Scene_mesh_quality_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
    if (ELEM(ob->type, OB_MESH, OB_CURVES_LEGACY, OB_VOLUME, OB_MBALL)) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }
  }
  FOREACH_SCENE_OBJECT_END;

  rna_Scene_render_update(bmain, scene, ptr);
}

void rna_Scene_freestyle_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

void rna_Scene_use_freestyle_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);

  BKE_ntree_update_tag_id_changed(bmain, &scene->id);
  BKE_ntree_update(*bmain);
}

void rna_Scene_compositor_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
}

static void rna_SceneRenderView_use_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Scene_compositor_update(bmain, scene, ptr);
  rna_Scene_render_output_update(bmain, scene, ptr);
}

void rna_Scene_use_view_map_cache_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
#  ifdef WITH_FREESTYLE
  FRS_free_view_map_cache();
#  endif
}

void rna_ViewLayer_name_set(PointerRNA *ptr, const char *value)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  BKE_view_layer_rename(scene->id.owner_bmain_for_write(), scene, view_layer, value);
}

static void rna_SceneRenderView_name_set(PointerRNA *ptr, const char *value)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  SceneRenderView *rv = static_cast<SceneRenderView *>(ptr->data);
  STRNCPY_UTF8(rv->name, value);
  BLI_uniquename(&scene->r.views,
                 rv,
                 DATA_("RenderView"),
                 '.',
                 offsetof(SceneRenderView, name),
                 sizeof(rv->name));
}

void rna_ViewLayer_override_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  rna_Scene_render_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

void rna_ViewLayer_pass_update(Main *bmain, Scene *activescene, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  ViewLayer *view_layer = nullptr;
  if (ptr->type == RNA_ViewLayer) {
    view_layer = static_cast<ViewLayer *>(ptr->data);
  }
  else if (ptr->type == RNA_AOV) {
    ViewLayerAOV *aov = static_cast<ViewLayerAOV *>(ptr->data);
    view_layer = BKE_view_layer_find_with_aov(scene, aov);
  }
  else if (ptr->type == RNA_Lightgroup) {
    ViewLayerLightgroup *lightgroup = static_cast<ViewLayerLightgroup *>(ptr->data);
    view_layer = BKE_view_layer_find_with_lightgroup(scene, lightgroup);
  }

  if (view_layer) {
    RenderEngineType *engine_type = RE_engines_find(scene->r.engine);
    if (engine_type->update_render_passes) {
      RenderEngine *engine = RE_engine_create(engine_type);
      if (engine) {
        BKE_view_layer_verify_aov(engine, scene, view_layer);
      }
      RE_engine_free(engine);
      engine = nullptr;
    }
  }

  BKE_ntree_update_tag_id_changed(bmain, &scene->id);
  BKE_ntree_update(*bmain);

  rna_Scene_render_update(bmain, activescene, ptr);
}

static std::optional<std::string> rna_ViewLayerEEVEE_path(const PointerRNA *ptr)
{
  const ViewLayerEEVEE *view_layer_eevee = static_cast<ViewLayerEEVEE *>(ptr->data);
  const ViewLayer *view_layer = reinterpret_cast<ViewLayer *>(
      reinterpret_cast<uint8_t *>(const_cast<ViewLayerEEVEE *>(view_layer_eevee)) -
      offsetof(ViewLayer, eevee));
  char rna_path[sizeof(view_layer->name) * 3];

  const size_t view_layer_path_len = rna_ViewLayer_path_buffer_get(view_layer, rna_path);

  STRNCPY(MutableCStr(rna_path).drop_front(view_layer_path_len), ".eevee");

  return rna_path;
}

static void rna_SceneEEVEE_gi_cubemap_resolution_update(Main * /*main*/,
                                                        Scene *scene,
                                                        PointerRNA * /*ptr*/)
{
  /* Tag all light probes to recalc transform. This signals EEVEE to update the light probes. */
  FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
    if (ob->type == OB_LIGHTPROBE) {
      DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM);
    }
  }
  FOREACH_SCENE_OBJECT_END;
}

static void rna_SceneEEVEE_clamp_surface_indirect_update(Main * /*main*/,
                                                         Scene *scene,
                                                         PointerRNA * /*ptr*/)
{
  /* Tag all light probes to recalc transform. This signals EEVEE to update the light probes. */
  FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
    if (ob->type == OB_LIGHTPROBE) {
      DEG_id_tag_update(&ob->id, ID_RECALC_TRANSFORM);
    }
  }
  FOREACH_SCENE_OBJECT_END;

  /* Also tag the world. */
  DEG_id_tag_update(&scene->world->id, ID_RECALC_SHADING);
}

static void rna_SceneEEVEE_shadow_resolution_update(Main * /*bmain*/,
                                                    Scene *scene,
                                                    PointerRNA * /*ptr*/)
{
  FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
    if (ob->type == OB_LAMP) {
      DEG_id_tag_update(&ob->id, ID_RECALC_SHADING);
    }
  }
  FOREACH_SCENE_OBJECT_END;

  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

static std::optional<std::string> rna_SceneRenderView_path(const PointerRNA *ptr)
{
  const SceneRenderView *srv = static_cast<SceneRenderView *>(ptr->data);
  char srv_name_esc[sizeof(srv->name) * 2];
  BLI_str_escape(srv_name_esc, srv->name);
  return fmt::format("render.views[\"{}\"]", srv_name_esc);
}

static bool rna_Scene_use_nodes_get(PointerRNA * /*ptr*/)
{
  /* #use_nodes is deprecated. Always return true for consistency with Materials and World. */
  return true;
}

static void rna_Scene_use_nodes_set(PointerRNA * /*ptr*/, const bool /*use_nodes*/)
{
  /* #use_nodes is deprecated. Setting the property has no effect.
   * Note: Users will get a warning through the RNA deprecation warning, so no need to log a
   * warning here. */
  return;
}

static void rna_Physics_relations_update(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  DEG_relations_tag_update(bmain);
}

static void rna_Physics_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  FOREACH_SCENE_OBJECT_BEGIN (scene, ob) {
    BKE_ptcache_object_reset(scene, ob, PTCACHE_RESET_DEPSGRAPH);
  }
  FOREACH_SCENE_OBJECT_END;

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_Scene_editmesh_select_mode_set(PointerRNA *ptr, const bool *value)
{
  ToolSettings *ts = static_cast<ToolSettings *>(ptr->data);
  const int selectmode = (value[0] ? SCE_SELECT_VERTEX : 0) | (value[1] ? SCE_SELECT_EDGE : 0) |
                         (value[2] ? SCE_SELECT_FACE : 0);

  if (selectmode) {
    ts->selectmode = selectmode;

    /* Update select mode in all the workspaces in mesh edit mode. */
    const Main *bmain = ptr->owner_id->owner_bmain();
    wmWindowManager *wm = bmain->wm.first();
    if (!wm) {
      return;
    }
    for (wmWindow &win : wm->windows) {
      const Scene *scene = WM_window_get_active_scene(&win);
      ViewLayer *view_layer = WM_window_get_active_view_layer(&win);
      if (view_layer) {
        BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
        Object *object = BKE_view_layer_active_object_get(view_layer);
        if (object && object->type == OB_MESH) {
          if (EditMesh *em = BKE_editmesh_from_object(object)) {
            BMesh *bm = BKE_editmesh_bmesh_ensure(object);
            if (em->selectmode != selectmode) {
              EDBM_selectmode_set(em, bm, selectmode);
            }
          }
        }
      }
    }
  }
}

static void rna_Scene_editmesh_select_mode_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  Mesh *mesh = nullptr;

  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *object = BKE_view_layer_active_object_get(view_layer);
  if (object) {
    mesh = BKE_mesh_from_object(object);
    if (mesh && mesh->runtime->edit_mesh == nullptr) {
      mesh = nullptr;
    }
  }

  if (mesh) {
    DEG_id_tag_update(&mesh->id, ID_RECALC_SELECT);
    WM_main_add_notifier(NC_SCENE | ND_TOOLSETTINGS, nullptr);
  }
}

static void rna_Scene_uv_select_mode_update(bContext *C, PointerRNA * /*ptr*/)
{
  /* Makes sure that the UV selection states are consistent with the current UV select mode and
   * sticky mode. */
  ED_uvedit_selectmode_clean_multi(C);
}

static void rna_Scene_uv_select_sync_update(bContext *C, PointerRNA * /*ptr*/)
{
  ED_uvedit_select_sync_multi(C);
}

static void rna_Scene_uv_sticky_select_mode_update(bContext *C, PointerRNA * /*ptr*/)
{
  /* Some changes to sticky select mode require rebuilding. */
  ED_uvedit_sticky_selectmode_update(C);
}

static void object_simplify_update(Scene *scene,
                                   Object *ob,
                                   bool update_normals,
                                   Depsgraph *depsgraph)
{
  ModifierData *md;
  ParticleSystem *psys;

  if ((ob->id.tag & ID_TAG_DOIT) == 0) {
    return;
  }

  ob->id.tag &= ~ID_TAG_DOIT;

  for (md = ob->modifiers.first(); md; md = md->next) {
    if (md->type == eModifierType_Nodes && depsgraph != nullptr) {
      Object *ob_eval = DEG_get_evaluated(depsgraph, ob);
      const bke::GeometrySet *geometry_set = ob_eval->runtime->geometry_set_eval;
      if (geometry_set != nullptr && geometry_set->has_volume()) {
        DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
      }
      continue;
    }
    if (ELEM(
            md->type, eModifierType_Subsurf, eModifierType_Multires, eModifierType_ParticleSystem))
    {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }
  }

  for (psys = ob->particlesystem.first(); psys; psys = psys->next) {
    psys->recalc |= ID_RECALC_PSYS_CHILD;
  }

  if (ob->instance_collection) {
    FOREACH_COLLECTION_OBJECT_RECURSIVE_BEGIN (ob->instance_collection, ob_collection) {
      object_simplify_update(scene, ob_collection, update_normals, depsgraph);
    }
    FOREACH_COLLECTION_OBJECT_RECURSIVE_END;
  }

  if (ob->type == OB_VOLUME) {
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
  }

  if (scene->r.mode & R_SIMPLIFY_NORMALS || update_normals) {
    if (OB_TYPE_IS_GEOMETRY(ob->type)) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }
  }

  if (ob->type == OB_LAMP) {
    DEG_id_tag_update(&ob->id, ID_RECALC_SHADING);
  }
}

static void rna_Scene_simplify_update_impl(Main *bmain,
                                           Scene *sce,
                                           bool update_normals,
                                           Depsgraph *depsgraph)
{
  Scene *sce_iter;
  Base *base;

  BKE_main_id_tag_listbase(&bmain->objects.cast<ID>(), ID_TAG_DOIT, true);
  FOREACH_SCENE_OBJECT_BEGIN (sce, ob) {
    object_simplify_update(sce, ob, update_normals, depsgraph);
  }
  FOREACH_SCENE_OBJECT_END;

  for (SETLOOPER_SET_ONLY(*bmain, sce, sce_iter, base)) {
    object_simplify_update(sce, base->object, update_normals, depsgraph);
  }

  WM_main_add_notifier(NC_GEOM | ND_DATA, nullptr);
  WM_main_add_notifier(NC_OBJECT | ND_DRAW, nullptr);
  DEG_id_tag_update(&sce->id, ID_RECALC_SYNC_TO_EVAL);
}

static void rna_Scene_use_simplify_update(bContext *C, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  Main *bmain = CTX_data_main(C);
  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
  rna_Scene_simplify_update_impl(bmain, scene, false, depsgraph);
}

static void rna_Scene_simplify_volume_update(bContext *C, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  Main *bmain = CTX_data_main(C);
  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
  if (scene->r.mode & R_SIMPLIFY) {
    rna_Scene_simplify_update_impl(bmain, scene, false, depsgraph);
  }
}

static void rna_Scene_simplify_update(Main *bmain, Scene *scene, PointerRNA * /*ptr*/)
{
  if (scene->r.mode & R_SIMPLIFY) {
    rna_Scene_simplify_update_impl(bmain, scene, false, nullptr);
  }
}

static void rna_Scene_use_simplify_normals_update(Main *bmain, Scene *scene, PointerRNA * /*ptr*/)
{
  /* NOTE: Ideally this would just force recalculation of the draw batch cache normals.
   * That's complicated enough to not be worth it here. */
  if (scene->r.mode & R_SIMPLIFY) {
    rna_Scene_simplify_update_impl(bmain, scene, true, nullptr);
  }
}

static void rna_Scene_use_persistent_data_update(Main * /*bmain*/,
                                                 Scene * /*scene*/,
                                                 PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);

  if (!(scene->r.mode & R_PERSISTENT_DATA)) {
    RE_FreePersistentData(scene);
  }
}

/* Scene.transform_orientation_slots */
static void rna_Scene_transform_orientation_slots_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  TransformOrientationSlot *orient_slot = &scene->orientation_slots[0];
  rna_iterator_array_begin(iter,
                           ptr,
                           orient_slot,
                           sizeof(*orient_slot),
                           ARRAY_SIZE(scene->orientation_slots),
                           0,
                           nullptr);
}

static int rna_Scene_transform_orientation_slots_length(PointerRNA * /*ptr*/)
{
  return ARRAY_SIZE((static_cast<Scene *>(nullptr))->orientation_slots);
}

static bool rna_Scene_use_audio_get(PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  return (scene->audio.flag & AUDIO_MUTE) == 0;
}

static void rna_Scene_use_audio_set(PointerRNA *ptr, bool value)
{
  Scene *scene = static_cast<Scene *>(ptr->data);

  if (!value) {
    scene->audio.flag |= AUDIO_MUTE;
  }
  else {
    scene->audio.flag &= ~AUDIO_MUTE;
  }
}

static void rna_Scene_use_audio_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_AUDIO_MUTE);
}

static int rna_Scene_sync_mode_get(PointerRNA *ptr)
{
  Scene *scene = static_cast<Scene *>(ptr->data);
  if (scene->audio.flag & AUDIO_SYNC) {
    return AUDIO_SYNC;
  }
  return scene->flag & SCE_FRAME_DROP;
}

static void rna_Scene_sync_mode_set(PointerRNA *ptr, int value)
{
  Scene *scene = static_cast<Scene *>(ptr->data);

  if (value == AUDIO_SYNC) {
    scene->audio.flag |= AUDIO_SYNC;
  }
  else if (value == SCE_FRAME_DROP) {
    scene->audio.flag &= ~AUDIO_SYNC;
    scene->flag |= SCE_FRAME_DROP;
  }
  else {
    scene->audio.flag &= ~AUDIO_SYNC;
    scene->flag &= ~SCE_FRAME_DROP;
  }
}

static void rna_View3DCursor_rotation_mode_set(PointerRNA *ptr, int value)
{
  View3DCursor *cursor = static_cast<View3DCursor *>(ptr->data);

  /* use API Method for conversions... */
  BKE_rotMode_change_values(cursor->rotation_quaternion,
                            cursor->rotation_euler,
                            cursor->rotation_axis,
                            &cursor->rotation_angle,
                            eRotationModes(cursor->rotation_mode),
                            eRotationModes(value));

  /* finally, set the new rotation type */
  cursor->rotation_mode = value;
}

static void rna_View3DCursor_rotation_axis_angle_get(PointerRNA *ptr, float *value)
{
  View3DCursor *cursor = static_cast<View3DCursor *>(ptr->data);
  value[0] = cursor->rotation_angle;
  copy_v3_v3(&value[1], cursor->rotation_axis);
}

static void rna_View3DCursor_rotation_axis_angle_set(PointerRNA *ptr, const float *value)
{
  View3DCursor *cursor = static_cast<View3DCursor *>(ptr->data);
  cursor->rotation_angle = value[0];
  copy_v3_v3(cursor->rotation_axis, &value[1]);
}

static void rna_View3DCursor_matrix_get(PointerRNA *ptr, float *values)
{
  const View3DCursor *cursor = static_cast<const View3DCursor *>(ptr->data);
  copy_m4_m4(reinterpret_cast<float (*)[4]>(values), cursor->matrix<float4x4>().ptr());
}

static void rna_View3DCursor_matrix_set(PointerRNA *ptr, const float *values)
{
  View3DCursor *cursor = static_cast<View3DCursor *>(ptr->data);
  float unit_mat[4][4];
  normalize_m4_m4(unit_mat, reinterpret_cast<const float (*)[4]>(values));
  cursor->set_matrix(float4x4(unit_mat), false);
}

static std::optional<std::string> rna_TransformOrientationSlot_path(const PointerRNA *ptr)
{
  const Scene *scene = id_cast<Scene *>(ptr->owner_id);
  const TransformOrientationSlot *orientation_slot = static_cast<const TransformOrientationSlot *>(
      ptr->data);

  if (!ELEM(nullptr, scene, orientation_slot)) {
    for (int i = 0; i < ARRAY_SIZE(scene->orientation_slots); i++) {
      if (&scene->orientation_slots[i] == orientation_slot) {
        return fmt::format("transform_orientation_slots[{}]", i);
      }
    }
  }

  /* Should not happen, but in case, just return default path. */
  BLI_assert_unreachable();
  return "transform_orientation_slots[0]";
}

static std::optional<std::string> rna_View3DCursor_path(const PointerRNA * /*ptr*/)
{
  return "cursor";
}

static TimeMarker *rna_TimeLine_add(Scene *scene, const char name[], int frame)
{
  TimeMarker *marker = MEM_new<TimeMarker>("TimeMarker");
  marker->flag = SELECT;
  marker->frame = frame;
  STRNCPY_UTF8(marker->name, name);
  BLI_addtail(&scene->markers, marker);

  WM_main_add_notifier(NC_SCENE | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_ANIMATION | ND_MARKERS, nullptr);

  return marker;
}

static void rna_TimeLine_remove(Scene *scene, ReportList *reports, PointerRNA *marker_ptr)
{
  TimeMarker *marker = static_cast<TimeMarker *>(marker_ptr->data);
  if (BLI_remlink_safe(&scene->markers, marker) == false) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Timeline marker '%s' not found in scene '%s'",
                marker->name,
                scene->id.name + 2);
    return;
  }

  if (marker->camera != nullptr) {
    DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_LISTENER);
  }

  BKE_free_time_marker(*marker, true);
  marker_ptr->invalidate();

  WM_main_add_notifier(NC_SCENE | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_ANIMATION | ND_MARKERS, nullptr);
}

static void rna_TimeLine_clear(Scene *scene)
{
  const bool had_camera_marker = std::any_of(
      scene->markers.begin(), scene->markers.end(), [](const TimeMarker &marker) {
        return marker.camera != nullptr;
      });
  BKE_free_time_markers(scene->markers, true);

  if (had_camera_marker) {
    DEG_id_tag_update(&scene->id, ID_RECALC_AUDIO_LISTENER);
  }

  WM_main_add_notifier(NC_SCENE | ND_MARKERS, nullptr);
  WM_main_add_notifier(NC_ANIMATION | ND_MARKERS, nullptr);
}

static std::optional<std::string> rna_Scene_KeyingSetsAll_path(const PointerRNA * /*ptr*/)
{
  return "keying_sets_all";
}

static KeyingSet *rna_Scene_keying_set_new(Scene *sce,
                                           ReportList *reports,
                                           const char idname[],
                                           const char name[])
{
  KeyingSet *ks = nullptr;

  /* call the API func, and set the active keyingset index */
  ks = BKE_keyingset_add(&sce->keyingsets, idname, name, KEYINGSET_ABSOLUTE, INSERTKEY_NOFLAGS);

  if (ks) {
    sce->active_keyingset = sce->keyingsets.count();
    return ks;
  }
  else {
    BKE_report(reports, RPT_ERROR, "Keying set could not be added");
    return nullptr;
  }
}

static std::optional<std::string> rna_CurvePaintSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.curve_paint_settings";
}

static std::optional<std::string> rna_SequencerToolSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.sequencer_tool_settings";
}

/* generic function to recalc geometry */
static void rna_EditMesh_update(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);

  Vector<Object *> objects = BKE_view_layer_array_from_objects_in_edit_mode_unique_data(
      *bmain, scene, view_layer, CTX_wm_view3d(C));
  for (Object *obedit : objects) {
    Mesh *mesh = BKE_mesh_from_object(obedit);

    DEG_id_tag_update(&mesh->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_GEOM | ND_DATA, mesh);
  }
}

static std::optional<std::string> rna_MeshStatVis_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings.statvis";
}

/* NOTE: without this, when Multi-Paint is activated/deactivated, the colors
 * will not change right away when multiple bones are selected, this function
 * is not for general use and only for the few cases where changing scene
 * settings and NOT for general purpose updates, possibly this should be
 * given its own notifier. */
static void rna_Scene_update_active_object_data(bContext *C, PointerRNA * /*ptr*/)
{
  const Main *bmain = CTX_data_main(C);
  const Scene *scene = CTX_data_scene(C);
  ViewLayer *view_layer = CTX_data_view_layer(C);
  BKE_view_layer_synced_ensure(*bmain, scene, view_layer);
  Object *ob = BKE_view_layer_active_object_get(view_layer);

  if (ob) {
    DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    WM_main_add_notifier(NC_OBJECT | ND_DRAW, &ob->id);
  }
}

static void rna_SceneCamera_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  Object *camera = scene->camera;

  seq::cache_cleanup(scene, seq::CacheCleanup::SourceImage | seq::CacheCleanup::FinalAndIntra);

  if (camera && (camera->type == OB_CAMERA)) {
    DEG_id_tag_update(&camera->id, ID_RECALC_GEOMETRY);
  }
}

static void rna_SceneSequencer_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  seq::cache_cleanup(id_cast<Scene *>(ptr->owner_id), seq::CacheCleanup::FinalAndIntra);
}

static std::optional<std::string> rna_ToolSettings_path(const PointerRNA * /*ptr*/)
{
  return "tool_settings";
}

PointerRNA rna_FreestyleLineSet_linestyle_get(PointerRNA *ptr)
{
  FreestyleLineSet *lineset = static_cast<FreestyleLineSet *>(ptr->data);

  return RNA_id_pointer_create(reinterpret_cast<ID *>(lineset->linestyle));
}

void rna_FreestyleLineSet_linestyle_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  FreestyleLineSet *lineset = static_cast<FreestyleLineSet *>(ptr->data);

  if (lineset->linestyle) {
    id_us_min(&lineset->linestyle->id);
  }
  lineset->linestyle = static_cast<FreestyleLineStyle *>(value.data);
  id_us_plus(&lineset->linestyle->id);
}

FreestyleLineSet *rna_FreestyleSettings_lineset_add(ID *id,
                                                    FreestyleSettings *config,
                                                    Main *bmain,
                                                    const char *name)
{
  Scene *scene = id_cast<Scene *>(id);
  FreestyleLineSet *lineset = BKE_freestyle_lineset_add(
      bmain, reinterpret_cast<FreestyleConfig *>(config), name);

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);

  return lineset;
}

void rna_FreestyleSettings_lineset_remove(ID *id,
                                          FreestyleSettings *config,
                                          ReportList *reports,
                                          PointerRNA *lineset_ptr)
{
  FreestyleLineSet *lineset = static_cast<FreestyleLineSet *>(lineset_ptr->data);
  Scene *scene = id_cast<Scene *>(id);

  if (!BKE_freestyle_lineset_delete(reinterpret_cast<FreestyleConfig *>(config), lineset)) {
    BKE_reportf(reports, RPT_ERROR, "Line set '%s' could not be removed", lineset->name);
    return;
  }

  lineset_ptr->invalidate();

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);
}

PointerRNA rna_FreestyleSettings_active_lineset_get(PointerRNA *ptr)
{
  FreestyleConfig *config = static_cast<FreestyleConfig *>(ptr->data);
  FreestyleLineSet *lineset = BKE_freestyle_lineset_get_active(config);
  return RNA_pointer_create_with_parent(*ptr, RNA_FreestyleLineSet, lineset);
}

void rna_FreestyleSettings_active_lineset_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  FreestyleConfig *config = static_cast<FreestyleConfig *>(ptr->data);

  *min = 0;
  *max = max_ii(0, config->linesets.count() - 1);
}

int rna_FreestyleSettings_active_lineset_index_get(PointerRNA *ptr)
{
  FreestyleConfig *config = static_cast<FreestyleConfig *>(ptr->data);
  return BKE_freestyle_lineset_get_active_index(config);
}

void rna_FreestyleSettings_active_lineset_index_set(PointerRNA *ptr, int value)
{
  FreestyleConfig *config = static_cast<FreestyleConfig *>(ptr->data);
  BKE_freestyle_lineset_set_active_index(config, value);
}

FreestyleModuleConfig *rna_FreestyleSettings_module_add(ID *id, FreestyleSettings *config)
{
  Scene *scene = id_cast<Scene *>(id);
  FreestyleModuleConfig *module = BKE_freestyle_module_add(
      reinterpret_cast<FreestyleConfig *>(config));

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);

  return module;
}

void rna_FreestyleSettings_module_remove(ID *id,
                                         FreestyleSettings *config,
                                         ReportList *reports,
                                         PointerRNA *module_ptr)
{
  Scene *scene = id_cast<Scene *>(id);
  FreestyleModuleConfig *module = static_cast<FreestyleModuleConfig *>(module_ptr->data);

  if (!BKE_freestyle_module_delete(reinterpret_cast<FreestyleConfig *>(config), module)) {
    if (module->script) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Style module '%s' could not be removed",
                  module->script->id.name + 2);
    }
    else {
      BKE_report(reports, RPT_ERROR, "Style module could not be removed");
    }
    return;
  }

  module_ptr->invalidate();

  DEG_id_tag_update(&scene->id, ID_RECALC_SYNC_TO_EVAL);
  WM_main_add_notifier(NC_SCENE | ND_RENDER_OPTIONS, nullptr);
}

static void rna_Stereo3dFormat_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  ID *id = ptr->owner_id;

  if (id && GS(id->name) == ID_IM) {
    Image *ima = id_cast<Image *>(id);
    ImBuf *ibuf;
    void *lock;

    if (!BKE_image_is_stereo(ima)) {
      return;
    }

    ibuf = BKE_image_acquire_ibuf(ima, nullptr, &lock);

    if (ibuf) {
      BKE_image_signal(bmain, ima, nullptr, IMA_SIGNAL_FREE);
    }
    BKE_image_release_ibuf(ima, ibuf, lock);
  }
  else if (id && GS(id->name) == ID_SCE) {
    Scene *scene = id_cast<Scene *>(id);
    Editing *ed = seq::editing_get(scene);

    if (ed == nullptr) {
      return;
    }

    seq::foreach_strip(&ed->seqbase, [&](Strip *strip) {
      /* Compare pointers until we find the strip that just changed. */
      if (strip->stereo3d_format != ptr->data) {
        return true;
      }
      seq::relations_invalidate_cache_raw(scene, strip);
      return false;
    });
  }
}

static ViewLayer *rna_ViewLayer_new(ID *id, Scene * /*sce*/, Main *bmain, const char *name)
{
  Scene *scene = id_cast<Scene *>(id);
  ViewLayer *view_layer = BKE_view_layer_add(bmain, scene, name, nullptr, VIEWLAYER_ADD_NEW);

  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_SCENE | ND_LAYER, nullptr);

  return view_layer;
}

static void rna_ViewLayer_remove(
    ID *id, Scene * /*sce*/, Main *bmain, ReportList *reports, PointerRNA *sl_ptr)
{
  Scene *scene = id_cast<Scene *>(id);
  ViewLayer *view_layer = static_cast<ViewLayer *>(sl_ptr->data);

  if (ED_scene_view_layer_delete(bmain, scene, view_layer, reports)) {
    sl_ptr->invalidate();
  }
}

static void rna_ViewLayer_move(
    ID *id, Scene * /*sce*/, Main *bmain, ReportList *reports, int from, int to)
{
  if (from == to) {
    return;
  }

  Scene *scene = id_cast<Scene *>(id);

  if (!BLI_listbase_move_index(&scene->view_layers, from, to)) {
    BKE_reportf(reports, RPT_ERROR, "Could not move layer from index '%d' to '%d'", from, to);
    return;
  }

  DEG_id_tag_update(&scene->id, ID_RECALC_BASE_FLAGS);
  DEG_relations_tag_update(bmain);
  WM_main_add_notifier(NC_SCENE | ND_LAYER, nullptr);
}

void rna_ViewLayer_active_aov_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);

  *min = 0;
  *max = max_ii(0, view_layer->aovs.count() - 1);
}

int rna_ViewLayer_active_aov_index_get(PointerRNA *ptr)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  return BLI_findindex(&view_layer->aovs, view_layer->active_aov);
}

void rna_ViewLayer_active_aov_index_set(PointerRNA *ptr, int value)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  ViewLayerAOV *aov = static_cast<ViewLayerAOV *>(BLI_findlink(&view_layer->aovs, value));
  view_layer->active_aov = aov;
}

void rna_ViewLayer_active_lightgroup_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);

  *min = 0;
  *max = max_ii(0, view_layer->lightgroups.count() - 1);
}

int rna_ViewLayer_active_lightgroup_index_get(PointerRNA *ptr)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  return BLI_findindex(&view_layer->lightgroups, view_layer->active_lightgroup);
}

void rna_ViewLayer_active_lightgroup_index_set(PointerRNA *ptr, int value)
{
  ViewLayer *view_layer = static_cast<ViewLayer *>(ptr->data);
  ViewLayerLightgroup *lightgroup = static_cast<ViewLayerLightgroup *>(
      BLI_findlink(&view_layer->lightgroups, value));
  view_layer->active_lightgroup = lightgroup;
}

static void rna_ViewLayerLightgroup_name_get(PointerRNA *ptr, char *value)
{
  ViewLayerLightgroup *lightgroup = static_cast<ViewLayerLightgroup *>(ptr->data);
  strcpy(value, lightgroup->name);
}

static int rna_ViewLayerLightgroup_name_length(PointerRNA *ptr)
{
  ViewLayerLightgroup *lightgroup = static_cast<ViewLayerLightgroup *>(ptr->data);
  return strlen(lightgroup->name);
}

static void rna_ViewLayerLightgroup_name_set(PointerRNA *ptr, const char *value)
{
  ViewLayerLightgroup *lightgroup = static_cast<ViewLayerLightgroup *>(ptr->data);
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  ViewLayer *view_layer = BKE_view_layer_find_with_lightgroup(scene, lightgroup);

  BKE_view_layer_rename_lightgroup(scene, view_layer, lightgroup, value);
}

/* Fake value, used internally (not saved to DNA). */
#  define V3D_ORIENT_DEFAULT -1

static int rna_TransformOrientationSlot_type_get(PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  TransformOrientationSlot *orient_slot = static_cast<TransformOrientationSlot *>(ptr->data);
  if (orient_slot != &scene->orientation_slots[SCE_ORIENT_DEFAULT]) {
    if ((orient_slot->flag & SELECT) == 0) {
      return V3D_ORIENT_DEFAULT;
    }
  }
  return BKE_scene_orientation_slot_get_index(orient_slot);
}

void rna_TransformOrientationSlot_type_set(PointerRNA *ptr, int value)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  TransformOrientationSlot *orient_slot = static_cast<TransformOrientationSlot *>(ptr->data);

  if (orient_slot != &scene->orientation_slots[SCE_ORIENT_DEFAULT]) {
    if (value == V3D_ORIENT_DEFAULT) {
      orient_slot->flag &= ~SELECT;
      return;
    }
    else {
      orient_slot->flag |= SELECT;
    }
  }

  BKE_scene_orientation_slot_set_index(orient_slot, value);
}

static PointerRNA rna_TransformOrientationSlot_get(PointerRNA *ptr)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  TransformOrientationSlot *orient_slot = static_cast<TransformOrientationSlot *>(ptr->data);
  TransformOrientation *orientation;
  if (orient_slot->type < V3D_ORIENT_CUSTOM) {
    orientation = nullptr;
  }
  else {
    orientation = BKE_scene_transform_orientation_find(scene, orient_slot->index_custom);
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_TransformOrientation, orientation);
}

static Span<EnumPropertyItem> rna_TransformOrientation_impl_itemf(
    Scene *scene, const bool include_default, Vector<EnumPropertyItem> &r_items)
{
  EnumPropertyItem tmp = {0, "", 0, "", ""};
  int i = V3D_ORIENT_CUSTOM;

  if (include_default) {
    tmp.identifier = "DEFAULT";
    tmp.name = N_("Default");
    tmp.description = N_("Use the scene orientation");
    tmp.value = V3D_ORIENT_DEFAULT;
    tmp.icon = ICON_OBJECT_ORIGIN;
    r_items.append(tmp);
    tmp.icon = 0;

    RNA_enum_item_add_separator(r_items);
  }

  r_items.extend(rna_enum_transform_orientation_items);

  const ListBaseT<TransformOrientation> *transform_orientations = scene ?
                                                                      &scene->transform_spaces :
                                                                      nullptr;

  if (transform_orientations && (transform_orientations->is_empty() == false)) {
    RNA_enum_item_add_separator(r_items);

    for (TransformOrientation &ts : *transform_orientations) {
      tmp.identifier = ts.name;
      tmp.name = ts.name;
      tmp.value = i++;
      r_items.append(tmp);
    }
  }

  return r_items;
}
Span<EnumPropertyItem> rna_TransformOrientation_itemf(bContext *C,
                                                      PointerRNA *ptr,
                                                      PropertyRNA * /*prop*/,
                                                      Vector<EnumPropertyItem> &r_items)
{
  if (C == nullptr) {
    return rna_enum_transform_orientation_items;
  }

  Scene *scene;
  if (ptr->owner_id && (GS(ptr->owner_id->name) == ID_SCE)) {
    scene = id_cast<Scene *>(ptr->owner_id);
  }
  else {
    scene = CTX_data_scene(C);
  }
  return rna_TransformOrientation_impl_itemf(scene, false, r_items);
}

Span<EnumPropertyItem> rna_TransformOrientation_with_scene_itemf(bContext *C,
                                                                 PointerRNA *ptr,
                                                                 PropertyRNA * /*prop*/,
                                                                 Vector<EnumPropertyItem> &r_items)
{
  if (C == nullptr) {
    return rna_enum_transform_orientation_items;
  }

  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  TransformOrientationSlot *orient_slot = static_cast<TransformOrientationSlot *>(ptr->data);
  bool include_default = (orient_slot != &scene->orientation_slots[SCE_ORIENT_DEFAULT]);
  return rna_TransformOrientation_impl_itemf(scene, include_default, r_items);
}

#  undef V3D_ORIENT_DEFAULT

static Span<EnumPropertyItem> rna_UnitSettings_itemf_wrapper(const int system,
                                                             const int type,
                                                             Vector<EnumPropertyItem> &r_items)
{
  const void *usys;
  int len;
  BKE_unit_system_get(system, type, &usys, &len);

  EnumPropertyItem adaptive = {0};
  adaptive.identifier = "ADAPTIVE";
  adaptive.name = N_("Adaptive");
  adaptive.value = USER_UNIT_ADAPTIVE;
  r_items.append(adaptive);

  for (int i = 0; i < len; i++) {
    if (!BKE_unit_is_suppressed(usys, i)) {
      EnumPropertyItem tmp = {0};
      tmp.identifier = BKE_unit_identifier_get(usys, i);
      tmp.name = BKE_unit_display_name_get(usys, i);
      tmp.value = i;
      r_items.append(tmp);
    }
  }

  return r_items;
}

Span<EnumPropertyItem> rna_UnitSettings_length_unit_itemf(bContext * /*C*/,
                                                          PointerRNA *ptr,
                                                          PropertyRNA * /*prop*/,
                                                          Vector<EnumPropertyItem> &r_items)
{
  const UnitSettings *units = static_cast<const UnitSettings *>(ptr->data);
  return rna_UnitSettings_itemf_wrapper(units->system, B_UNIT_LENGTH, r_items);
}

Span<EnumPropertyItem> rna_UnitSettings_mass_unit_itemf(bContext * /*C*/,
                                                        PointerRNA *ptr,
                                                        PropertyRNA * /*prop*/,
                                                        Vector<EnumPropertyItem> &r_items)
{
  const UnitSettings *units = static_cast<const UnitSettings *>(ptr->data);
  return rna_UnitSettings_itemf_wrapper(units->system, B_UNIT_MASS, r_items);
}

Span<EnumPropertyItem> rna_UnitSettings_time_unit_itemf(bContext * /*C*/,
                                                        PointerRNA *ptr,
                                                        PropertyRNA * /*prop*/,
                                                        Vector<EnumPropertyItem> &r_items)
{
  const UnitSettings *units = static_cast<const UnitSettings *>(ptr->data);
  return rna_UnitSettings_itemf_wrapper(units->system, B_UNIT_TIME, r_items);
}

Span<EnumPropertyItem> rna_UnitSettings_temperature_unit_itemf(bContext * /*C*/,
                                                               PointerRNA *ptr,
                                                               PropertyRNA * /*prop*/,
                                                               Vector<EnumPropertyItem> &r_items)
{
  const UnitSettings *units = static_cast<const UnitSettings *>(ptr->data);
  return rna_UnitSettings_itemf_wrapper(units->system, B_UNIT_TEMPERATURE, r_items);
}

static void rna_UnitSettings_system_update(Main * /*bmain*/, Scene *scene, PointerRNA * /*ptr*/)
{
  UnitSettings *unit = &scene->unit;
  if (unit->system == USER_UNIT_NONE) {
    unit->length_unit = USER_UNIT_ADAPTIVE;
    unit->mass_unit = USER_UNIT_ADAPTIVE;
  }
  else {
    unit->length_unit = BKE_unit_base_of_type_get(unit->system, B_UNIT_LENGTH);
    unit->mass_unit = BKE_unit_base_of_type_get(unit->system, B_UNIT_MASS);
  }
}

static std::optional<std::string> rna_UnitSettings_path(const PointerRNA * /*ptr*/)
{
  return "unit_settings";
}

static std::optional<std::string> rna_FFmpegSettings_path(const PointerRNA * /*ptr*/)
{
  return "render.ffmpeg";
}

#  ifdef WITH_FFMPEG
static bool rna_FFmpegSettings_hardware_encoder_available_get(PointerRNA *ptr)
{
  const ID *id = ptr->owner_id;
  if (id == nullptr || GS(id->name) != ID_SCE) {
    return false;
  }
  const Scene *scene = id_cast<const Scene *>(id);
  return MOV_hardware_encoder_available(scene->r);
}

/* FFMpeg Codec setting update hook. */
static void rna_FFmpegSettings_codec_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  FFMpegCodecData *codec_data = (FFMpegCodecData *)ptr->data;
  if (!MOV_codec_supports_crf(codec_data->codec_id_get())) {
    /* Constant Rate Factor (CRF) setting is only available for some codecs. Change encoder quality
     * mode to CBR for others. */
    codec_data->constant_rate_factor = FFM_CRF_NONE;
  }

  /* Ensure valid color depth when changing the codec. */
  const ID *id = ptr->owner_id;
  const bool is_render = (id && GS(id->name) == ID_SCE);
  if (is_render) {
    Scene *scene = (Scene *)ptr->owner_id;
    const eImageFormatDepth valid_depths = BKE_imtype_valid_depths_with_video(
        scene->r.im_format.imtype, id);
    if ((scene->r.im_format.depth & valid_depths) == 0) {
      scene->r.im_format.depth = BKE_imtype_first_valid_depth(valid_depths);
    }
  }
}
#  endif

static std::optional<std::string> rna_SceneCompositorEffect_path(const PointerRNA *ptr)
{
  SceneCompositorEffect *effect = ptr->data_as<SceneCompositorEffect>();
  const std::string escaped_effect_name = BLI_str_escape(effect->name);
  return fmt::format("compositor_effects[\"{}\"]", escaped_effect_name);
}

static void rna_SceneCompositorEffect_name_set(PointerRNA *ptr, const char *value)
{
  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  SceneCompositorEffect *effect = ptr->data_as<SceneCompositorEffect>();
  bke::compositor::rename_effect(*scene, *effect, value);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
}

static void rna_SceneCompositorEffect_is_active_set(PointerRNA *ptr, bool is_active)
{
  /* We only support setting an effect as active, since we always need an active effect. */
  if (!is_active) {
    return;
  }

  Scene *scene = id_cast<Scene *>(ptr->owner_id);
  SceneCompositorEffect *effect = ptr->data_as<SceneCompositorEffect>();
  bke::compositor::set_active_effect(*scene, *effect);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
}

static bool rna_SceneCompositorEffect_node_group_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  const bNodeTree *node_tree = value.data_as<bNodeTree>();
  if (node_tree->type != NTREE_COMPOSIT) {
    return false;
  }
  if (node_tree->compositor_node_asset_traits) {
    if ((node_tree->compositor_node_asset_traits->flag & COMPOSIT_NODE_ASSET_SCENE_EFFECT) == 0) {
      return false;
    }
  }
  return true;
}

static void rna_SceneCompositorEffect_node_group_update(Main *bmain,
                                                        Scene * /*scene*/,
                                                        PointerRNA *effect_ptr)
{
  Scene *scene = id_cast<Scene *>(effect_ptr->owner_id);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);

  SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  bke::compositor::update_effect_node_group_interface(*bmain, *scene, *effect);
}

static SceneCompositorEffect *rna_SceneCompositorEffects_new(ID *scene_id, const char *name)
{
  Scene *scene = id_cast<Scene *>(scene_id);
  SceneCompositorEffect &effect = bke::compositor::new_effect(*scene, name);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
  return &effect;
}

static void rna_SceneCompositorEffects_remove(ID *scene_id,
                                              Main *bmain,
                                              ReportList *reports,
                                              PointerRNA *effect_ptr)
{
  Scene *scene = id_cast<Scene *>(scene_id);
  SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  if (BLI_findindex(&scene->compositor_effects, effect) == -1) {
    BKE_report(reports, RPT_ERROR, "Effect was not found in the stack");
    return;
  }
  bke::compositor::remove_effect(*scene, *effect);
  effect_ptr->invalidate();

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
}

static void rna_SceneCompositorEffects_clear(ID *scene_id, Main *bmain)
{
  Scene *scene = id_cast<Scene *>(scene_id);
  bke::compositor::clear_effects(*scene);

  DEG_relations_tag_update(bmain);
  DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
  WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
}

static PointerRNA rna_SceneCompositorEffects_active_get(PointerRNA *ptr)
{
  const Scene *scene = ptr->data_as<Scene>();
  SceneCompositorEffect *effect = bke::compositor::get_active_effect(*scene);
  return RNA_pointer_create_with_parent(*ptr, RNA_SceneCompositorEffect, effect);
}

static void rna_SceneCompositorEffects_active_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  Scene *scene = ptr->data_as<Scene>();
  SceneCompositorEffect *effect = value.data_as<SceneCompositorEffect>();
  bke::compositor::set_active_effect(*scene, *effect);

  if (bke::compositor::is_effect_enabled(*effect, bke::compositor::ExecutionMode::Preview)) {
    DEG_id_tag_update(&scene->id, ID_RECALC_COMPOSITOR);
    WM_main_add_notifier(NC_SCENE | ND_COMPO_RESULT, scene);
  }
}

static StructRNA *rna_SceneCompositorEffectProperties_refine(PointerRNA *effect_ptr)
{
  SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  if (!effect->node_group || ID_MISSING(effect->node_group)) {
    return RNA_SceneCompositorEffectPropertiesEmpty;
  }
  if (!effect->node_group->runtime->scene_compositor_effect_srna_data) {
    return RNA_SceneCompositorEffectPropertiesEmpty;
  }
  return effect->node_group->runtime->scene_compositor_effect_srna_data->properties_struct;
}

static std::optional<std::string> rna_SceneCompositorEffectProperties_path(
    const PointerRNA *effect_ptr)
{
  const SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  return fmt::format("compositor_effects[\"{}\"].properties", BLI_str_escape(effect->name));
}

static IDProperty **rna_SceneCompositorEffect_idprops(PointerRNA *effect_ptr)
{
  SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  return &effect->system_properties;
}

static PointerRNA rna_SceneCompositorEffectProperties_get(PointerRNA *effect_ptr)
{
  SceneCompositorEffect *effect = effect_ptr->data_as<SceneCompositorEffect>();
  if (!effect->node_group) {
    return {};
  }
  return RNA_pointer_create_with_parent(*effect_ptr, RNA_SceneCompositorEffectProperties, effect);
}

}  // namespace blender

#else

namespace blender {

/* Grease Pencil Interpolation tool settings */
static void rna_def_gpencil_interpolate(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GPencilInterpolateSettings");
  srna.sdna("GP_Interpolate_Settings")
      .label("Grease Pencil Interpolate Settings")
      .description("Settings for Grease Pencil interpolation tools")
      .undo(false);

  /* Custom curve-map. */
  srna.add_pointer("interpolation_curve")
      .sdna("custom_ipo")
      .struct_type("CurveMapping")
      .label("Interpolation Curve")
      .description(
          "Custom curve to control 'sequence' interpolation between Grease Pencil frames");
}

static void rna_def_transform_orientation(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TransformOrientation");

  srna.add_float_array("matrix", {3, 3}, PROP_MATRIX).sdna("mat").update(NC_SCENE | ND_TRANSFORM);

  srna.add_string("name")
      .name_property()
      .label("Name")
      .description("Name of the custom transform orientation")
      .update(NC_SCENE | ND_TRANSFORM);
}

static void rna_def_transform_orientation_slot(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TransformOrientationSlot");
  srna.sdna("TransformOrientationSlot")
      .path_func("rna_TransformOrientationSlot_path")
      .label("Orientation Slot");

  /* Orientations */
  srna.add_enum("type")
      .items(rna_enum_transform_orientation_items)
      .funcs("rna_TransformOrientationSlot_type_get",
             "rna_TransformOrientationSlot_type_set",
             "rna_TransformOrientation_with_scene_itemf")
      .label("Orientation")
      .description("Transformation orientation")
      .update(NC_SCENE | ND_TRANSFORM);

  srna.add_pointer("custom_orientation")
      .struct_type("TransformOrientation")
      .funcs("rna_TransformOrientationSlot_get")
      .label("Current Transform Orientation");

  /* flag */
  srna.add_bool("use")
      .sdna("flag", SELECT)
      .label("Use")
      .description("Use scene orientation instead of a custom setting")
      .update(NC_SCENE | ND_TOOLSETTINGS);
}

static void rna_def_view3d_cursor(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "View3DCursor");
  srna.sdna("View3DCursor")
      .path_func("rna_View3DCursor_path")
      .label("3D Cursor")
      .icon(ICON_CURSOR)
      .undo(false);

  srna.add_float_array("location", 3, PROP_XYZ_LENGTH)
      .animatable(false)
      .sdna("location")
      .label("Location")
      .soft_range(-10000.0, 10000.0)
      .precision(4)
      .update(NC_WINDOW);

  srna.add_float_array("rotation_quaternion", 4, PROP_QUATERNION)
      .animatable(false)
      .sdna("rotation_quaternion")
      .label("Quaternion Rotation")
      .description("Rotation in quaternions (keep normalized)")
      .update(NC_WINDOW);

  srna.add_float_array("rotation_axis_angle", 4, PROP_AXISANGLE)
      .animatable(false)
      .funcs("rna_View3DCursor_rotation_axis_angle_get",
             "rna_View3DCursor_rotation_axis_angle_set")
      .default_value(rna_default_axis_angle)
      .label("Axis-Angle Rotation")
      .description("Angle of Rotation for Axis-Angle rotation representation")
      .update(NC_WINDOW);

  srna.add_float_array("rotation_euler", 3, PROP_EULER)
      .animatable(false)
      .sdna("rotation_euler")
      .label("Euler Rotation")
      .description("3D rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update(NC_WINDOW);

  srna.add_enum("rotation_mode")
      .animatable(false)
      .sdna("rotation_mode")
      .items(rna_enum_object_rotation_mode_items)
      .funcs(nullptr, "rna_View3DCursor_rotation_mode_set")
      .label("Rotation Mode")
      /* This description is shared by other "rotation_mode" properties. */
      .description("The kind of rotation to apply, values from other rotation modes are not used")
      .update(NC_WINDOW);

  /* Matrix access to avoid having to check current rotation mode. */
  srna.add_float_array("matrix", {4, 4}, PROP_MATRIX)
      .py_copy() /* no reference to original data */
      .label("Transform Matrix")
      .description("Matrix combining location and rotation of the cursor")
      .funcs("rna_View3DCursor_matrix_get", "rna_View3DCursor_matrix_set")
      .update(NC_WINDOW);
}

static void rna_def_tool_settings(BlenderRNA *brna)
{
  /* the construction of this enum is quite special - everything is stored as bitflags,
   * with 1st position only for on/off (and exposed as boolean), while others are mutually
   * exclusive options but which will only have any effect when autokey is enabled
   */
  static const EnumPropertyItem auto_key_items[] = {
      {AUTOKEY_MODE_NORMAL & ~AUTOKEY_ON, "ADD_REPLACE_KEYS", 0, "Add & Replace", ""},
      {AUTOKEY_MODE_EDITKEYS & ~AUTOKEY_ON, "REPLACE_KEYS", 0, "Replace", ""},
  };

  static const EnumPropertyItem draw_groupuser_items[] = {
      {OB_DRAW_GROUPUSER_NONE, "NONE", 0, "None", ""},
      {OB_DRAW_GROUPUSER_ACTIVE,
       "ACTIVE",
       0,
       "Active",
       "Show vertices with no weights in the active group"},
      {OB_DRAW_GROUPUSER_ALL, "ALL", 0, "All", "Show vertices with no weights in any group"},
  };

  static const EnumPropertyItem vertex_group_select_items[] = {
      {WT_VGROUP_ALL, "ALL", 0, "All", "All Vertex Groups"},
      {WT_VGROUP_BONE_DEFORM,
       "BONE_DEFORM",
       0,
       "Deform",
       "Vertex Groups assigned to Deform Bones"},
      {WT_VGROUP_BONE_DEFORM_OFF,
       "OTHER_DEFORM",
       0,
       "Other",
       "Vertex Groups assigned to non Deform Bones"},
  };

  static const EnumPropertyItem gpencil_stroke_placement_items[] = {
      {GP_PROJECT_VIEWSPACE,
       "ORIGIN",
       ICON_OBJECT_ORIGIN,
       "Origin",
       "Draw stroke at Object origin"},
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_CURSOR,
       "CURSOR",
       ICON_PIVOT_CURSOR,
       "3D Cursor",
       "Draw stroke at 3D cursor location"},
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_DEPTH_VIEW,
       "SURFACE",
       ICON_SNAP_FACE,
       "Surface",
       "Stick stroke to surfaces"},
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_DEPTH_STROKE,
       "STROKE",
       ICON_STROKE,
       "Stroke",
       "Stick stroke to other strokes"},
  };

  static const EnumPropertyItem gpencil_stroke_snap_items[] = {
      {0, "NONE", 0, "All Points", "Snap to all points"},
      {GP_PROJECT_DEPTH_STROKE_ENDPOINTS,
       "ENDS",
       0,
       "End Points",
       "Snap to first and last points and interpolate"},
      {GP_PROJECT_DEPTH_STROKE_FIRST, "FIRST", 0, "First Point", "Snap to first point"},
  };

  static const EnumPropertyItem annotation_stroke_placement_view2d_items[] = {
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_CURSOR,
       "IMAGE",
       ICON_IMAGE_DATA,
       "Image",
       "Stick stroke to the image"},
      /* Weird, GP_PROJECT_VIEWALIGN is inverted. */
      {0, "VIEW", ICON_RESTRICT_VIEW_ON, "View", "Stick stroke to the view"},
  };

  static const EnumPropertyItem annotation_stroke_placement_view3d_items[] = {
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_CURSOR,
       "CURSOR",
       ICON_PIVOT_CURSOR,
       "3D Cursor",
       "Draw stroke at 3D cursor location"},
      /* Weird, GP_PROJECT_VIEWALIGN is inverted. */
      {0, "VIEW", ICON_RESTRICT_VIEW_ON, "View", "Stick stroke to the view"},
      {GP_PROJECT_VIEWSPACE | GP_PROJECT_DEPTH_VIEW,
       "SURFACE",
       ICON_FACESEL,
       "Surface",
       "Stick stroke to surfaces"},
  };

  static const EnumPropertyItem uv_sticky_mode_items[] = {
      {UV_STICKY_DISABLE,
       "DISABLED",
       ICON_STICKY_UVS_DISABLE,
       "Disabled",
       "Sticky vertex selection disabled"},
      {UV_STICKY_LOCATION,
       "SHARED_LOCATION",
       ICON_STICKY_UVS_LOC,
       "Shared Location",
       "Select UVs that are at the same location and share a mesh vertex"},
      {UV_STICKY_VERT,
       "SHARED_VERTEX",
       ICON_STICKY_UVS_VERT,
       "Shared Vertex",
       "Select UVs that share a mesh vertex, whether or not they are at the same location"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ToolSettings");
  srna.path_func("rna_ToolSettings_path")
      .label("Tool Settings")
      /*
       * `STRUCT_UNDO` only applies to the top level attributes and not nested structs, any struct
       * contained within the `ToolSettings` struct should also clear this flag to avoid pushing
       * empty undo steps.
       */
      .undo(false);

  srna.add_pointer("sculpt").struct_type("Sculpt").label("Sculpt");

  srna.add_pointer("curves_sculpt").struct_type("CurvesSculpt").label("Curves Sculpt");

  srna.add_bool("use_auto_normalize")
      .context_update()
      .deg_sync_only()
      .sdna("auto_normalize", 1)
      .label("Weight Paint Auto-Normalize")
      .description(
          "Ensure all bone-deforming vertex groups add up "
          "to 1.0 while weight painting or assigning to vertices")
      .update("rna_Scene_update_active_object_data");

  srna.add_bool("use_lock_relative")
      .context_update()
      .deg_sync_only()
      .sdna("wpaint_lock_relative", 1)
      .label("Weight Paint Lock-Relative")
      .description(
          "Display bone-deforming groups as if all locked deform groups "
          "were deleted, and the remaining ones were re-normalized")
      .update("rna_Scene_update_active_object_data");

  srna.add_bool("use_multipaint")
      .context_update()
      .deg_sync_only()
      .sdna("multipaint", 1)
      .label("Weight Paint Multi-Paint")
      .description(
          "Paint across the weights of all selected bones, "
          "maintaining their relative influence")
      .update("rna_Scene_update_active_object_data");

  srna.add_enum("vertex_group_user")
      .context_update()
      .deg_sync_only()
      .sdna("weightuser")
      .items(draw_groupuser_items)
      .default_value(OB_DRAW_GROUPUSER_ACTIVE)
      .label("Mask Non-Group Vertices")
      .description("Display unweighted vertices")
      .update("rna_Scene_update_active_object_data");

  srna.add_enum("vertex_group_subset")
      .context_update()
      .deg_sync_only()
      .sdna("vgroupsubset")
      .items(vertex_group_select_items)
      .label("Subset")
      .description("Filter Vertex groups for Display")
      .update("rna_Scene_update_active_object_data");

  srna.add_pointer("vertex_paint").sdna("vpaint").label("Vertex Paint");

  srna.add_pointer("weight_paint").sdna("wpaint").label("Weight Paint");

  srna.add_pointer("image_paint").never_null().sdna("imapaint").label("Image Paint");

  srna.add_pointer("paint_mode").never_null().sdna("paint_mode").label("Paint Mode");

  srna.add_pointer("uv_sculpt").never_null().sdna("uvsculpt").label("UV Sculpt");

  srna.add_pointer("gpencil_paint").sdna("gp_paint").label("Grease Pencil Paint");

  srna.add_pointer("gpencil_vertex_paint")
      .sdna("gp_vertexpaint")
      .label("Grease Pencil Vertex Paint");

  srna.add_pointer("gpencil_sculpt_paint")
      .sdna("gp_sculptpaint")
      .label("Grease Pencil Sculpt Paint");

  srna.add_pointer("gpencil_weight_paint")
      .sdna("gp_weightpaint")
      .label("Grease Pencil Weight Paint");

  srna.add_pointer("particle_edit").never_null().sdna("particle").label("Particle Edit");

  srna.add_bool("uv_sculpt_lock_borders")
      .sdna("uv_sculpt_settings", UV_SCULPT_LOCK_BORDERS)
      .deg_sync_only()
      .label("Lock Borders")
      .description("Disable editing of boundary edges");

  srna.add_bool("uv_sculpt_all_islands")
      .sdna("uv_sculpt_settings", UV_SCULPT_ALL_ISLANDS)
      .deg_sync_only()
      .label("Sculpt All Islands")
      .description("Brush operates on all islands");

  srna.add_bool("lock_object_mode")
      .sdna("object_flag", SCE_OBJECT_MODE_LOCK)
      .deg_sync_only()
      .label("Lock Object Modes")
      .description(
          "Restrict selection to objects using the same mode as the active "
          "object, to prevent accidental mode switch when selecting")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  static const EnumPropertyItem workspace_tool_items[] = {
      {SCE_WORKSPACE_TOOL_DEFAULT, "DEFAULT", 0, "Active Tool", ""},
      {SCE_WORKSPACE_TOOL_FALLBACK, "FALLBACK", 0, "Select", ""},
  };

  srna.add_enum("workspace_tool_type")
      .sdna("workspace_tool_type")
      .deg_sync_only()
      .items(workspace_tool_items)
      .translation_context(BLT_I18NCONTEXT_EDITOR_VIEW3D)
      .label("Drag")
      .description("Action when dragging in the viewport");

  /* Transform */
  srna.add_bool("use_proportional_edit")
      .sdna("proportional_edit", PROP_EDIT_USE)
      .deg_sync_only()
      .label("Proportional Editing")
      .description("Proportional edit mode")
      .icon(ICON_PROP_ON)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_edit_objects")
      .sdna("proportional_objects")
      .deg_sync_only()
      .label("Proportional Editing Objects")
      .description("Proportional editing object mode")
      .icon(ICON_PROP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_projected")
      .sdna("proportional_edit", PROP_EDIT_PROJECTED)
      .deg_sync_only()
      .label("Projected from View")
      .description("Proportional Editing using screen space locations")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_connected")
      .sdna("proportional_edit", PROP_EDIT_CONNECTED)
      .deg_sync_only()
      .label("Connected Only")
      .description("Proportional Editing using connected geometry only")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_edit_mask")
      .sdna("proportional_mask")
      .deg_sync_only()
      .label("Proportional Editing Objects")
      .description("Proportional editing mask mode")
      .icon(ICON_PROP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_action")
      .sdna("proportional_action")
      .deg_sync_only()
      .label("Proportional Editing Actions")
      .description("Proportional editing in action editor")
      .icon(ICON_PROP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_proportional_fcurve")
      .sdna("proportional_fcurve")
      .deg_sync_only()
      .label("Proportional Editing F-Curves")
      .description("Proportional editing in F-Curve editor")
      .icon(ICON_PROP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("lock_markers")
      .sdna("lock_markers")
      .deg_sync_only()
      .label("Lock Markers")
      .description("Prevent marker editing");

  srna.add_enum("proportional_edit_falloff")
      .sdna("prop_mode")
      .deg_sync_only()
      .items(rna_enum_proportional_falloff_items)
      .label("Proportional Editing Falloff")
      .description("Falloff type for proportional editing mode")
      /* Abusing id_curve :/ */
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_float("proportional_size")
      .sdna("proportional_size")
      .deg_sync_only()
      .label("Proportional Size")
      .description("Display size for proportional editing circle")
      .range(0.00001, 5000.0);

  srna.add_float("proportional_distance", PROP_DISTANCE)
      .sdna("proportional_size")
      .deg_sync_only()
      .label("Proportional Size")
      .description("Display size for proportional editing circle")
      .range(0.00001, 5000.0);

  srna.add_float("double_threshold", PROP_DISTANCE)
      .sdna("doublimit")
      .deg_sync_only()
      .label("Merge Threshold")
      .description("Threshold distance for Auto Merge")
      .range(0.0, 1.0)
      .soft_range(0.0, 0.1)
      .step(0.01)
      .precision(6);

  /* Pivot Point */
  srna.add_enum("transform_pivot_point")
      .sdna("transform_pivot_point")
      .deg_sync_only()
      .items(rna_enum_transform_pivot_full_items)
      .label("Transform Pivot Point")
      .description("Pivot center for rotation/scaling")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_transform_pivot_point_align")
      .sdna("transform_flag", SCE_XFORM_AXIS_ALIGN)
      .deg_sync_only()
      .label("Only Locations")
      .description("Only transform object locations, without affecting rotation or scaling")
      .update(NC_SCENE | ND_TRANSFORM);

  srna.add_bool("use_transform_data_origin")
      .sdna("transform_flag", SCE_XFORM_DATA_ORIGIN)
      .deg_sync_only()
      .label("Transform Origins")
      .description("Transform object origins, while leaving the shape in place")
      .update(NC_SCENE | ND_TRANSFORM);

  srna.add_bool("use_transform_skip_children")
      .sdna("transform_flag", SCE_XFORM_SKIP_CHILDREN)
      .deg_sync_only()
      .label("Transform Parents")
      .description("Transform the parents, leaving the children in place")
      .update(NC_SCENE | ND_TRANSFORM);

  srna.add_bool("use_transform_data_pivot")
      .sdna("transform_flag", SCE_XFORM_SCULPT_PIVOT)
      .deg_sync_only()
      .label("Transform Pivot")
      .description("Transform sculpt pivot, while leaving the shape in place")
      .update(NC_SCENE | ND_TRANSFORM);

  srna.add_bool("use_transform_correct_face_attributes")
      .sdna("uvcalc_flag", UVCALC_TRANSFORM_CORRECT)
      .deg_sync_only()
      .label("Correct Face Attributes")
      .description("Correct data such as UVs and color attributes when transforming")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_transform_correct_keep_connected")
      .sdna("uvcalc_flag", UVCALC_TRANSFORM_CORRECT_KEEP_CONNECTED)
      .deg_sync_only()
      .label("Keep Connected")
      .description(
          "During the Face Attributes correction, merge attributes connected to the same vertex")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_mesh_automerge")
      .sdna("automerge", AUTO_MERGE)
      .deg_sync_only()
      .label("Auto Merge Vertices")
      .description("Automatically merge vertices moved to the same location")
      .icon(ICON_AUTOMERGE_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_mesh_automerge_and_split")
      .sdna("automerge", AUTO_MERGE_AND_SPLIT)
      .deg_sync_only()
      .label("Split Edges & Faces")
      .description("Automatically split edges and faces")
      .icon(ICON_AUTOMERGE_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap")
      .sdna("snap_flag", SCE_SNAP)
      .deg_sync_only()
      .label("Snap")
      .description("Snap during transform")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_node")
      .sdna("snap_flag_node", SCE_SNAP)
      .deg_sync_only()
      .label("Snap")
      .description("Snap Node during transform")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_sequencer")
      .sdna("snap_flag_seq", SCE_SNAP)
      .deg_sync_only()
      .label("Use Snapping")
      .description("Snap strips during transform")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* Publish message-bus. */

  srna.add_bool("use_snap_uv")
      .sdna("snap_uv_flag", SCE_SNAP)
      .deg_sync_only()
      .label("Snap")
      .description("Snap UV during transform")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_align_rotation")
      .sdna("snap_flag", SCE_SNAP_ROTATE)
      .deg_sync_only()
      .label("Align Rotation to Target")
      .description("Align rotation with the snapping target")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_grid_absolute")
      .sdna("snap_flag", SCE_SNAP_ABS_GRID)
      .deg_sync_only()
      .label("Absolute Increment Snap")
      .description("Absolute grid alignment while translating (based on the pivot center)")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_float("snap_angle_increment_2d", PROP_ANGLE)
      .sdna("snap_angle_increment_2d")
      .label("Rotation Increment")
      .description("Angle used for rotation increments in 2D editors")
      .range(0, DEG2RADF(180.0f))
      .soft_range(DEG2RADF(1.0f), DEG2RADF(180.0f))
      .step(100.0f)
      .precision(2)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_float("snap_angle_increment_2d_precision", PROP_ANGLE)
      .sdna("snap_angle_increment_2d_precision")
      .label("Rotation Precision Increment")
      .description("Precision angle used for rotation increments in 2D editors")
      .range(0, DEG2RADF(180.0f))
      .soft_range(DEG2RADF(0.1f), DEG2RADF(180.0f))
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_float("snap_angle_increment_3d", PROP_ANGLE)
      .sdna("snap_angle_increment_3d")
      .label("Rotation Increment")
      .description("Angle used for rotation increments in 3D editors")
      .range(0, DEG2RADF(180.0f))
      .soft_range(DEG2RADF(1.0f), DEG2RADF(180.0f))
      .step(100.0f)
      .precision(2)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_float("snap_angle_increment_3d_precision", PROP_ANGLE)
      .sdna("snap_angle_increment_3d_precision")
      .label("Rotation Precision Increment")
      .description("Precision angle used for rotation increments in 3D editors")
      .range(0, DEG2RADF(180.0f))
      .soft_range(DEG2RADF(0.1f), DEG2RADF(180.0f))
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_enum_flag("snap_elements")
      .sdna_bitflag("snap_mode")
      .deg_sync_only()
      .items(rna_enum_snap_element_items)
      .funcs("rna_ToolSettings_snap_mode_get", "rna_ToolSettings_snap_mode_set")
      .label("Snap Element")
      .description("Type of element to snap to")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_enum_flag("snap_elements_base")
      .sdna_bitflag("snap_mode")
      .deg_sync_only()
      .items(rna_enum_snap_element_base_items)
      .funcs("rna_ToolSettings_snap_mode_get", "rna_ToolSettings_snap_mode_set")
      .label("Snap Element")
      .description("Type of element for the \"Snap Base\" to snap to")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_enum_flag("snap_elements_individual")
      .sdna_bitflag("snap_mode")
      .deg_sync_only()
      .items(rna_enum_snap_element_individual_items)
      .funcs("rna_ToolSettings_snap_mode_get", "rna_ToolSettings_snap_mode_set")
      .label("Project Mode")
      .description("Type of element for individual transformed elements to snap to")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_int("snap_face_nearest_steps", PROP_FACTOR)
      .sdna("snap_face_nearest_steps")
      .deg_sync_only()
      .range(1, 100)
      .label("Face Nearest Steps")
      .description("Number of steps to break transformation into for face nearest snapping");

  srna.add_bool("use_snap_to_same_target")
      .sdna("snap_flag", SCE_SNAP_KEEP_ON_SAME_OBJECT)
      .deg_sync_only()
      .label("Snap to Same Target")
      .description("Snap only to target that source was initially near (\"Face Nearest\" only)");

  srna.add_bool("use_snap_anim")
      .sdna("snap_flag_anim", SCE_SNAP)
      .deg_sync_only()
      .label("Snap")
      .description("Enable snapping when transforming keyframes")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_driver")
      .sdna("snap_flag_driver", SCE_SNAP)
      .deg_sync_only()
      .label("Snap")
      .description("Enable snapping when transforming keys in the Driver Editor")
      .icon(ICON_SNAP_OFF, 1)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_time_absolute")
      .sdna("snap_flag_anim", SCE_SNAP_ABS_TIME_STEP)
      .deg_sync_only()
      .label("Absolute Time Snap")
      .description("Absolute time alignment when transforming keyframes")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_driver_absolute")
      .sdna("snap_flag_driver", SCE_SNAP_ABS_TIME_STEP)
      .deg_sync_only()
      .label("Absolute Snap")
      .description("Snap to full values")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_enum("snap_anim_element")
      .sdna_bitflag("snap_anim_mode")
      .deg_sync_only()
      .items(rna_enum_snap_animation_element_items)
      .label("Snap Animation Element")
      .description("Type of element to snap to")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_playhead")
      .sdna("snap_flag_playhead", SCE_SNAP)
      .icon(ICON_PLAYHEAD_SNAP_OFF, 1)
      .deg_sync_only()
      .label("Use Snapping")
      .description("Snap playhead when scrubbing")
      .default_value(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_enum_flag("snap_playhead_element")
      .sdna_bitflag("snap_playhead_mode")
      .deg_sync_only()
      .items(rna_enum_snap_playhead_element_items)
      .label("Snap Playhead Element")
      .description("Type of element to snap to")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_int("snap_playhead_frame_step")
      .sdna("snap_step_frames")
      .range(1, 32768)
      .label("Frame Step")
      .description("At which interval to snap to frames")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_int("snap_playhead_second_step")
      .sdna("snap_step_seconds")
      .label("Second Step")
      .description("At which interval to snap to seconds")
      .range(1, 32768)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_int("playhead_snap_distance", PROP_PIXEL)
      .sdna("playhead_snap_distance")
      .soft_range(1, 100)
      .label("Snap Distance")
      .description("Maximum distance for snapping in pixels");

  /* image editor uses its own set of snap modes */
  srna.add_enum_flag("snap_uv_element")
      .sdna_bitflag("snap_uv_mode")
      .deg_sync_only()
      .funcs(nullptr, "rna_ToolSettings_snap_uv_mode_set")
      .items(snap_uv_element_items)
      .label("Snap UV Element")
      .description("Type of element to snap to")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  /* TODO(@gfxcoder): Rename `snap_target` to `snap_source` to avoid previous ambiguity of "target"
   * (now, "source" is geometry to be moved and "target" is geometry to which moved geometry is
   * snapped). */
  srna.add_enum("snap_target")
      .sdna("snap_target")
      .deg_sync_only()
      .items(rna_enum_snap_source_items)
      .label("Snap Target")
      .description("Which part to snap onto the target")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_peel_object")
      .sdna("snap_flag", SCE_SNAP_PEEL_OBJECT)
      .deg_sync_only()
      .label("Snap Peel Object")
      .description("Consider objects as whole when finding volume center")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_backface_culling")
      .sdna("snap_flag", SCE_SNAP_BACKFACE_CULLING)
      .deg_sync_only()
      .label("Backface Culling")
      .description("Exclude back facing geometry from snapping")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  /* TODO(@gfxcoder): Rename `use_snap_self` to `use_snap_active`, because active is correct but
   * self is not (breaks API). This only makes a difference when more than one mesh is edited. */
  srna.add_bool("use_snap_self")
      .sdna_negative("snap_flag", SCE_SNAP_NOT_TO_ACTIVE)
      .deg_sync_only()
      .label("Snap onto Active")
      .description("Snap onto itself only if enabled (edit mode only)")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_edit")
      .sdna("snap_flag", SCE_SNAP_TO_INCLUDE_EDITED)
      .deg_sync_only()
      .label("Snap onto Edited")
      .description("Snap onto non-active objects in edit mode (edit mode only)")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_nonedit")
      .sdna("snap_flag", SCE_SNAP_TO_INCLUDE_NONEDITED)
      .deg_sync_only()
      .label("Snap onto Non-edited")
      .description("Snap onto objects not in edit mode (edit mode only)")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_selectable")
      .sdna("snap_flag", SCE_SNAP_TO_ONLY_SELECTABLE)
      .deg_sync_only()
      .label("Snap onto Selectable Only")
      .description("Snap only onto objects that are selectable")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_translate")
      .sdna("snap_transform_mode_flag", SCE_SNAP_TRANSFORM_MODE_TRANSLATE)
      .deg_sync_only()
      .label("Use Snap for Translation")
      .description("Move is affected by snapping settings")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_rotate")
      .sdna("snap_transform_mode_flag", SCE_SNAP_TRANSFORM_MODE_ROTATE)
      .deg_sync_only()
      .default_value(false)
      .label("Use Snap for Rotation")
      .description("Rotate is affected by the snapping settings")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("use_snap_scale")
      .sdna("snap_transform_mode_flag", SCE_SNAP_TRANSFORM_MODE_SCALE)
      .deg_sync_only()
      .default_value(false)
      .label("Use Snap for Scale")
      .description("Scale is affected by snapping settings")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_enum("plane_axis")
      .sdna("plane_axis")
      .deg_sync_only()
      .items(rna_enum_axis_xyz_items)
      .default_value(2)
      .label("Plane Axis")
      .description("The axis used for placing the base region");

  srna.add_bool("plane_axis_auto")
      .sdna("use_plane_axis_auto", 1)
      .deg_sync_only()
      .default_value(true)
      .label("Auto Axis")
      .description(
          "Select the closest axis when placing objects "
          "(surface overrides)");

  srna.add_enum("plane_depth")
      .sdna("plane_depth")
      .deg_sync_only()
      .items(plane_depth_items)
      .default_value(V3D_PLACE_DEPTH_SURFACE)
      .label("Position")
      .description("The initial depth used when placing the cursor");

  srna.add_enum("plane_orientation")
      .sdna("plane_orient")
      .deg_sync_only()
      .items(plane_orientation_items)
      .default_value(V3D_PLACE_ORIENT_SURFACE)
      .label("Orientation")
      .description("The initial depth used when placing the cursor");

  srna.add_enum("snap_elements_tool")
      .sdna("snap_mode_tools")
      .deg_sync_only()
      .items(snap_to_items)
      .default_value(SCE_SNAP_TO_GEOM)
      .label("Snap to")
      .description("The target to use while snapping");

  /* Grease Pencil */
  srna.add_bool("use_gpencil_draw_additive")
      .sdna("gpencil_flags", GP_TOOL_FLAG_RETAIN_LAST)
      .deg_sync_only()
      .label("Use Additive Drawing")
      .description(
          "When creating new frames, the strokes from the previous/active frame "
          "are included as the basis for the new one")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_gpencil_draw_onback")
      .sdna("gpencil_flags", GP_TOOL_FLAG_PAINT_ONBACK)
      .deg_sync_only()
      .label("Draw Strokes on Back")
      .description("New strokes are drawn below of all strokes in the layer")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_gpencil_thumbnail_list")
      .sdna_negative("gpencil_flags", GP_TOOL_FLAG_THUMBNAIL_LIST)
      .deg_sync_only()
      .label("Compact List")
      .description("Show compact list of colors instead of thumbnails")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_gpencil_weight_data_add")
      .sdna("gpencil_flags", GP_TOOL_FLAG_CREATE_WEIGHTS)
      .deg_sync_only()
      .label("Add weight data for new strokes")
      .description(
          "Weight data for new strokes is added according to the current vertex "
          "group and weight. If no vertex group selected, weight is not added.")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_bool("use_gpencil_automerge_strokes")
      .sdna("gpencil_flags", GP_TOOL_FLAG_AUTOMERGE_STROKE)
      .deg_sync_only()
      .default_value(false)
      .icon(ICON_AUTOMERGE_OFF, 1)
      .label("Automerge")
      .description(
          "Join the last drawn stroke with previous strokes in the active layer by distance")
      .animatable(false)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_pointer("gpencil_sculpt")
      .sdna("gp_sculpt")
      .deg_sync_only()
      .never_null()
      .struct_type("GPencilSculptSettings")
      .label("Grease Pencil Sculpt")
      .description("Settings for stroke sculpting tools and brushes");

  srna.add_pointer("gpencil_interpolate")
      .sdna("gp_interpolate")
      .deg_sync_only()
      .never_null()
      .struct_type("GPencilInterpolateSettings")
      .label("Grease Pencil Interpolate")
      .description("Settings for Grease Pencil interpolation tools");

  /* Grease Pencil - 3D View Stroke Placement */
  srna.add_enum("gpencil_stroke_placement_view3d")
      .sdna_bitflag("gpencil_v3d_align")
      .deg_sync_only()
      .items(gpencil_stroke_placement_items)
      .label("Stroke Placement (3D View)")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_enum("gpencil_stroke_snap_mode")
      .sdna_bitflag("gpencil_v3d_align")
      .deg_sync_only()
      .items(gpencil_stroke_snap_items)
      .label("Stroke Snap")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_float("gpencil_surface_offset", PROP_DISTANCE)
      .sdna("gpencil_surface_offset")
      .deg_sync_only()
      .label("Surface Offset")
      .description("Offset along the normal when drawing on surfaces")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .default_value(0.150f);

  srna.add_bool("use_gpencil_project_only_selected")
      .sdna("gpencil_v3d_align", GP_PROJECT_DEPTH_ONLY_SELECTED)
      .deg_sync_only()
      .label("Project Onto Selected")
      .description("Project the strokes only onto selected objects")
      .update(NC_GPENCIL | ND_DATA);

  /* Grease Pencil - Select mode Edit */
  srna.add_enum("gpencil_selectmode_edit")
      .sdna("gpencil_selectmode_edit")
      .deg_sync_only()
      .items(rna_enum_grease_pencil_selectmode_items)
      .label("Select Mode")
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D);

  /* Grease Pencil - Select mode Sculpt */
  srna.add_bool("use_gpencil_select_mask_point")
      .sdna("gpencil_selectmode_sculpt", GP_SCULPT_MASK_SELECTMODE_POINT)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only sculpt selected stroke points")
      .icon(ICON_GP_SELECT_POINTS)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_mask_point_update");

  srna.add_bool("use_gpencil_select_mask_stroke")
      .sdna("gpencil_selectmode_sculpt", GP_SCULPT_MASK_SELECTMODE_STROKE)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only sculpt selected strokes")
      .icon(ICON_GP_SELECT_STROKES)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_mask_stroke_update");

  srna.add_bool("use_gpencil_select_mask_segment")
      .sdna("gpencil_selectmode_sculpt", GP_SCULPT_MASK_SELECTMODE_SEGMENT)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only sculpt selected stroke points between other strokes")
      .icon(ICON_GP_SELECT_BETWEEN_STROKES)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_mask_segment_update");

  /* Grease Pencil - Select mode Vertex Paint */
  srna.add_bool("use_gpencil_vertex_select_mask_point")
      .sdna("gpencil_selectmode_vertex", GP_VERTEX_MASK_SELECTMODE_POINT)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only paint selected stroke points")
      .icon(ICON_GP_SELECT_POINTS)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_vertex_mask_point_update");

  srna.add_bool("use_gpencil_vertex_select_mask_stroke")
      .sdna("gpencil_selectmode_vertex", GP_VERTEX_MASK_SELECTMODE_STROKE)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only paint selected strokes")
      .icon(ICON_GP_SELECT_STROKES)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_vertex_mask_stroke_update");

  srna.add_bool("use_gpencil_vertex_select_mask_segment")
      .sdna("gpencil_selectmode_vertex", GP_VERTEX_MASK_SELECTMODE_SEGMENT)
      .deg_sync_only()
      .label("Selection Mask")
      .description("Only paint selected stroke points between other strokes")
      .icon(ICON_GP_SELECT_BETWEEN_STROKES)
      .animatable(false)
      .context_update()
      .update(NC_SPACE | ND_SPACE_VIEW3D, "rna_Gpencil_vertex_mask_segment_update");

  srna.add_bool("use_grease_pencil_multi_frame_editing")
      .sdna("gpencil_flags", GP_USE_MULTI_FRAME_EDITING)
      .deg_sync_only()
      .label("Multi-frame Editing")
      .description("Enable multi-frame editing")
      .icon(ICON_GP_MULTIFRAME_EDITING)
      .animatable(false)
      /* FIXME: We shouldn't have to tag all the Grease Pencil IDs for an update! */
      .context_update()
      .update(NC_GPENCIL | ND_DATA, "rna_all_grease_pencil_update");

  /* Annotations - 2D Views Stroke Placement */
  srna.add_enum("annotation_stroke_placement_view2d")
      .sdna_bitflag("gpencil_v2d_align")
      .deg_sync_only()
      .items(annotation_stroke_placement_view2d_items)
      .label("Stroke Placement (2D View)")
      .update(NC_GPENCIL | ND_DATA);

  /* Annotations - 3D View Stroke Placement */
  /* XXX: Do we need to decouple the stroke_endpoints setting too? */
  srna.add_enum("annotation_stroke_placement_view3d")
      .sdna_bitflag("annotate_v3d_align")
      .deg_sync_only()
      .items(annotation_stroke_placement_view3d_items)
      .default_value(GP_PROJECT_VIEWSPACE | GP_PROJECT_CURSOR)
      .label("Annotation Stroke Placement (3D View)")
      .description("How annotation strokes are orientated in 3D space")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("use_annotation_stroke_endpoints")
      .sdna("annotate_v3d_align", GP_PROJECT_DEPTH_STROKE_ENDPOINTS)
      .deg_sync_only()
      .label("Only Endpoints")
      .description("Only use the first and last parts of the stroke for snapping")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("use_annotation_project_only_selected")
      .sdna("annotate_v3d_align", GP_PROJECT_DEPTH_ONLY_SELECTED)
      .deg_sync_only()
      .label("Project Onto Selected")
      .description("Project the strokes only onto selected objects")
      .update(NC_GPENCIL | ND_DATA);

  /* Annotations - Stroke Thickness */
  srna.add_int("annotation_thickness", PROP_PIXEL)
      .sdna("annotate_thickness")
      .deg_sync_only()
      .range(1, 10)
      .label("Annotation Stroke Thickness")
      .description("Thickness of annotation strokes")
      .update(NC_GPENCIL | ND_DATA);

  /* Auto Keying */
  srna.add_bool("use_keyframe_insert_auto")
      .sdna("autokey_mode", AUTOKEY_ON)
      .deg_sync_only()
      .label("Auto Keying")
      .description("Automatically insert keyframes on modified properties")
      .icon(ICON_RECORD_OFF, 1)
      .update(NC_ANIMATION | ND_KEYFRAME_AUTO);

  srna.add_enum("auto_keying_mode")
      .sdna_bitflag("autokey_mode")
      .deg_sync_only()
      .items(auto_key_items)
      .label("Auto-Keying Mode")
      .description("Can add additional constraints on when auto keying can insert keyframes");

  srna.add_bool("use_record_with_nla")
      .sdna("keying_flag", AUTOKEY_FLAG_LAYERED_RECORD)
      .deg_sync_only()
      .label("Layered")
      .description(
          "Add a new NLA Track + Strip for every loop/pass made over the animation "
          "to allow non-destructive tweaking");

  srna.add_bool("use_keyframe_insert_keyingset")
      .sdna("keying_flag", AUTOKEY_FLAG_ONLYKEYINGSET)
      .deg_sync_only()
      .label("Auto Keyframe Insert Keying Set")
      .description("Automatic keyframe insertion using active Keying Set only")
      .icon(ICON_KEYINGSET);

  srna.add_bool("use_keyframe_cycle_aware")
      .sdna("keying_flag", KEYING_FLAG_CYCLEAWARE)
      .deg_sync_only()
      .label("Cycle-Aware Keying")
      .description(
          "For channels with cyclic extrapolation, keyframe insertion is automatically "
          "remapped inside the cycle time range, and keeps ends in sync. Curves newly added to "
          "actions with a Manual Frame Range and Cyclic Animation are automatically made cyclic.");

  /* Keyframing */
  srna.add_enum("keyframe_type")
      .sdna("keyframe_type")
      .deg_sync_only()
      .items(rna_enum_beztriple_keyframe_type_items)
      .label("New Keyframe Type")
      .description("Type of keyframes to create when inserting keyframes")
      .translation_context(BLT_I18NCONTEXT_ID_ACTION)
      .update(NC_SCENE | ND_TOOLSETTINGS);

  /* Animation */
  srna.add_pointer("anim_mirror_object")
      .editable()
      .label("Mirror Object")
      .description(
          "Object to mirror over. Leave empty and name a bone to always mirror "
          "over that bone of the active armature");

  srna.add_string("anim_mirror_bone")
      .name_property()
      .label("Mirror Bone")
      .description("Bone to use for the mirroring");

  srna.add_pointer("anim_relative_object")
      .editable()
      .label("Relative Object")
      .description("Object to which matrices are made relative");

  srna.add_bool("anim_fix_to_cam_use_loc")
      .sdna("fix_to_cam_flag", FIX_TO_CAM_FLAG_USE_LOC)
      .label("Use Location for Camera Fix")
      .description("Create location keys when fixing to the scene camera");

  srna.add_bool("anim_fix_to_cam_use_rot")
      .sdna("fix_to_cam_flag", FIX_TO_CAM_FLAG_USE_ROT)
      .label("Use Rotation for Camera Fix")
      .description("Create rotation keys when fixing to the scene camera");

  srna.add_bool("anim_fix_to_cam_use_scale")
      .sdna("fix_to_cam_flag", FIX_TO_CAM_FLAG_USE_SCALE)
      .label("Use Scale for Camera Fix")
      .description("Create scale keys when fixing to the scene camera");

  /* UV */
  srna.add_enum("uv_select_mode")
      .sdna("uv_selectmode")
      .deg_sync_only()
      /* Tracked by edit-mode undo. */
      .force_undo()
      .items(rna_enum_mesh_select_mode_uv_items)
      .label("UV Selection Mode")
      .description("UV selection and display mode")
      .context_update()
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_Scene_uv_select_mode_update");

  srna.add_enum("uv_sticky_select_mode")
      .sdna("uv_sticky")
      .deg_sync_only()
      /* Tracked by edit-mode undo. */
      .force_undo()
      .items(uv_sticky_mode_items)
      .label("Sticky Selection Mode")
      .description("Method for extending UV vertex selection")
      .context_update()
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_Scene_uv_sticky_select_mode_update");

  srna.add_bool("use_uv_select_sync")
      .sdna("uv_flag", UV_FLAG_SELECT_SYNC)
      .deg_sync_only()
      /* Tracked by edit-mode undo. */
      .force_undo()
      .label("UV Sync Selection")
      .description("Keep UV and edit mode mesh selection in sync")
      .icon(ICON_UV_SYNC_SELECT)
      .context_update()
      .update(NC_SPACE | ND_SPACE_IMAGE, "rna_Scene_uv_select_sync_update");

  srna.add_bool("use_uv_select_island")
      .sdna("uv_flag", UV_FLAG_SELECT_ISLAND)
      .deg_sync_only()
      /* Tracked by edit-mode undo. */
      .force_undo()
      .label("UV Island Selection")
      .description("Island selection")
      .icon(ICON_UV_ISLANDSEL)
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("show_uv_local_view")
      .sdna("uv_flag", UV_FLAG_SHOW_SAME_IMAGE)
      .deg_sync_only()
      .label("UV Local View")
      .description("Display only faces with the currently displayed image assigned")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  srna.add_bool("use_uv_custom_region")
      .sdna("uv_flag", UV_FLAG_CUSTOM_REGION)
      .skip_save()
      .label("UV Custom Region")
      .description("Custom defined region")
      .update(NC_SPACE | ND_SPACE_IMAGE);

  /* Mesh */
  srna.add_bool_array("mesh_select_mode", 3)
      .sdna_bitset("selectmode", 1 << 0)
      .deg_sync_only()
      /* Tracked by edit-mode undo. */
      .force_undo()
      .funcs(nullptr, "rna_Scene_editmesh_select_mode_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Mesh Selection Mode")
      .description("Which mesh elements selection works on")
      .context_update()
      .update("rna_Scene_editmesh_select_mode_update");

  srna.add_float("vertex_group_weight", PROP_FACTOR)
      .sdna("vgroup_weight")
      .deg_sync_only()
      .label("Vertex Group Weight")
      .description("Weight to assign in vertex groups");

  srna.add_bool("use_edge_path_live_unwrap")
      .sdna("edge_mode_live_unwrap", 1)
      .deg_sync_only()
      .label("Live Unwrap")
      .description("Changing edge seams recalculates UV unwrap");

  srna.add_float_array("normal_vector", 3, PROP_XYZ)
      .label("Normal Vector")
      .description("Normal vector used to copy, add or multiply")
      .soft_range(-10000.0, 10000.0)
      .step(1);

  /* Curve Paint Settings */
  srna.add_pointer("curve_paint_settings")
      .never_null()
      .struct_type("CurvePaintSettings")
      .label("Curve Paint Settings")
      .description(nullptr);

  /* Mesh Statistics */
  srna.add_pointer("statvis")
      .never_null()
      .struct_type("MeshStatVis")
      .label("Mesh Statistics Visualization")
      .description(nullptr);

  /* CurveProfile */
  srna.add_pointer("custom_bevel_profile_preset")
      .sdna("custom_bevel_profile_preset")
      .struct_type("CurveProfile")
      .label("Curve Profile Widget")
      .description("Used for defining a profile's path");

  /* Sequencer tool settings */
  srna.add_pointer("sequencer_tool_settings")
      .never_null()
      .struct_type("SequencerToolSettings")
      .label("Sequencer Tool Settings")
      .description(nullptr);
}

static void rna_def_sequencer_tool_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem pivot_points[] = {
      {V3D_AROUND_CENTER_BOUNDS, "CENTER", ICON_PIVOT_BOUNDBOX, "Bounding Box Center", ""},
      {V3D_AROUND_CENTER_MEDIAN, "MEDIAN", ICON_PIVOT_MEDIAN, "Median Point", ""},
      {V3D_AROUND_CURSOR, "CURSOR", ICON_PIVOT_CURSOR, "2D Cursor", "Pivot around the 2D cursor"},
      {V3D_AROUND_LOCAL_ORIGINS,
       "INDIVIDUAL_ORIGINS",
       ICON_PIVOT_INDIVIDUAL,
       "Individual Origins",
       "Pivot around each selected island's own median point"},

  };
  rna::StructBuilder srna = rna::add_struct(brna, "SequencerToolSettings");
  srna.path_func("rna_SequencerToolSettings_path").label("Sequencer Tool Settings").undo(false);

  /* Add strip settings. */
  srna.add_enum("fit_method")
      .items(rna_enum_strip_scale_method_items)
      .label("Fit Method")
      .description("Scale fit method");

  /* Transform snapping. */
  srna.add_bool("snap_to_current_frame")
      .sdna("snap_mode", SEQ_SNAP_TO_CURRENT_FRAME)
      .label("Current Frame")
      .description("Snap to current frame")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_hold_offset")
      .sdna("snap_mode", SEQ_SNAP_TO_STRIP_HOLD)
      .label("Holds")
      .description(
          "Snap to underlying strip content start and end in cases where the "
          "strip length extends beyond this range, producing holds")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_markers")
      .sdna("snap_mode", SEQ_SNAP_TO_MARKERS)
      .label("Markers")
      .description("Snap to markers")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_retiming_keys")
      .sdna("snap_mode", SEQ_SNAP_TO_RETIMING)
      .label("Retiming Keys")
      .description("Snap to retiming keys")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_frame_range")
      .sdna("snap_mode", SEQ_SNAP_TO_FRAME_RANGE)
      .label("Frame Range")
      .description("Snap to preview or scene start and end frame")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_borders")
      .sdna("snap_mode", SEQ_SNAP_TO_PREVIEW_BORDERS)
      .label("Borders")
      .description("Snap to preview borders")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_center")
      .sdna("snap_mode", SEQ_SNAP_TO_PREVIEW_CENTER)
      .label("Center")
      .description("Snap to preview center")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_to_strips_preview")
      .sdna("snap_mode", SEQ_SNAP_TO_STRIPS_PREVIEW)
      .label("Other Strips")
      .description("Snap to borders and origins of deselected, visible strips")
      .update(NC_SCENE | ND_TOOLSETTINGS); /* header redraw */

  srna.add_bool("snap_ignore_muted")
      .sdna("snap_flag", SEQ_SNAP_IGNORE_MUTED)
      .label("Ignore Muted Strips")
      .description("Don't snap to hidden strips");

  srna.add_bool("snap_ignore_sound")
      .sdna("snap_flag", SEQ_SNAP_IGNORE_SOUND)
      .label("Ignore Sound Strips")
      .description("Don't snap to sound strips");

  srna.add_bool("use_snap_current_frame_to_strips")
      .sdna("snap_flag", SEQ_SNAP_CURRENT_FRAME_TO_STRIPS)
      .label("Snap Current Frame to Strips")
      .description("Snap current frame to strip start or end");

  srna.add_bool("snap_to_all_channels")
      .sdna("snap_flag", SEQ_SNAP_TO_ALL_CHANNEL_STRIPS)
      .label("All Channels")
      .description(
          "Allow snapping to any channel. If disabled, only snap to strips "
          "currently on the same channel as transformed strips");

  srna.add_int("snap_distance", PROP_PIXEL)
      .sdna("snap_distance")
      .soft_range(0, 50)
      .label("Snapping Distance")
      .description("Maximum distance for snapping in pixels");

  /* Transform overlap handling. */
  srna.add_enum("overlap_mode")
      .items(rna_enum_strip_overlap_mode_items)
      .label("Overlap Mode")
      .description("How to resolve overlap after transformation");

  /* Ripple handling. */
  srna.add_bool("ripple_all_channels")
      .sdna("ripple_flag", SEQ_RIPPLE_ALL_CHANNELS)
      .label("All Channels")
      .description(
          "Ripple strips on other channels too, else only strips on the same "
          "channels as the edited strips");

  srna.add_bool("ripple_markers")
      .sdna("ripple_flag", SEQ_RIPPLE_MARKERS)
      .label("Markers")
      .description("Ripple markers along with strips");

  srna.add_bool("ripple_clear_ranges")
      .sdna("ripple_flag", SEQ_RIPPLE_CLEAR_RANGES)
      .label("Clear Ranges")
      .description(
          "Delete strip contents inside the removed ranges on rippled channels so later strips "
          "close the full gap, else ripple later strips only as far as they can");

  srna.add_bool("ripple_insert")
      .sdna("ripple_flag", SEQ_RIPPLE_INSERT)
      .label("Insert")
      .description(
          "Split strips at the leftmost edited handle and push the remainder "
          "aside, else ripple only as far as needed to resolve the overlap")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);

  srna.add_enum("pivot_point")
      .items(pivot_points)
      .label("Pivot Point")
      .description("Rotation or scaling pivot point")
      .update(NC_SPACE | ND_SPACE_SEQUENCER);
}

static void rna_def_curve_paint_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CurvePaintSettings");
  srna.path_func("rna_CurvePaintSettings_path").label("Curve Paint Settings").undo(false);

  static const EnumPropertyItem curve_type_items[] = {
      {CU_POLY, "POLY", 0, "Poly", ""},
      {CU_BEZIER, "BEZIER", 0, "Bézier", ""},
  };

  srna.add_enum("curve_type")
      .deg_sync_only()
      .sdna("curve_type")
      .items(curve_type_items)
      .label("Type")
      .description("Type of curve to use for new strokes");

  srna.add_bool("use_corners_detect")
      .deg_sync_only()
      .sdna("flag", CURVE_PAINT_FLAG_CORNERS_DETECT)
      .label("Detect Corners")
      .description("Detect corners and use non-aligned handles");

  srna.add_bool("use_pressure_radius")
      .deg_sync_only()
      .sdna("flag", CURVE_PAINT_FLAG_PRESSURE_RADIUS)
      .icon(ICON_STYLUS_PRESSURE)
      .label("Use Pressure")
      .description("Map tablet pressure to curve radius");

  srna.add_bool("use_stroke_endpoints")
      .deg_sync_only()
      .sdna("flag", CURVE_PAINT_FLAG_DEPTH_STROKE_ENDPOINTS)
      .label("Only First")
      .description("Use the start of the stroke for the depth");

  srna.add_bool("use_offset_absolute")
      .deg_sync_only()
      .sdna("flag", CURVE_PAINT_FLAG_DEPTH_STROKE_OFFSET_ABS)
      .label("Absolute Offset")
      .description("Apply a fixed offset (don't scale by the radius)");

  srna.add_bool("use_project_only_selected")
      .deg_sync_only()
      .sdna("flag", CURVE_PAINT_FLAG_DEPTH_ONLY_SELECTED)
      .label("Project Onto Selected")
      .description("Project the strokes only onto selected objects");

  srna.add_int("error_threshold", PROP_PIXEL)
      .deg_sync_only()
      .range(1, 100)
      .label("Tolerance")
      .description("Allow deviation for a smoother, less precise line");

  srna.add_enum("fit_method", PROP_PIXEL)
      .deg_sync_only()
      .sdna("fit_method")
      .items(rna_enum_curve_fit_method_items)
      .label("Method")
      .description("Curve fitting method");

  srna.add_float("corner_angle", PROP_ANGLE)
      .deg_sync_only()
      .range(0, M_PI)
      .label("Corner Angle")
      .description("Angles above this are considered corners");

  srna.add_float("radius_min")
      .deg_sync_only()
      .range(0.0, 100.0)
      .soft_range(0.0f, 10.0)
      .precision(2)
      .label("Radius Min")
      .description(
          "Minimum radius when the minimum pressure is applied (also the minimum when tapering)");

  srna.add_float("radius_max")
      .deg_sync_only()
      .range(0.0, 100.0)
      .soft_range(0.0f, 10.0)
      .precision(2)
      .label("Radius Max")
      .description(
          "Radius to use when the maximum pressure is applied (or when a tablet isn't used)");

  srna.add_float("radius_taper_start")
      .deg_sync_only()
      .range(0.0, 1.0)
      .step(1)
      .precision(2)
      .label("Radius Min")
      .description("Taper factor for the radius of each point along the curve");

  srna.add_float("radius_taper_end")
      .deg_sync_only()
      .range(0.0, 10.0)
      .soft_range(0.0f, 1.0)
      .step(1)
      .precision(2)
      .label("Radius Max")
      .description("Taper factor for the radius of each point along the curve");

  srna.add_float("surface_offset")
      .deg_sync_only()
      .range(-10.0, 10.0)
      .soft_range(-1.0f, 1.0)
      .step(1)
      .precision(2)
      .label("Offset")
      .description("Offset the stroke from the surface");

  static const EnumPropertyItem depth_mode_items[] = {
      {CURVE_PAINT_PROJECT_CURSOR, "CURSOR", 0, "Cursor", ""},
      {CURVE_PAINT_PROJECT_SURFACE, "SURFACE", 0, "Surface", ""},
  };

  srna.add_enum("depth_mode")
      .deg_sync_only()
      .sdna("depth_mode")
      .items(depth_mode_items)
      .label("Depth")
      .description("Method of projecting depth");

  static const EnumPropertyItem surface_plane_items[] = {
      {CURVE_PAINT_SURFACE_PLANE_NORMAL_VIEW,
       "NORMAL_VIEW",
       0,
       "Normal to Surface",
       "Draw in a plane perpendicular to the surface"},
      {CURVE_PAINT_SURFACE_PLANE_NORMAL_SURFACE,
       "NORMAL_SURFACE",
       0,
       "Tangent to Surface",
       "Draw in the surface plane"},
      {CURVE_PAINT_SURFACE_PLANE_VIEW,
       "VIEW",
       0,
       "View",
       "Draw in a plane aligned to the viewport"},
  };

  srna.add_enum("surface_plane")
      .deg_sync_only()
      .sdna("surface_plane")
      .items(surface_plane_items)
      .label("Plane")
      .description("Plane for projected stroke");
}

static void rna_def_statvis(BlenderRNA *brna)
{
  static const EnumPropertyItem stat_type[] = {
      {SCE_STATVIS_OVERHANG, "OVERHANG", 0, "Overhang", ""},
      {SCE_STATVIS_THICKNESS, "THICKNESS", 0, "Thickness", ""},
      {SCE_STATVIS_INTERSECT, "INTERSECT", 0, "Intersect", ""},
      {SCE_STATVIS_DISTORT, "DISTORT", 0, "Distortion", ""},
      {SCE_STATVIS_SHARP, "SHARP", 0, "Sharp", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MeshStatVis");
  srna.path_func("rna_MeshStatVis_path").label("Mesh Visualize Statistics").undo(false);

  srna.add_enum("type")
      .items(stat_type)
      .label("Type")
      .description("Type of data to visualize/check")
      .context_update()
      .update("rna_EditMesh_update");

  /* overhang */
  srna.add_float("overhang_min", PROP_ANGLE)
      .sdna("overhang_min")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Overhang Min")
      .description("Minimum angle to display")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_float("overhang_max", PROP_ANGLE)
      .sdna("overhang_max")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Overhang Max")
      .description("Maximum angle to display")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_enum("overhang_axis")
      .sdna("overhang_axis")
      .items(rna_enum_object_axis_items)
      .label("Axis")
      .context_update()
      .update("rna_EditMesh_update");

  /* thickness */
  srna.add_float("thickness_min", PROP_DISTANCE)
      .sdna("thickness_min")
      .range(0.0f, 1000.0)
      .soft_range(0.0f, 100.0)
      .step(0.001)
      .label("Thickness Min")
      .description("Minimum for measuring thickness")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_float("thickness_max", PROP_DISTANCE)
      .sdna("thickness_max")
      .range(0.0f, 1000.0)
      .soft_range(0.0f, 100.0)
      .step(0.001)
      .label("Thickness Max")
      .description("Maximum for measuring thickness")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_int("thickness_samples", PROP_UNSIGNED)
      .sdna("thickness_samples")
      .range(1, 32)
      .label("Samples")
      .description("Number of samples to test per face")
      .context_update()
      .update("rna_EditMesh_update");

  /* distort */
  srna.add_float("distort_min", PROP_ANGLE)
      .sdna("distort_min")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Distort Min")
      .description("Minimum angle to display")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_float("distort_max", PROP_ANGLE)
      .sdna("distort_max")
      .range(0.0f, DEG2RADF(180.0f))
      .label("Distort Max")
      .description("Maximum angle to display")
      .context_update()
      .update("rna_EditMesh_update");

  /* sharp */
  srna.add_float("sharp_min", PROP_ANGLE)
      .sdna("sharp_min")
      .range(-DEG2RADF(180.0f), DEG2RADF(180.0f))
      .label("Sharpness Min")
      .description("Minimum angle to display")
      .context_update()
      .update("rna_EditMesh_update");

  srna.add_float("sharp_max", PROP_ANGLE)
      .sdna("sharp_max")
      .range(-DEG2RADF(180.0f), DEG2RADF(180.0f))
      .label("Sharpness Max")
      .description("Maximum angle to display")
      .context_update()
      .update("rna_EditMesh_update");
}

static void rna_def_unit_settings(BlenderRNA *brna)
{
  static const EnumPropertyItem unit_systems[] = {
      {USER_UNIT_NONE, "NONE", 0, "None", ""},
      {USER_UNIT_METRIC, "METRIC", 0, "Metric", ""},
      {USER_UNIT_IMPERIAL, "IMPERIAL", 0, "Imperial", ""},
  };

  static const EnumPropertyItem rotation_units[] = {
      {0, "DEGREES", 0, "Degrees", "Use degrees for measuring angles and rotations"},
      {USER_UNIT_ROT_RADIANS, "RADIANS", 0, "Radians", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "UnitSettings");
  srna.label("Unit Settings").nested(brna, "Scene").path_func("rna_UnitSettings_path");

  /* Units */
  srna.add_enum("system")
      .items(unit_systems)
      .label("Unit System")
      .description("The unit system to use for user interface controls")
      .update(NC_WINDOW, "rna_UnitSettings_system_update");

  srna.add_enum("system_rotation")
      .items(rotation_units)
      .label("Rotation Units")
      .description("Unit to use for displaying/editing rotation values")
      .update(NC_WINDOW);

  srna.add_float("scale_length", PROP_UNSIGNED)
      .label("Unit Scale")
      .description(
          "Scale to use when converting between Blender units and dimensions."
          " When working at microscopic or astronomical scale, a small or large unit scale"
          " respectively can be used to avoid numerical precision problems")
      .range(1e-9f, 1e+9f)
      .soft_range(0.001, 100.0)
      .step(0.1)
      .precision(6)
      .update(NC_WINDOW);

  srna.add_bool("use_separate")
      .sdna("flag", USER_UNIT_OPT_SPLIT)
      .label("Separate Units")
      .description("Display units in pairs (e.g. 1m 0cm)")
      .update(NC_WINDOW);

  srna.add_enum("length_unit")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_UnitSettings_length_unit_itemf")
      .label("Length Unit")
      .description("Unit that will be used to display length values")
      .update(NC_WINDOW);

  srna.add_enum("mass_unit")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_UnitSettings_mass_unit_itemf")
      .label("Mass Unit")
      .description("Unit that will be used to display mass values")
      .update(NC_WINDOW);

  srna.add_enum("time_unit")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_UnitSettings_time_unit_itemf")
      .label("Time Unit")
      .description("Unit that will be used to display time values")
      .update(NC_WINDOW);

  srna.add_enum("temperature_unit")
      .items(rna_enum_dummy_DEFAULT_items)
      .funcs(nullptr, nullptr, "rna_UnitSettings_temperature_unit_itemf")
      .label("Temperature Unit")
      .description("Unit that will be used to display temperature values")
      .update(NC_WINDOW);
}

static void rna_def_view_layer_eevee(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ViewLayerEEVEE");
  srna.path_func("rna_ViewLayerEEVEE_path")
      .label("EEVEE Settings")
      .description("View Layer settings for EEVEE");

  srna.add_bool("use_pass_volume_direct")
      .sdna("render_passes", EEVEE_RENDER_PASS_VOLUME_LIGHT)
      .label("Volume Light")
      .description("Deliver volume direct light pass")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

#  if 1
  /* Bloom is deprecated since Blender 4.2, is kept for add-on compatibility reasons and needs to
   * be removed in a future release. */
  srna.add_bool("use_pass_bloom")
      .sdna("render_passes", 0 /*EEVEE_RENDER_PASS_BLOOM*/)
      .label("Bloom")
      .description("Deliver bloom pass (deprecated)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
#  endif

  srna.add_bool("use_pass_transparent")
      .sdna("render_passes", EEVEE_RENDER_PASS_TRANSPARENT)
      .label("Transparent")
      .description("Deliver alpha blended surfaces in a separate pass")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

  srna.add_float("ambient_occlusion_distance", PROP_DISTANCE)
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .label("Distance")
      .description("Distance of object that contribute to the ambient occlusion effect")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("denoising_store_passes")
      .sdna("denoising_pass_flags", EEVEE_DENOISING_PASS_STORE)
      .label("Denoising Data")
      .description("Deliver denoising passes")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

  srna.add_bool("denoising_pass_use_albedo_roughness_weighting")
      .sdna("denoising_pass_flags", EEVEE_DENOISING_PASS_USE_ALBEDO_ROUGHNESS_WEIGHTING)
      .label("Denoising Pass Albedo Roughness Weighting")
      .description("Use roughness-based weighting of the albedo for the denoising feature passes")
      .update(NC_SCENE | ND_RENDER_OPTIONS);
}

static void rna_def_view_layer_aovs(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("AOVs");
  rna::StructBuilder srna = rna::add_struct(brna, "AOVs");
  srna.sdna("ViewLayer").label("List of AOVs").description("Collection of AOVs");

  rna::FunctionBuilder func = srna.add_function("add", "BKE_view_layer_add_aov");
  func.add_pointer("aov")
      .struct_type("AOV")
      .label("")
      .description("Newly created AOV")
      .never_null()
      .function_return();

  /* Defined in `rna_layer.cc`. */
  func = srna.add_function("remove", "rna_ViewLayer_remove_aov");
  func.add_pointer("aov")
      .struct_type("AOV")
      .label("")
      .description("AOV to remove")
      .never_null()
      .required();
  func.description("Remove an AOV").use_reports();
}

static void rna_def_view_layer_aov(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AOV");
  srna.sdna("ViewLayerAOV").label("Shader AOV");

  srna.add_string("name")
      .sdna("name")
      .animatable(false)
      .label("Name")
      .description("Name of the AOV")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update")
      .name_property();

  srna.add_bool("is_valid")
      .sdna_negative("flag", AOV_CONFLICT)
      .label("Valid")
      .description("Is the name of the AOV conflicting");

  srna.add_enum("type")
      .sdna("type")
      .items(rna_enum_view_layer_aov_type_items)
      .default_value(AOV_TYPE_COLOR)
      .label("Type")
      .description("Data type of the AOV")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
}

static void rna_def_view_layer_lightgroups(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  // PropertyRNA *prop;

  cprop.srna("Lightgroups");
  rna::StructBuilder srna = rna::add_struct(brna, "Lightgroups");
  srna.sdna("ViewLayer").label("List of Lightgroups").description("Collection of Lightgroups");

  rna::FunctionBuilder func = srna.add_function("add", "BKE_view_layer_add_lightgroup");
  func.add_pointer("lightgroup")
      .struct_type("Lightgroup")
      .label("")
      .description("Newly created Lightgroup")
      .never_null()
      .function_return();
  func.add_string("name").label("Name").description("Name of newly created lightgroup");

  func = srna.add_function("remove", "BKE_view_layer_remove_lightgroup");
  func.add_pointer("lightgroup")
      .struct_type("Lightgroup")
      .label("")
      .description("Lightgroup to remove")
      .never_null()
      .required();
  func.description("Remove given light group");
}

static void rna_def_view_layer_lightgroup(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Lightgroup");
  srna.sdna("ViewLayerLightgroup").label("Light Group");

  srna.add_string("name")
      .animatable(false)
      .funcs("rna_ViewLayerLightgroup_name_get",
             "rna_ViewLayerLightgroup_name_length",
             "rna_ViewLayerLightgroup_name_set")
      .label("Name")
      .description("Name of the Lightgroup")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update")
      .name_property();
}

void rna_def_view_layer_common(BlenderRNA *brna, rna::StructBuilder srna, const bool scene)
{
  PropertyRNA *prop;

  rna::StringPropertyBuilder prop_name = srna.add_string("name");
  if (scene) {
    prop_name.funcs(nullptr, nullptr, "rna_ViewLayer_name_set")
        .editable_func("rna_ID_owner_editable_if_in_bmain");
  }
  else {
    prop_name.sdna("name");
  }
  prop_name.label("Name").description("View layer name").name_property();
  if (scene) {
    prop_name.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_name.editable(false);
  }

  if (scene) {
    srna.add_pointer("material_override")
        .sdna("mat_override")
        .struct_type("Material")
        .editable()
        .overridable_library()
        .label("Material Override")
        .description("Material to override all other materials in this view layer")
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_override_update");

    srna.add_pointer("world_override")
        .sdna("world_override")
        .struct_type("World")
        .editable()
        .overridable_library()
        .label("World Override")
        .description("Override world in this view layer")
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_override_update");

    srna.add_int("samples", PROP_UNSIGNED)
        .label("Samples")
        .description(
            "Override number of render samples for this view layer, "
            "0 will use the scene setting")
        .update(NC_SCENE | ND_RENDER_OPTIONS);

    srna.add_float("pass_alpha_threshold", PROP_FACTOR)
        .label("Alpha Threshold")
        .description(
            "Z, Index, normal, UV and vector passes are only affected by surfaces with "
            "alpha transparency equal to or higher than this threshold")
        .update(NC_SCENE | ND_RENDER_OPTIONS);

    srna.add_pointer("eevee")
        .never_null()
        .struct_type("ViewLayerEEVEE")
        .label("EEVEE Settings")
        .description("View layer settings for EEVEE");

    prop = srna.add_collection("aovs").sdna("aovs").struct_type("AOV").label("Shader AOV");
    rna_def_view_layer_aovs(brna, prop);

    srna.add_pointer("active_aov")
        .struct_type("AOV")
        .editable(false)
        .label("Shader AOV")
        .description("Active AOV");

    srna.add_int("active_aov_index", PROP_UNSIGNED)
        .funcs("rna_ViewLayer_active_aov_index_get",
               "rna_ViewLayer_active_aov_index_set",
               "rna_ViewLayer_active_aov_index_range")
        .label("Active AOV Index")
        .description("Index of active AOV")
        .update(NC_SCENE | ND_RENDER_OPTIONS);

    prop = srna.add_collection("lightgroups")
               .sdna("lightgroups")
               .struct_type("Lightgroup")
               .label("Light Groups");
    rna_def_view_layer_lightgroups(brna, prop);

    srna.add_pointer("active_lightgroup")
        .struct_type("Lightgroup")
        .editable(false)
        .label("Light Groups")
        .description("Active Lightgroup");

    srna.add_int("active_lightgroup_index", PROP_UNSIGNED)
        .funcs("rna_ViewLayer_active_lightgroup_index_get",
               "rna_ViewLayer_active_lightgroup_index_set",
               "rna_ViewLayer_active_lightgroup_index_range")
        .label("Active Lightgroup Index")
        .description("Index of active lightgroup")
        .update(NC_SCENE | ND_RENDER_OPTIONS);

    srna.add_bool("use_pass_cryptomatte_object")
        .sdna("cryptomatte_flag", VIEW_LAYER_CRYPTOMATTE_OBJECT)
        .label("Cryptomatte Object")
        .description("Render cryptomatte object pass, for isolating objects in compositing")
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

    srna.add_bool("use_pass_cryptomatte_material")
        .sdna("cryptomatte_flag", VIEW_LAYER_CRYPTOMATTE_MATERIAL)
        .label("Cryptomatte Material")
        .description("Render cryptomatte material pass, for isolating materials in compositing")
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

    srna.add_bool("use_pass_cryptomatte_asset")
        .sdna("cryptomatte_flag", VIEW_LAYER_CRYPTOMATTE_ASSET)
        .label("Cryptomatte Asset")
        .description(
            "Render cryptomatte asset pass, for isolating groups of objects with the same parent")
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

    srna.add_int("pass_cryptomatte_depth")
        .sdna("cryptomatte_levels")
        .range(2.0, 16.0)
        .label("Cryptomatte Levels")
        .description("Sets how many unique objects can be distinguished per pixel")
        .step(2.0)
        .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

    prop = srna.add_bool("use_pass_cryptomatte_accurate")
               .sdna("cryptomatte_flag", VIEW_LAYER_CRYPTOMATTE_ACCURATE)
               .label("Cryptomatte Accurate")
               .description("Generate a more accurate cryptomatte pass")
               .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }

  rna::BoolPropertyBuilder prop_bool = srna.add_bool("use_solid")
                                           .sdna("layflag", SCE_LAY_SOLID)
                                           .label("Solid")
                                           .description("Render Solid faces in this Layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_bool.editable(false);
  }
  prop_bool = srna.add_bool("use_sky")
                  .sdna("layflag", SCE_LAY_SKY)
                  .label("Sky")
                  .description("Render Sky in this Layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_ao")
                  .sdna("layflag", SCE_LAY_AO)
                  .label("Ambient Occlusion")
                  .description("Render Ambient Occlusion in this Layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_strand")
                  .sdna("layflag", SCE_LAY_STRAND)
                  .label("Strand")
                  .description("Render Strands in this Layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_volumes")
                  .sdna("layflag", SCE_LAY_VOLUMES)
                  .label("Volumes")
                  .description("Render volumes in this Layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_motion_blur")
                  .sdna("layflag", SCE_LAY_MOTION_BLUR)
                  .label("Motion Blur")
                  .description("Render motion blur in this Layer, if enabled in the scene");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_grease_pencil")
                  .sdna("layflag", SCE_LAY_GREASE_PENCIL)
                  .label("Grease Pencil")
                  .description("Render Grease Pencil on this layer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS);
  }
  else {
    prop_bool.editable(false);
  }

  /* passes */
  prop_bool = srna.add_bool("use_pass_combined")
                  .sdna("passflag", SCE_PASS_COMBINED)
                  .label("Combined")
                  .description("Deliver full combined RGBA buffer");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_z")
                  .sdna("passflag", SCE_PASS_DEPTH)
                  .label("Depth")
                  .description("Deliver depth values pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_vector")
                  .sdna("passflag", SCE_PASS_VECTOR)
                  .label("Vector")
                  .description("Deliver speed vector pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_position")
                  .sdna("passflag", SCE_PASS_POSITION)
                  .label("Position")
                  .description("Deliver position pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_normal")
                  .sdna("passflag", SCE_PASS_NORMAL)
                  .label("Normal")
                  .description("Deliver normal pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_uv")
                  .sdna("passflag", SCE_PASS_UV)
                  .label("UV")
                  .description("Deliver texture UV pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_mist")
                  .sdna("passflag", SCE_PASS_MIST)
                  .label("Mist")
                  .description("Deliver mist factor pass (0.0 to 1.0)");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_object_index")
                  .sdna("passflag", SCE_PASS_INDEXOB)
                  .label("Object Index")
                  .description("Deliver object index pass")
                  .translation_context(BLT_I18NCONTEXT_ID_SCENE);
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_material_index")
                  .sdna("passflag", SCE_PASS_INDEXMA)
                  .label("Material Index")
                  .description("Deliver material index pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_shadow")
                  .sdna("passflag", SCE_PASS_SHADOW)
                  .label("Shadow")
                  .description("Deliver shadow pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_ambient_occlusion")
                  .sdna("passflag", SCE_PASS_AO)
                  .label("Ambient Occlusion")
                  .description("Deliver Ambient Occlusion pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_emit")
                  .sdna("passflag", SCE_PASS_EMIT)
                  .label("Emission")
                  .description("Deliver emission pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_environment")
                  .sdna("passflag", SCE_PASS_ENVIRONMENT)
                  .label("Environment")
                  .description("Deliver environment lighting pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_diffuse_direct")
                  .sdna("passflag", SCE_PASS_DIFFUSE_DIRECT)
                  .label("Diffuse Direct")
                  .description("Deliver diffuse direct pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_diffuse_indirect")
                  .sdna("passflag", SCE_PASS_DIFFUSE_INDIRECT)
                  .label("Diffuse Indirect")
                  .description("Deliver diffuse indirect pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_diffuse_color")
                  .sdna("passflag", SCE_PASS_DIFFUSE_COLOR)
                  .label("Diffuse Color")
                  .description("Deliver diffuse color pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_glossy_direct")
                  .sdna("passflag", SCE_PASS_GLOSSY_DIRECT)
                  .label("Glossy Direct")
                  .description("Deliver glossy direct pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_glossy_indirect")
                  .sdna("passflag", SCE_PASS_GLOSSY_INDIRECT)
                  .label("Glossy Indirect")
                  .description("Deliver glossy indirect pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_glossy_color")
                  .sdna("passflag", SCE_PASS_GLOSSY_COLOR)
                  .label("Glossy Color")
                  .description("Deliver glossy color pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_transmission_direct")
                  .sdna("passflag", SCE_PASS_TRANSM_DIRECT)
                  .label("Transmission Direct")
                  .description("Deliver transmission direct pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_transmission_indirect")
                  .sdna("passflag", SCE_PASS_TRANSM_INDIRECT)
                  .label("Transmission Indirect")
                  .description("Deliver transmission indirect pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_transmission_color")
                  .sdna("passflag", SCE_PASS_TRANSM_COLOR)
                  .label("Transmission Color")
                  .description("Deliver transmission color pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_subsurface_direct")
                  .sdna("passflag", SCE_PASS_SUBSURFACE_DIRECT)
                  .label("Subsurface Direct")
                  .description("Deliver subsurface direct pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_subsurface_indirect")
                  .sdna("passflag", SCE_PASS_SUBSURFACE_INDIRECT)
                  .label("Subsurface Indirect")
                  .description("Deliver subsurface indirect pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }

  prop_bool = srna.add_bool("use_pass_subsurface_color")
                  .sdna("passflag", SCE_PASS_SUBSURFACE_COLOR)
                  .label("Subsurface Color")
                  .description("Deliver subsurface color pass");
  if (scene) {
    prop_bool.update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");
  }
  else {
    prop_bool.editable(false);
  }
}

static void rna_def_freestyle_modules(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("FreestyleModules");
  rna::StructBuilder srna = rna::add_struct(brna, "FreestyleModules");
  srna.sdna("FreestyleSettings")
      .label("Style Modules")
      .description("A list of style modules (to be applied from top to bottom)");

  rna::FunctionBuilder func = srna.add_function("new", "rna_FreestyleSettings_module_add");
  func.description("Add a style module to scene render layer Freestyle settings").use_self_id();
  func.add_pointer("module")
      .struct_type("FreestyleModuleSettings")
      .label("")
      .description("Newly created style module")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_FreestyleSettings_module_remove");
  func.description("Remove a style module from scene render layer Freestyle settings")
      .use_self_id()
      .use_reports();
  func.add_pointer("module")
      .struct_type("FreestyleModuleSettings")
      .label("")
      .description("Style module to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_freestyle_linesets(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("Linesets");
  rna::StructBuilder srna = rna::add_struct(brna, "Linesets");
  srna.sdna("FreestyleSettings")
      .label("Line Sets")
      .description("Line sets for associating lines and style parameters");

  srna.add_pointer("active")
      .struct_type("FreestyleLineSet")
      .funcs("rna_FreestyleSettings_active_lineset_get")
      .label("Active Line Set")
      .description("Active line set being displayed")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("active_index", PROP_UNSIGNED)
      .funcs("rna_FreestyleSettings_active_lineset_index_get",
             "rna_FreestyleSettings_active_lineset_index_set",
             "rna_FreestyleSettings_active_lineset_index_range")
      .label("Active Line Set Index")
      .description("Index of active line set slot")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  rna::FunctionBuilder func = srna.add_function("new", "rna_FreestyleSettings_lineset_add");
  func.description("Add a line set to scene render layer Freestyle settings")
      .use_main()
      .use_self_id();
  func.add_string("name")
      .label("")
      .description("New name for the line set (not unique)")
      .default_value("LineSet")
      .required();
  func.add_pointer("lineset")
      .struct_type("FreestyleLineSet")
      .label("")
      .description("Newly created line set")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_FreestyleSettings_lineset_remove");
  func.description("Remove a line set from scene render layer Freestyle settings")
      .use_self_id()
      .use_reports();
  func.add_pointer("lineset")
      .struct_type("FreestyleLineSet")
      .label("")
      .description("Line set to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

void rna_def_freestyle_settings(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem edge_type_negation_items[] = {
      {0,
       "INCLUSIVE",
       0,
       "Inclusive",
       "Select feature edges satisfying the given edge type conditions"},
      {FREESTYLE_LINESET_FE_NOT,
       "EXCLUSIVE",
       0,
       "Exclusive",
       "Select feature edges not satisfying the given edge type conditions"},
  };

  static const EnumPropertyItem edge_type_combination_items[] = {
      {0,
       "OR",
       0,
       "Logical OR",
       "Select feature edges satisfying at least one of edge type conditions"},
      {FREESTYLE_LINESET_FE_AND,
       "AND",
       0,
       "Logical AND",
       "Select feature edges satisfying all edge type conditions"},
  };

  static const EnumPropertyItem collection_negation_items[] = {
      {0,
       "INCLUSIVE",
       0,
       "Inclusive",
       "Select feature edges belonging to some object in the group"},
      {FREESTYLE_LINESET_GR_NOT,
       "EXCLUSIVE",
       0,
       "Exclusive",
       "Select feature edges not belonging to any object in the group"},
  };

  static const EnumPropertyItem face_mark_negation_items[] = {
      {0,
       "INCLUSIVE",
       0,
       "Inclusive",
       "Select feature edges satisfying the given face mark conditions"},
      {FREESTYLE_LINESET_FM_NOT,
       "EXCLUSIVE",
       0,
       "Exclusive",
       "Select feature edges not satisfying the given face mark conditions"},
  };

  static const EnumPropertyItem face_mark_condition_items[] = {
      {0, "ONE", 0, "One Face", "Select a feature edge if either of its adjacent faces is marked"},
      {FREESTYLE_LINESET_FM_BOTH,
       "BOTH",
       0,
       "Both Faces",
       "Select a feature edge if both of its adjacent faces are marked"},
  };

  static const EnumPropertyItem freestyle_ui_mode_items[] = {
      {FREESTYLE_CONTROL_SCRIPT_MODE,
       "SCRIPT",
       0,
       "Python Scripting",
       "Advanced mode for using style modules written in Python"},
      {FREESTYLE_CONTROL_EDITOR_MODE,
       "EDITOR",
       0,
       "Parameter Editor",
       "Basic mode for interactive style parameter editing"},
  };

  static const EnumPropertyItem visibility_items[] = {
      {FREESTYLE_QI_VISIBLE, "VISIBLE", 0, "Visible", "Select visible feature edges"},
      {FREESTYLE_QI_HIDDEN, "HIDDEN", 0, "Hidden", "Select hidden feature edges"},
      {FREESTYLE_QI_RANGE,
       "RANGE",
       0,
       "Quantitative Invisibility",
       "Select feature edges within a range of quantitative invisibility (QI) values"},
  };

  /* FreestyleLineSet */

  rna::StructBuilder srna = rna::add_struct(brna, "FreestyleLineSet");
  srna.label("Freestyle Line Set")
      .description("Line set for associating lines and style parameters");

  /* access to line style settings is redirected through functions
   * to allow proper id-buttons functionality
   */
  srna.add_pointer("linestyle")
      .struct_type("FreestyleLineStyle")
      .editable()
      .never_null()
      .funcs("rna_FreestyleLineSet_linestyle_get", "rna_FreestyleLineSet_linestyle_set")
      .label("Line Style")
      .description("Line style settings")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_string("name")
      .sdna("name")
      .label("Line Set Name")
      .description("Line set name")
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .name_property();

  srna.add_bool("show_render")
      .sdna("flags", FREESTYLE_LINESET_ENABLED)
      .label("Render")
      .description("Enable or disable this line set during stroke rendering")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_by_visibility")
      .sdna("selection", FREESTYLE_SEL_VISIBILITY)
      .label("Selection by Visibility")
      .description("Select feature edges based on visibility")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_by_edge_types")
      .sdna("selection", FREESTYLE_SEL_EDGE_TYPES)
      .label("Selection by Edge Types")
      .description("Select feature edges based on edge types")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_by_collection")
      .sdna("selection", FREESTYLE_SEL_GROUP)
      .label("Selection by Collection")
      .description("Select feature edges based on a collection of objects")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_by_image_border")
      .sdna("selection", FREESTYLE_SEL_IMAGE_BORDER)
      .label("Selection by Image Border")
      .description("Select feature edges by image border (less memory consumption)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_by_face_marks")
      .sdna("selection", FREESTYLE_SEL_FACE_MARK)
      .label("Selection by Face Marks")
      .description("Select feature edges by face marks")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("edge_type_negation")
      .sdna_bitflag("flags")
      .items(edge_type_negation_items)
      .label("Edge Type Negation")
      .description("Specify either inclusion or exclusion of feature edges selected by edge types")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("edge_type_combination")
      .sdna_bitflag("flags")
      .items(edge_type_combination_items)
      .label("Edge Type Combination")
      .description("Specify a logical combination of selection conditions on feature edge types")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_pointer("collection")
      .sdna("group")
      .struct_type("Collection")
      .editable()
      .label("Collection")
      .description("A collection of objects based on which feature edges are selected")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("collection_negation")
      .sdna_bitflag("flags")
      .items(collection_negation_items)
      .label("Collection Negation")
      .description(
          "Specify either inclusion or exclusion of feature edges belonging to a "
          "collection of objects")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("face_mark_negation")
      .sdna_bitflag("flags")
      .items(face_mark_negation_items)
      .label("Face Mark Negation")
      .description("Specify either inclusion or exclusion of feature edges selected by face marks")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("face_mark_condition")
      .sdna_bitflag("flags")
      .items(face_mark_condition_items)
      .label("Face Mark Condition")
      .description("Specify a feature edge selection condition based on face marks")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_silhouette")
      .sdna("edge_types", FREESTYLE_FE_SILHOUETTE)
      .label("Silhouette")
      .description("Select silhouettes (edges at the boundary of visible and hidden faces)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_border")
      .sdna("edge_types", FREESTYLE_FE_BORDER)
      .label("Border")
      .description("Select border edges (open mesh edges)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_crease")
      .sdna("edge_types", FREESTYLE_FE_CREASE)
      .label("Crease")
      .description(
          "Select crease edges (those between two faces making an angle smaller "
          "than the Crease Angle)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_ridge_valley")
      .sdna("edge_types", FREESTYLE_FE_RIDGE_VALLEY)
      .label("Ridge & Valley")
      .description(
          "Select ridges and valleys (boundary lines between convex and concave areas of surface)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_suggestive_contour")
      .sdna("edge_types", FREESTYLE_FE_SUGGESTIVE_CONTOUR)
      .label("Suggestive Contour")
      .description("Select suggestive contours (almost silhouette/contour edges)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_material_boundary")
      .sdna("edge_types", FREESTYLE_FE_MATERIAL_BOUNDARY)
      .label("Material Boundary")
      .description("Select edges at material boundaries")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_contour")
      .sdna("edge_types", FREESTYLE_FE_CONTOUR)
      .label("Contour")
      .description("Select contours (outer silhouettes of each object)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_external_contour")
      .sdna("edge_types", FREESTYLE_FE_EXTERNAL_CONTOUR)
      .label("External Contour")
      .description(
          "Select external contours (outer silhouettes of occluding and occluded objects)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("select_edge_mark")
      .sdna("edge_types", FREESTYLE_FE_EDGE_MARK)
      .label("Edge Mark")
      .description("Select edge marks (edges annotated by Freestyle edge marks)")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_silhouette")
      .sdna("exclude_edge_types", FREESTYLE_FE_SILHOUETTE)
      .label("Silhouette")
      .description("Exclude silhouette edges")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_border")
      .sdna("exclude_edge_types", FREESTYLE_FE_BORDER)
      .label("Border")
      .description("Exclude border edges")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_crease")
      .sdna("exclude_edge_types", FREESTYLE_FE_CREASE)
      .label("Crease")
      .description("Exclude crease edges")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_ridge_valley")
      .sdna("exclude_edge_types", FREESTYLE_FE_RIDGE_VALLEY)
      .label("Ridge & Valley")
      .description("Exclude ridges and valleys")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_suggestive_contour")
      .sdna("exclude_edge_types", FREESTYLE_FE_SUGGESTIVE_CONTOUR)
      .label("Suggestive Contour")
      .description("Exclude suggestive contours")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_material_boundary")
      .sdna("exclude_edge_types", FREESTYLE_FE_MATERIAL_BOUNDARY)
      .label("Material Boundary")
      .description("Exclude edges at material boundaries")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_contour")
      .sdna("exclude_edge_types", FREESTYLE_FE_CONTOUR)
      .label("Contour")
      .description("Exclude contours")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_external_contour")
      .sdna("exclude_edge_types", FREESTYLE_FE_EXTERNAL_CONTOUR)
      .label("External Contour")
      .description("Exclude external contours")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("exclude_edge_mark")
      .sdna("exclude_edge_types", FREESTYLE_FE_EDGE_MARK)
      .label("Edge Mark")
      .description("Exclude edge marks")
      .icon(ICON_X)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_enum("visibility")
      .sdna("qi")
      .items(visibility_items)
      .label("Visibility")
      .description("Determine how to use visibility for feature edge selection")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_int("qi_start", PROP_UNSIGNED)
      .sdna("qi_start")
      .range(0, INT_MAX)
      .label("Start")
      .description("First QI value of the QI range")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_int("qi_end", PROP_UNSIGNED)
      .sdna("qi_end")
      .range(0, INT_MAX)
      .label("End")
      .description("Last QI value of the QI range")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  /* FreestyleModuleSettings */

  srna = rna::add_struct(brna, "FreestyleModuleSettings");
  srna.sdna("FreestyleModuleConfig")
      .label("Freestyle Module")
      .description("Style module configuration for specifying a style module");

  srna.add_pointer("script")
      .struct_type("Text")
      .editable()
      .label("Style Module")
      .description("Python script to define a style module")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use")
      .sdna("is_displayed", 1)
      .label("Use")
      .description("Enable or disable this style module during stroke rendering")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  /* FreestyleSettings */

  srna = rna::add_struct(brna, "FreestyleSettings");
  srna.sdna("FreestyleConfig")
      .nested(brna, "ViewLayer")
      .label("Freestyle Settings")
      .description("Freestyle settings for a ViewLayer data-block");

  prop = srna.add_collection("modules")
             .sdna("modules")
             .struct_type("FreestyleModuleSettings")
             .label("Style Modules")
             .description("A list of style modules (to be applied from top to bottom)");
  rna_def_freestyle_modules(brna, prop);

  srna.add_enum("mode")
      .sdna("mode")
      .items(freestyle_ui_mode_items)
      .label("Control Mode")
      .description("Select the Freestyle control mode")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_culling")
      .sdna("flags", FREESTYLE_CULLING)
      .label("Culling")
      .description("If enabled, out-of-view edges are ignored")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_suggestive_contours")
      .sdna("flags", FREESTYLE_SUGGESTIVE_CONTOURS_FLAG)
      .label("Suggestive Contours")
      .description("Enable suggestive contours")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_ridges_and_valleys")
      .sdna("flags", FREESTYLE_RIDGES_AND_VALLEYS_FLAG)
      .label("Ridges and Valleys")
      .description("Enable ridges and valleys")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_material_boundaries")
      .sdna("flags", FREESTYLE_MATERIAL_BOUNDARIES_FLAG)
      .label("Material Boundaries")
      .description("Enable material boundaries")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_smoothness")
      .sdna("flags", FREESTYLE_FACE_SMOOTHNESS_FLAG)
      .label("Face Smoothness")
      .description("Take face smoothness into account in view map calculation")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_bool("use_view_map_cache")
      .sdna("flags", FREESTYLE_VIEW_MAP_CACHE)
      .label("View Map Cache")
      .description(
          "Keep the computed view map and avoid recalculating it if mesh geometry is unchanged")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_use_view_map_cache_update");

  srna.add_bool("as_render_pass")
      .sdna("flags", FREESTYLE_AS_RENDER_PASS)
      .label("As Render Pass")
      .description(
          "Renders Freestyle output to a separate pass instead of overlaying it on the Combined "
          "pass")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_ViewLayer_pass_update");

  srna.add_float("sphere_radius")
      .sdna("sphere_radius")
      .default_value(1.0)
      .range(0.0, 1000.0)
      .label("Sphere Radius")
      .description("Sphere radius for computing curvatures")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_float("kr_derivative_epsilon")
      .default_value(0.0)
      .sdna("dkr_epsilon")
      .range(-1000.0, 1000.0)
      .label("Kr Derivative Epsilon")
      .description("Kr derivative epsilon for computing suggestive contours")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_float("crease_angle", PROP_ANGLE)
      .sdna("crease_angle")
      .range(0.0, DEG2RAD(180.0))
      .label("Crease Angle")
      .description("Angular threshold for detecting crease edges")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  prop = srna.add_collection("linesets")
             .sdna("linesets")
             .struct_type("FreestyleLineSet")
             .label("Line Sets");
  rna_def_freestyle_linesets(brna, prop);
}

static void rna_def_bake_data(BlenderRNA *brna)
{
  static const EnumPropertyItem bake_type_items[] = {
      //{R_BAKE_AO, "AO", 0, "Ambient Occlusion", "Bake ambient occlusion"},
      {R_BAKE_NORMALS, "NORMALS", 0, "Normals", "Bake normals"},
      {R_BAKE_DISPLACEMENT, "DISPLACEMENT", 0, "Displacement", "Bake displacement"},
      {R_BAKE_VECTOR_DISPLACEMENT,
       "VECTOR_DISPLACEMENT",
       0,
       "Vector Displacement",
       "Bake vector displacement"},
  };

  static const EnumPropertyItem displacement_space_items[] = {
      {R_BAKE_SPACE_OBJECT, "OBJECT", 0, "Object", "Bake the displacement in object space"},
      {R_BAKE_SPACE_TANGENT, "TANGENT", 0, "Tangent", "Bake the displacement in tangent space"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BakeSettings");
  srna.sdna("BakeData")
      .nested(brna, "RenderSettings")
      .label("Bake Data")
      .description("Bake data for a Scene data-block")
      .path_func("rna_BakeSettings_path");

  srna.add_enum("type")
      .items(bake_type_items)
      .label("Bake Type")
      .description("Choose shading information to bake into the image")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_pointer("cage_object")
      .label("Cage Object")
      .description(
          "Object to use as cage "
          "instead of calculating the cage from the active object with cage extrusion")
      .editable()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_string("filepath", PROP_FILEPATH)
      .label("File Path")
      .description("Image filepath to use when saving externally")
      .path_supports_blend_relative()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("width", PROP_PIXEL)
      .range(4, 10000)
      .label("Width")
      .description("Horizontal dimension of the baking map")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("height", PROP_PIXEL)
      .range(4, 10000)
      .label("Height")
      .description("Vertical dimension of the baking map")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("margin", PROP_PIXEL)
      .range(0, SHRT_MAX)
      .soft_range(0, 64)
      .label("Margin")
      .description("Extends the baked result as a post process filter")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("margin_type")
      .items(rna_enum_bake_margin_type_items)
      .label("Margin Type")
      .description("Algorithm to extend the baked result")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("max_ray_distance", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(1)
      .label("Max Ray Distance")
      .description(
          "The maximum ray distance for matching points between the active and "
          "selected objects. If zero, there is no limit.")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("cage_extrusion", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(1)
      .label("Cage Extrusion")
      .description(
          "Inflate the active object by the specified distance for baking. This helps matching to "
          "points nearer to the outside of the selected object meshes.")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("normal_space")
      .sdna_bitflag("normal_space")
      .items(rna_enum_normal_space_items)
      .label("Normal Space")
      .description("Choose normal space for baking")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("normal_r")
      .sdna_bitflag("normal_swizzle[0]")
      .items(rna_enum_normal_swizzle_items)
      .label("Normal Space")
      .description("Axis to bake in red channel")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("normal_g")
      .sdna_bitflag("normal_swizzle[1]")
      .items(rna_enum_normal_swizzle_items)
      .label("Normal Space")
      .description("Axis to bake in green channel")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("normal_b")
      .sdna_bitflag("normal_swizzle[2]")
      .items(rna_enum_normal_swizzle_items)
      .label("Normal Space")
      .description("Axis to bake in blue channel")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_pointer("image_settings")
      .never_null()
      .sdna("im_format")
      .struct_type("ImageFormatSettings")
      .label("Image Format");

  srna.add_enum("target")
      .items(rna_enum_bake_target_items)
      .label("Target")
      .description("Where to output the baked map")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("save_mode")
      .sdna_bitflag("save_mode")
      .items(rna_enum_bake_save_mode_items)
      .label("Save Mode")
      .description("Where to save baked image textures")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("view_from")
      .items(rna_enum_bake_view_from_items)
      .label("View From")
      .description("Source of reflection ray directions")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* flags */
  srna.add_bool("use_selected_to_active")
      .sdna("flag", R_BAKE_TO_ACTIVE)
      .label("Selected to Active")
      .description("Bake shading on the surface of selected objects to the active object")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_clear")
      .sdna("flag", R_BAKE_CLEAR)
      .label("Clear")
      .description("Clear Images before baking (internal only)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_split_materials")
      .sdna("flag", R_BAKE_SPLIT_MAT)
      .label("Split Materials")
      .description("Split external images per material (external only)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_automatic_name")
      .sdna("flag", R_BAKE_AUTO_NAME)
      .label("Automatic Name")
      .description("Automatically name the output file with the pass type (external only)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_cage")
      .sdna("flag", R_BAKE_CAGE)
      .label("Cage")
      .description("Cast rays to active object from a cage")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* custom passes flags */
  srna.add_bool("use_pass_emit")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_EMIT)
      .label("Emission")
      .description("Add emission contribution");

  srna.add_bool("use_pass_direct")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_DIRECT)
      .label("Direct")
      .description("Add direct lighting contribution")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_pass_indirect")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_INDIRECT)
      .label("Indirect")
      .description("Add indirect lighting contribution")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_pass_color")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_COLOR)
      .label("Color")
      .description("Color the pass")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_pass_diffuse")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_DIFFUSE)
      .label("Diffuse")
      .description("Add diffuse contribution")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_pass_glossy")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_GLOSSY)
      .label("Glossy")
      .description("Add glossy contribution")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_pass_transmission")
      .sdna("pass_filter", R_BAKE_PASS_FILTER_TRANSM)
      .label("Transmission")
      .description("Add transmission contribution")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum_flag("pass_filter")
      .sdna("pass_filter")
      .items(rna_enum_bake_pass_filter_type_items)
      .label("Pass Filter")
      .description("Passes to include in the active baking pass")
      .editable(false);

  srna.add_bool("use_multires")
      .sdna("flag", R_BAKE_MULTIRES)
      .label("Bake from Multires")
      .description("Bake directly from multires object")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_lores_mesh")
      .sdna("flag", R_BAKE_LORES_MESH)
      .label("Low Resolution Mesh")
      .description("Calculate heights against unsubdivided low resolution mesh")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("displacement_space")
      .sdna("displacement_space")
      .items(displacement_space_items)
      .label("Displacement Space")
      .description("Choose displacement space for baking")
      .update(NC_SCENE | ND_RENDER_OPTIONS);
}

static void rna_def_view_layers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ViewLayers");
  rna::StructBuilder srna = rna::add_struct(brna, "ViewLayers");
  srna.sdna("Scene").label("Render Layers").description("Collection of render layers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_ViewLayer_new");
  func.description("Add a view layer to scene").use_self_id().use_main();
  func.add_string("name")
      .label("")
      .description("New name for the view layer (not unique)")
      .default_value("ViewLayer")
      .required();
  func.add_pointer("result")
      .struct_type("ViewLayer")
      .label("")
      .description("Newly created view layer")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_ViewLayer_remove");
  func.description("Remove a view layer").use_self_id().use_main().use_reports();
  func.add_pointer("layer")
      .struct_type("ViewLayer")
      .label("")
      .description("View layer to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("move", "rna_ViewLayer_move");
  func.description("Move a view layer").use_self_id().use_main().use_reports();
  func.add_int("from_index")
      .label("From Index")
      .description("Index to move")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("Target index")
      .default_value(-1)
      .range(INT_MIN, INT_MAX)
      .soft_range(0, 10000)
      .required();
}

/* Render Views - MultiView */
static void rna_def_scene_render_view(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SceneRenderView");
  srna.label("Scene Render View")
      .description("Render viewpoint for 3D stereo and multiview rendering")
      .icon(ICON_RESTRICT_RENDER_OFF)
      .path_func("rna_SceneRenderView_path");

  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_SceneRenderView_name_set")
      .label("Name")
      .description("Render view name")
      .name_property()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_string("file_suffix")
      .sdna("suffix")
      .label("File Suffix")
      .description("Suffix added to the render images for this view")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_string("camera_suffix")
      .sdna("suffix")
      .label("Camera Suffix")
      .description(
          "Suffix to identify the cameras to use, and added to the render images for this view")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_bool("use")
      .sdna_negative("viewflag", SCE_VIEW_DISABLE)
      .animatable(false)
      .label("Enabled")
      .description("Disable or enable the render view")
      .update(NC_SCENE | ND_RENDER_OPTIONS | NC_NODE | ND_DISPLAY,
              "rna_SceneRenderView_use_update");
}

static void rna_def_render_views(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("RenderViews");
  rna::StructBuilder srna = rna::add_struct(brna, "RenderViews");
  srna.sdna("RenderData").label("Render Views").description("Collection of render views");

  srna.add_int("active_index", PROP_UNSIGNED)
      .sdna("actview")
      .funcs("rna_RenderSettings_active_view_index_get",
             "rna_RenderSettings_active_view_index_set",
             "rna_RenderSettings_active_view_index_range")
      .label("Active View Index")
      .description("Active index in render view array")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_pointer("active")
      .struct_type("SceneRenderView")
      .funcs("rna_RenderSettings_active_view_get", "rna_RenderSettings_active_view_set")
      .editable()
      .never_null()
      .label("Active Render View")
      .description("Active Render View")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  rna::FunctionBuilder func = srna.add_function("new", "rna_RenderView_new");
  func.description("Add a render view to scene").use_self_id();
  func.add_string("name")
      .label("")
      .description("New name for the render view (not unique)")
      .default_value("RenderView")
      .required();
  func.add_pointer("result")
      .struct_type("SceneRenderView")
      .label("")
      .description("Newly created render view")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_RenderView_remove");
  func.description("Remove a render view").use_main().use_reports().use_self_id();
  func.add_pointer("view")
      .struct_type("SceneRenderView")
      .label("")
      .description("Render view to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_image_format_stereo3d_format(BlenderRNA *brna)
{
  /* rna_enum_stereo3d_display_items, without (S3D_DISPLAY_PAGEFLIP) */
  static const EnumPropertyItem stereo3d_display_items[] = {
      {S3D_DISPLAY_ANAGLYPH,
       "ANAGLYPH",
       0,
       "Anaglyph",
       "Render views for left and right eyes as two differently filtered colors in a single image "
       "(anaglyph glasses are required)"},
      {S3D_DISPLAY_INTERLACE,
       "INTERLACE",
       0,
       "Interlace",
       "Render views for left and right eyes interlaced in a single image (3D-ready monitor is "
       "required)"},
      {S3D_DISPLAY_SIDEBYSIDE,
       "SIDEBYSIDE",
       0,
       "Side-by-Side",
       "Render views for left and right eyes side-by-side"},
      {S3D_DISPLAY_TOPBOTTOM,
       "TOPBOTTOM",
       0,
       "Top-Bottom",
       "Render views for left and right eyes one above another"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Stereo3dFormat");
  srna.sdna("Stereo3dFormat").label("Stereo Output").description("Settings for stereo output");

  srna.add_enum("display_mode")
      .sdna("display_mode")
      .items(stereo3d_display_items)
      .label("Stereo Mode")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");

  srna.add_enum("anaglyph_type")
      .items(rna_enum_stereo3d_anaglyph_type_items)
      .label("Anaglyph Type")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");

  srna.add_enum("interlace_type")
      .items(rna_enum_stereo3d_interlace_type_items)
      .label("Interlace Type")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");

  srna.add_bool("use_interlace_swap")
      .sdna("flag", S3D_INTERLACE_SWAP)
      .label("Swap Left/Right")
      .description("Swap left and right stereo channels")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");

  srna.add_bool("use_sidebyside_crosseyed")
      .sdna("flag", S3D_SIDEBYSIDE_CROSSEYED)
      .label("Cross-Eyed")
      .description("Right eye should see left image and vice versa")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");

  srna.add_bool("use_squeezed_frame")
      .sdna("flag", S3D_SQUEEZED_FRAME)
      .label("Squeezed Frame")
      .description("Combine both views in a squeezed image")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Stereo3dFormat_update");
}

/* use for render output and image save operator,
 * NOTE: there are some cases where the members act differently when this is
 * used from a scene, video formats can only be selected for render output
 * for example, this is checked by seeing if the ptr->owner_id is a Scene id */

static void rna_def_scene_image_format_data(BlenderRNA *brna)
{
#  ifdef WITH_IMAGE_OPENJPEG
  static const EnumPropertyItem jp2_codec_items[] = {
      {R_IMF_JP2_CODEC_JP2, "JP2", 0, "JP2", ""},
      {R_IMF_JP2_CODEC_J2K, "J2K", 0, "J2K", ""},
  };
#  endif

  static const EnumPropertyItem tiff_codec_items[] = {
      {R_IMF_TIFF_CODEC_NONE, "NONE", 0, "None", ""},
      {R_IMF_TIFF_CODEC_DEFLATE, "DEFLATE", 0, "Deflate", ""},
      {R_IMF_TIFF_CODEC_LZW, "LZW", 0, "LZW", ""},
      {R_IMF_TIFF_CODEC_PACKBITS, "PACKBITS", 0, "Pack Bits", ""},
  };

  static const EnumPropertyItem color_management_items[] = {
      {R_IMF_COLOR_MANAGEMENT_FOLLOW_SCENE, "FOLLOW_SCENE", 0, "Follow Scene", ""},
      {R_IMF_COLOR_MANAGEMENT_OVERRIDE, "OVERRIDE", 0, "Override", ""},
  };

  rna_def_image_format_stereo3d_format(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ImageFormatSettings");
  srna.sdna("ImageFormatData")
      .nested(brna, "Scene")
      .path_func("rna_ImageFormatSettings_path")
      .label("Image Format")
      .description("Settings for image formats");

  srna.add_enum("media_type")
      .sdna("media_type")
      .items(rna_enum_media_type_all_items)
      .funcs(nullptr,
             "rna_ImageFormatSettings_media_type_set",
             "rna_ImageFormatSettings_media_type_itemf")
      .label("Media Type")
      .description("The type of media to save")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_enum("file_format")
      .sdna("imtype")
      .items(rna_enum_image_type_all_items)
      .funcs(nullptr,
             "rna_ImageFormatSettings_file_format_set",
             "rna_ImageFormatSettings_file_format_itemf")
      .label("File Format")
      .description("File format to save the rendered images as")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_enum("color_mode")
      .sdna("color_mode")
      .items(rna_enum_image_color_mode_items)
      .funcs(nullptr, nullptr, "rna_ImageFormatSettings_color_mode_itemf")
      .label("Color Mode")
      .description(
          "Choose BW for saving grayscale images, BW+A for saving grayscale and alpha channels, "
          "RGB for saving red, green and blue channels, "
          "and RGBA for saving red, green, blue and alpha channels")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("color_depth")
      .sdna("depth")
      .items(rna_enum_image_color_depth_items)
      .funcs(nullptr, nullptr, "rna_ImageFormatSettings_color_depth_itemf")
      .label("Color Depth")
      .description("Bit depth per channel")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* was 'file_quality' */
  srna.add_int("quality", PROP_PERCENTAGE)
      .sdna("quality")
      .range(0, 100) /* 0 is needed for compression. */
      .label("Quality")
      .description("Quality for image formats that support lossy compression")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* was shared with file_quality */
  srna.add_int("compression", PROP_PERCENTAGE)
      .sdna("compress")
      .range(0, 100) /* 0 is needed for compression. */
      .label("Compression")
      .description(
          "Amount of time to determine best compression: "
          "0 = no compression with fast file output, "
          "100 = maximum lossless compression with slow file output")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_preview")
      .sdna("flag", R_IMF_FLAG_PREVIEW_JPG)
      .label("Preview")
      .description("When rendering animations, save JPG preview images in same directory")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* format specific */

  /* OpenEXR */
  srna.add_enum("exr_codec")
      .sdna("exr_codec")
      .items(rna_enum_exr_codec_items)
      .funcs(nullptr, nullptr, "rna_ImageFormatSettings_exr_codec_itemf")
      .label("Codec")
      .description("Compression codec settings for OpenEXR")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_exr_interleave")
      .sdna_negative("exr_flag", R_IMF_EXR_FLAG_MULTIPART)
      .label("Interleave")
      .description(
          "Use legacy interleaved storage of views, layers and passes for compatibility with "
          "applications that do not support more efficient multi-part OpenEXR files.")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

#  ifdef WITH_IMAGE_OPENJPEG
  /* JPEG 2000 */
  srna.add_bool("use_jpeg2k_ycc")
      .sdna("jp2_flag", R_IMF_JP2_FLAG_YCC)
      .label("YCC")
      .description("Save luminance-chrominance-chrominance channels instead of RGB colors")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_jpeg2k_cinema_preset")
      .sdna("jp2_flag", R_IMF_JP2_FLAG_CINE_PRESET)
      .label("Cinema")
      .description("Use OpenJPEG Cinema Preset")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_jpeg2k_cinema_48")
      .sdna("jp2_flag", R_IMF_JP2_FLAG_CINE_48)
      .label("Cinema (48)")
      .description("Use OpenJPEG Cinema Preset (48fps)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("jpeg2k_codec")
      .sdna("jp2_codec")
      .items(jp2_codec_items)
      .label("Codec")
      .description("Codec settings for JPEG 2000")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");
#  endif

  /* TIFF */
  srna.add_enum("tiff_codec")
      .sdna("tiff_codec")
      .items(tiff_codec_items)
      .label("Compression")
      .description("Compression mode for TIFF")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Cineon and DPX */

  srna.add_bool("use_cineon_log")
      .sdna("cineon_flag", R_IMF_CINEON_FLAG_LOG)
      .label("Log")
      .description("Convert to logarithmic color space")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("cineon_black")
      .sdna("cineon_black")
      .range(0, 1024)
      .label("Black")
      .description("Log conversion reference blackpoint")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("cineon_white")
      .sdna("cineon_white")
      .range(0, 1024)
      .label("White")
      .description("Log conversion reference whitepoint")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("cineon_gamma")
      .sdna("cineon_gamma")
      .range(0.0f, 10.0f)
      .label("Gamma")
      .description("Log conversion gamma")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* multiview */
  srna.add_enum("views_format")
      .sdna("views_format")
      .items(rna_enum_views_format_multiview_items)
      .funcs(nullptr, nullptr, "rna_ImageFormatSettings_views_format_itemf")
      .label("Views Format")
      .description("Format of multiview media")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_pointer("stereo_3d_format")
      .sdna("stereo3d_format")
      .never_null()
      .struct_type("Stereo3dFormat")
      .label("Stereo 3D Format")
      .description("Settings for stereo 3D");

  /* color management */
  srna.add_enum("color_management")
      .items(color_management_items)
      .label("Color Management")
      .description("Which color management settings to use for file saving")
      .funcs(nullptr, "rna_ImageFormatSettings_color_management_set")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_pointer("view_settings")
      .never_null()
      .struct_type("ColorManagedViewSettings")
      .label("View Settings")
      .description("Color management settings applied on image before saving");

  srna.add_pointer("display_settings")
      .never_null()
      .struct_type("ColorManagedDisplaySettings")
      .label("Display Settings")
      .description("Settings of device saved image would be displayed on");

  srna.add_pointer("linear_colorspace_settings")
      .never_null()
      .struct_type("ColorManagedInputColorspaceSettings")
      .label("Color Space Settings")
      .description("Output color space settings");

  srna.add_bool("has_linear_colorspace")
      .funcs("rna_ImageFormatSettings_has_linear_colorspace_get")
      .editable(false)
      .label("Has Linear Color Space")
      .description("File format expects linear color space");
}

static void rna_def_scene_ffmpeg_settings(BlenderRNA *brna)
{
  rna::StructBuilder srna;

#  ifdef WITH_FFMPEG
  /* Container types */
  static const EnumPropertyItem ffmpeg_format_items[] = {
      {FFMPEG_MPEG4, "MPEG4", 0, "MPEG-4", ""},
      {FFMPEG_MKV, "MKV", 0, "Matroska", ""},
      {FFMPEG_WEBM, "WEBM", 0, "WebM", ""},
      /* Legacy containers. */
      RNA_ENUM_ITEM_SEPR,
      {FFMPEG_AVI, "AVI", 0, "AVI", ""},
      {FFMPEG_DV, "DV", 0, "DV", ""},
      {FFMPEG_FLV, "FLASH", 0, "Flash", ""},
      {FFMPEG_MPEG1, "MPEG1", 0, "MPEG-1", ""},
      {FFMPEG_MPEG2, "MPEG2", 0, "MPEG-2", ""},
      {FFMPEG_OGG, "OGG", 0, "Ogg", ""},
      {FFMPEG_MOV, "QUICKTIME", 0, "QuickTime", ""},
  };

  static const EnumPropertyItem ffmpeg_codec_items[] = {
      {FFMPEG_CODEC_ID_NONE,
       "NONE",
       0,
       "No Video",
       "Disables video output, for audio-only renders"},
      {FFMPEG_CODEC_ID_AV1, "AV1", 0, "AV1", ""},
      {FFMPEG_CODEC_ID_H264, "H264", 0, "H.264", ""},
      {FFMPEG_CODEC_ID_H265, "H265", 0, "H.265 / HEVC", ""},
      {FFMPEG_CODEC_ID_VP9, "WEBM", 0, "WebM / VP9", ""},
      /* Legacy / rare codecs. */
      RNA_ENUM_ITEM_SEPR,
      {FFMPEG_CODEC_ID_DNXHD, "DNXHD", 0, "DNxHD", ""},
      {FFMPEG_CODEC_ID_DVVIDEO, "DV", 0, "DV", ""},
      {FFMPEG_CODEC_ID_FFV1, "FFV1", 0, "FFmpeg video codec #1", ""},
      {FFMPEG_CODEC_ID_FLV1, "FLASH", 0, "Flash Video", ""},
      {FFMPEG_CODEC_ID_HUFFYUV, "HUFFYUV", 0, "HuffYUV", ""},
      {FFMPEG_CODEC_ID_MPEG1VIDEO, "MPEG1", 0, "MPEG-1", ""},
      {FFMPEG_CODEC_ID_MPEG2VIDEO, "MPEG2", 0, "MPEG-2", ""},
      {FFMPEG_CODEC_ID_MPEG4, "MPEG4", 0, "MPEG-4 (divx)", ""},
      {FFMPEG_CODEC_ID_PNG, "PNG", 0, "PNG", ""},
      {FFMPEG_CODEC_ID_PRORES, "PRORES", 0, "ProRes", ""},
      {FFMPEG_CODEC_ID_QTRLE, "QTRLE", 0, "QuickTime Animation", ""},
      {FFMPEG_CODEC_ID_THEORA, "THEORA", 0, "Theora", ""},
  };

  /* Recommendations come from the FFmpeg wiki, https://trac.ffmpeg.org/wiki/Encode/VP9.
   * The label for BEST has been changed to "Slowest" so that it fits the "Encoding Speed"
   * property label in the UI. */
  static const EnumPropertyItem ffmpeg_preset_items[] = {
      {FFM_PRESET_BEST,
       "BEST",
       0,
       "Slowest",
       "Recommended if you have lots of time and want the best compression efficiency"},
      {FFM_PRESET_GOOD, "GOOD", 0, "Good", "The default and recommended for most applications"},
      {FFM_PRESET_REALTIME, "REALTIME", 0, "Realtime", "Recommended for fast encoding"},
  };

  static const EnumPropertyItem ffmpeg_encoder_items[] = {
      {FFM_ENCODER_SOFTWARE,
       "SOFTWARE",
       0,
       "Software",
       "Encode video on the CPU. This is usually slowest, but can be better quality or smaller "
       "file size"},
      {FFM_ENCODER_HARDWARE,
       "HARDWARE",
       0,
       "Hardware",
       "Encode video using hardware acceleration when available. This is usually faster, but can "
       "result in lower quality or larger file size"},
  };

  static const EnumPropertyItem ffmpeg_prores_profiles_items[] = {
      {FFM_PRORES_PROFILE_422_PROXY, "422_PROXY", 0, "ProRes 422 Proxy", ""},
      {FFM_PRORES_PROFILE_422_LT, "422_LT", 0, "ProRes 422 LT", ""},
      {FFM_PRORES_PROFILE_422_STD, "422_STD", 0, "ProRes 422", ""},
      {FFM_PRORES_PROFILE_422_HQ, "422_HQ", 0, "ProRes 422 HQ", ""},
      {FFM_PRORES_PROFILE_4444, "4444", 0, "ProRes 4444", ""},
      {FFM_PRORES_PROFILE_4444_XQ, "4444_XQ", 0, "ProRes 4444 XQ", ""},
  };

  static const EnumPropertyItem ffmpeg_crf_items[] = {
      {FFM_CRF_NONE,
       "NONE",
       0,
       "Constant Bitrate",
       "Configure constant bit rate, rather than constant output quality"},
      {FFM_CRF_LOSSLESS, "LOSSLESS", 0, "Lossless", ""},
      {FFM_CRF_PERC_LOSSLESS, "PERC_LOSSLESS", 0, "Perceptually Lossless", ""},
      {FFM_CRF_HIGH, "HIGH", 0, "High Quality", ""},
      {FFM_CRF_MEDIUM, "MEDIUM", 0, "Medium Quality", ""},
      {FFM_CRF_LOW, "LOW", 0, "Low Quality", ""},
      {FFM_CRF_VERYLOW, "VERYLOW", 0, "Very Low Quality", ""},
      {FFM_CRF_LOWEST, "LOWEST", 0, "Lowest Quality", ""},
      {FFM_CRF_CUSTOM, "CUSTOM", 0, "Custom Quality", "Set a custom Constant Rate Factor (CRF)."},
  };

  static const EnumPropertyItem ffmpeg_audio_codec_items[] = {
      {FFMPEG_CODEC_ID_NONE,
       "NONE",
       0,
       "No Audio",
       "Disables audio output, for video-only renders"},
      {FFMPEG_CODEC_ID_AAC, "AAC", 0, "AAC", ""},
      {FFMPEG_CODEC_ID_AC3, "AC3", 0, "AC3", ""},
      {FFMPEG_CODEC_ID_FLAC, "FLAC", 0, "FLAC", ""},
      {FFMPEG_CODEC_ID_MP2, "MP2", 0, "MP2", ""},
      {FFMPEG_CODEC_ID_MP3, "MP3", 0, "MP3", ""},
      {FFMPEG_CODEC_ID_OPUS, "OPUS", 0, "Opus", ""},
      {FFMPEG_CODEC_ID_PCM_S16LE, "PCM", 0, "PCM", ""},
      {FFMPEG_CODEC_ID_VORBIS, "VORBIS", 0, "Vorbis", ""},
  };
#  endif

  static const EnumPropertyItem audio_channel_items[] = {
      {FFM_CHANNELS_MONO, "MONO", 0, "Mono", "Set audio channels to mono"},
      {FFM_CHANNELS_STEREO, "STEREO", 0, "Stereo", "Set audio channels to stereo"},
      {FFM_CHANNELS_SURROUND4, "SURROUND4", 0, "4 Channels", "Set audio channels to 4 channels"},
      {FFM_CHANNELS_SURROUND51,
       "SURROUND51",
       0,
       "5.1 Surround",
       "Set audio channels to 5.1 surround sound"},
      {FFM_CHANNELS_SURROUND71,
       "SURROUND71",
       0,
       "7.1 Surround",
       "Set audio channels to 7.1 surround sound"},
  };

  srna = rna::add_struct(brna, "FFmpegSettings");
  srna.sdna("FFMpegCodecData")
      .path_func("rna_FFmpegSettings_path")
      .label("FFmpeg Settings")
      .description("FFmpeg related settings for the scene");

#  ifdef WITH_FFMPEG
  srna.add_enum("format")
      .sdna_bitflag("type")
      .animatable(false)
      .items(ffmpeg_format_items)
      .default_value(FFMPEG_MKV)
      .label("Container")
      .description("Output file container")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_enum("codec")
      .sdna_bitflag("codec")
      .animatable(false)
      .items(ffmpeg_codec_items)
      .default_value(FFMPEG_CODEC_ID_H264)
      .label("Video Codec")
      .description("FFmpeg codec to use for video output")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_FFmpegSettings_codec_update");

  srna.add_int("video_bitrate")
      .sdna("video_bitrate")
      .animatable(false)
      .label("Bitrate")
      .description("Video bitrate (kbit/s)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("minrate")
      .sdna("rc_min_rate")
      .animatable(false)
      .label("Min Rate")
      .description("Rate control: min rate (kbit/s)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("maxrate")
      .sdna("rc_max_rate")
      .animatable(false)
      .label("Max Rate")
      .description("Rate control: max rate (kbit/s)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("muxrate")
      .sdna("mux_rate")
      .animatable(false)
      .range(0, 100000000)
      .label("Mux Rate")
      .description("Mux rate (bits/second)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("gopsize")
      .sdna("gop_size")
      .animatable(false)
      .range(0, 500)
      .default_value(25)
      .label("Keyframe Interval")
      .description(
          "Distance between key frames, also known as GOP size; "
          "influences file size and seekability")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("max_b_frames")
      .sdna("max_b_frames")
      .animatable(false)
      .range(0, 16)
      .label("Max B-Frames")
      .description(
          "Maximum number of B-frames between non-B-frames; influences file size and seekability")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_max_b_frames")
      .sdna("flags", FFMPEG_USE_MAX_B_FRAMES)
      .animatable(false)
      .label("Use Max B-Frames")
      .description("Set a maximum number of B-frames")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("buffersize")
      .sdna("rc_buffer_size")
      .animatable(false)
      .range(0, 2000)
      .label("Buffersize")
      .description("Rate control: buffer size (kb)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("packetsize")
      .sdna("mux_packet_size")
      .animatable(false)
      .range(0, 16384)
      .label("Mux Packet Size")
      .description("Mux packet size (byte)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("constant_rate_factor")
      .sdna("constant_rate_factor")
      .animatable(false)
      .items(ffmpeg_crf_items)
      .default_value(FFM_CRF_MEDIUM)
      .label("Output Quality")
      .description("Constant Rate Factor (CRF); tradeoff between video quality and file size")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("custom_constant_rate_factor")
      .sdna("custom_constant_rate_factor")
      .animatable(false)
      .range(0, 63)
      .label("CRF")
      .description(
          "A smaller Constant Rate Factor (CRF) results in better video quality but larger file "
          "size. "
          "The range of allowed CRF values is dependent on the codec.")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("encoder")
      .sdna("encoder")
      .animatable(false)
      .items(ffmpeg_encoder_items)
      .default_value(FFM_ENCODER_SOFTWARE)
      .label("Encoder")
      .description("Video encoding device")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("hardware_encoder_available")
      .funcs("rna_FFmpegSettings_hardware_encoder_available_get")
      .editable(false)
      .label("Hardware Encoder Available")
      .description(
          "Whether hardware video encoding is likely to be available for the "
          "current codec, bit depth, quality and resolution settings");

  srna.add_enum("ffmpeg_preset")
      .sdna_bitflag("ffmpeg_preset")
      .animatable(false)
      .items(ffmpeg_preset_items)
      .default_value(FFM_PRESET_GOOD)
      .label("Encoding Speed")
      .description("Tradeoff between encoding speed and compression ratio")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("ffmpeg_prores_profile")
      .sdna_bitflag("ffmpeg_prores_profile")
      .animatable(false)
      .items(ffmpeg_prores_profiles_items)
      .default_value(FFM_PRORES_PROFILE_422_STD)
      .label("Profile")
      .description("ProRes Profile")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_autosplit")
      .sdna("flags", FFMPEG_AUTOSPLIT_OUTPUT)
      .animatable(false)
      .label("Autosplit Output")
      .description("Autosplit output at 2GB boundary")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_lossless_output")
      .sdna("flags", FFMPEG_LOSSLESS_OUTPUT)
      .animatable(false)
      .funcs(nullptr, "rna_FFmpegSettings_lossless_output_set")
      .label("Lossless Output")
      .description("Use lossless output for video streams")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* FFMPEG Audio. */
  srna.add_enum("audio_codec")
      .sdna_bitflag("audio_codec")
      .animatable(false)
      .items(ffmpeg_audio_codec_items)
      .label("Audio Codec")
      .description("FFmpeg audio codec to use")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("audio_bitrate")
      .sdna("audio_bitrate")
      .animatable(false)
      .range(32, 2048)
      .label("Bitrate")
      .description("Audio bitrate (kb/s)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("audio_volume")
      .sdna("audio_volume")
      .animatable(false)
      .range(0.0f, 1.0f)
      .label("Volume")
      .description("Audio volume")
      .translation_context(BLT_I18NCONTEXT_ID_SOUND)
      .update(NC_SCENE | ND_RENDER_OPTIONS);
#  endif

  /* the following two "ffmpeg" settings are general audio settings */
  srna.add_int("audio_mixrate")
      .sdna("audio_mixrate")
      .animatable(false)
      .range(8000, 192000)
      .label("Sample Rate")
      .description("Audio sample rate (samples/s)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("audio_channels")
      .sdna("audio_channels")
      .animatable(false)
      .items(audio_channel_items)
      .label("Audio Channels")
      .description("Audio channel count");
}

static void rna_def_scene_render_data(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem pixel_size_items[] = {
      {0, "AUTO", 0, "Automatic", "Automatic pixel size, depends on the user interface scale"},
      {1, "1", 0, "1" BLI_STR_UTF8_MULTIPLICATION_SIGN, "Render at full resolution"},
      {2, "2", 0, "2" BLI_STR_UTF8_MULTIPLICATION_SIGN, "Render at 50% resolution"},
      {4, "4", 0, "4" BLI_STR_UTF8_MULTIPLICATION_SIGN, "Render at 25% resolution"},
      {8, "8", 0, "8" BLI_STR_UTF8_MULTIPLICATION_SIGN, "Render at 12.5% resolution"},
  };

  static const EnumPropertyItem anisotropic_items[] = {
      {1, "FILTER_0", 0, "Off", "Turn off anisotropic filtering"},
      {2,
       "FILTER_2",
       0,
       "2" BLI_STR_UTF8_MULTIPLICATION_SIGN,
       "Use 2 samples for anisotropic filtering"},
      {4,
       "FILTER_4",
       0,
       "4" BLI_STR_UTF8_MULTIPLICATION_SIGN,
       "Use 4 samples for anisotropic filtering"},
      {8,
       "FILTER_8",
       0,
       "8" BLI_STR_UTF8_MULTIPLICATION_SIGN,
       "Use 8 samples for anisotropic filtering"},
      {16,
       "FILTER_16",
       0,
       "16" BLI_STR_UTF8_MULTIPLICATION_SIGN,
       "Use 16 samples for anisotropic filtering"},
  };

  static const EnumPropertyItem threads_mode_items[] = {
      {0,
       "AUTO",
       0,
       "Auto-Detect",
       "Automatically determine the number of threads, based on CPUs"},
      {R_FIXED_THREADS, "FIXED", 0, "Fixed", "Manually determine the number of threads"},
  };

  static const EnumPropertyItem engine_items[] = {
      {0, "BLENDER_EEVEE", 0, "EEVEE", ""},
  };

  static const EnumPropertyItem freestyle_thickness_items[] = {
      {R_LINE_THICKNESS_ABSOLUTE,
       "ABSOLUTE",
       0,
       "Absolute",
       "Specify unit line thickness in pixels"},
      {R_LINE_THICKNESS_RELATIVE,
       "RELATIVE",
       0,
       "Relative",
       "Unit line thickness is scaled by the proportion of the present vertical image "
       "resolution to 480 pixels"},
  };

  static const EnumPropertyItem views_format_items[] = {
      {SCE_VIEWS_FORMAT_STEREO_3D,
       "STEREO_3D",
       0,
       "Stereo 3D",
       "Single stereo camera system, adjust the stereo settings in the camera panel"},
      {SCE_VIEWS_FORMAT_MULTIVIEW,
       "MULTIVIEW",
       0,
       "Multi-View",
       "Multi camera system, adjust the cameras individually"},
  };

  static const EnumPropertyItem motion_blur_position_items[] = {
      {SCE_MB_START, "START", 0, "Start on Frame", "The shutter opens at the current frame"},
      {SCE_MB_CENTER,
       "CENTER",
       0,
       "Center on Frame",
       "The shutter is open during the current frame"},
      {SCE_MB_END, "END", 0, "End on Frame", "The shutter closes at the current frame"},
  };

  static const EnumPropertyItem hair_shape_type_items[] = {
      {SCE_HAIR_SHAPE_STRAND, "STRAND", 0, "Strand", ""},
      {SCE_HAIR_SHAPE_STRIP, "STRIP", 0, "Strip", ""},
      {SCE_HAIR_SHAPE_CYLINDER, "CYLINDER", 0, "Cylinder", ""},
  };

  static const EnumPropertyItem meta_input_items[] = {
      {0, "SCENE", 0, "Scene", "Use metadata from the current scene"},
      {R_STAMP_STRIPMETA,
       "STRIPS",
       0,
       "Sequencer Strips",
       "Use metadata from the strips in the sequencer"},
  };

  static const EnumPropertyItem compositor_device_items[] = {
      {SCE_COMPOSITOR_DEVICE_CPU, "CPU", 0, "CPU", ""},
      {SCE_COMPOSITOR_DEVICE_GPU, "GPU", 0, "GPU", ""},
  };

  static const EnumPropertyItem compositor_precision_items[] = {
      {SCE_COMPOSITOR_PRECISION_AUTO,
       "AUTO",
       0,
       "Auto",
       "Full precision for final renders, half precision otherwise"},
      {SCE_COMPOSITOR_PRECISION_FULL, "FULL", 0, "Full", "Full precision"},
  };

  static const EnumPropertyItem compositor_denoise_device_items[] = {
      {SCE_COMPOSITOR_DENOISE_DEVICE_AUTO,
       "AUTO",
       0,
       "Auto",
       "Use the same device used by the compositor to process the denoise node"},
      {SCE_COMPOSITOR_DENOISE_DEVICE_CPU,
       "CPU",
       0,
       "CPU",
       "Use the CPU to process the denoise node"},
      {SCE_COMPOSITOR_DENOISE_DEVICE_GPU,
       "GPU",
       0,
       "GPU",
       "Use the GPU to process the denoise node if available, otherwise fallback to CPU"},
  };

  static const EnumPropertyItem compositor_denoise_quality_items[] = {
      {SCE_COMPOSITOR_DENOISE_HIGH, "HIGH", 0, "High", "High quality"},
      {SCE_COMPOSITOR_DENOISE_BALANCED,
       "BALANCED",
       0,
       "Balanced",
       "Balanced between performance and quality"},
      {SCE_COMPOSITOR_DENOISE_FAST, "FAST", 0, "Fast", "High performance"},
  };

  rna_def_scene_ffmpeg_settings(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "RenderSettings");
  srna.sdna("RenderData")
      .nested(brna, "Scene")
      .path_func("rna_RenderSettings_path")
      .label("Render Data")
      .description("Rendering settings for a Scene data-block");

  /* Render Data */
  srna.add_pointer("image_settings")
      .never_null()
      .sdna("im_format")
      .struct_type("ImageFormatSettings")
      .label("Image Format");

  srna.add_int("resolution_x", PROP_PIXEL)
      .sdna("xsch")
      .proportional()
      .animatable(false)
      .range(4, 65536)
      .label("Resolution X")
      .description("Number of horizontal pixels in the rendered image")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneCamera_update");

  srna.add_int("resolution_y", PROP_PIXEL)
      .sdna("ysch")
      .proportional()
      .animatable(false)
      .range(4, 65536)
      .label("Resolution Y")
      .description("Number of vertical pixels in the rendered image")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneCamera_update");

  srna.add_int("resolution_percentage", PROP_PERCENTAGE)
      .sdna("size")
      .animatable(false)
      .range(1, SHRT_MAX)
      .soft_range(1, 100)
      .step(10)
      .label("Resolution Scale")
      .description("Percentage scale for render resolution")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneSequencer_update");

  srna.add_enum("preview_pixel_size")
      .sdna("preview_pixel_size")
      .items(pixel_size_items)
      .label("Pixel Size")
      .description("Pixel size for viewport rendering")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("pixel_aspect_x")
      .sdna("xasp")
      .proportional()
      .animatable(false)
      .range(1.0f, 200.0f)
      .label("Pixel Aspect X")
      .description("Horizontal aspect ratio - for anamorphic or non-square pixel output")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneCamera_update");

  srna.add_float("pixel_aspect_y")
      .sdna("yasp")
      .proportional()
      .animatable(false)
      .range(1.0f, 200.0f)
      .label("Pixel Aspect Y")
      .description("Vertical aspect ratio - for anamorphic or non-square pixel output")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneCamera_update");

  /* Pixels per meters (also DPI). */
  srna.add_float("ppm_factor")
      .sdna("ppm_factor")
      .animatable(false)
      .range(1e-5f, 1e6f)
      .soft_range(0.0001f, 10000.0f)
      .step(2)
      .precision(2)
      .label("PPM Factor")
      .description(
          "The pixel density meta-data written to supported image formats. "
          "This value is multiplied by the PPM-base which defines the unit "
          "(typically inches or meters)");

  srna.add_float("ppm_base")
      .sdna("ppm_base")
      .animatable(false)
      .range(1e-5f, 1e6f)
      /* Important to show at least 3 decimal points because multiple presets set this to 1.001. */
      .soft_range(0.0001f, 10000.0f)
      .step(2)
      .precision(4)
      .label("PPM Base")
      .description("The base unit for pixels per meter.");

  srna.add_pointer("ffmpeg")
      .struct_type("FFmpegSettings")
      .sdna("ffcodecdata")
      .never_unlink()
      .never_null()
      .label("FFmpeg Settings")
      .description("FFmpeg related settings for the scene");

  srna.add_int("fps")
      .sdna("frs_sec")
      .animatable(false)
      .range(1, SHRT_MAX)
      .soft_range(1, 240)
      .label("FPS")
      .description("Framerate, expressed in frames per second")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_fps_update");

  srna.add_float("fps_base")
      .sdna("frs_sec_base")
      .animatable(false)
      .range(1e-5f, 1e6f)
      /* Important to show at least 3 decimal points because multiple presets set this to 1.001. */
      .soft_range(0.1f, 120.0f)
      .step(2)
      .label("FPS Base")
      .description("Framerate base")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_fps_update");

  /* frame mapping */
  srna.add_int("frame_map_old")
      .sdna("framapto")
      .animatable(false)
      .range(1, 900)
      .label("Frame Map Old")
      .description("Old mapping value in frames")
      .update(NC_SCENE | ND_FRAME, "rna_Scene_framelen_update");

  srna.add_int("frame_map_new")
      .sdna("images")
      .animatable(false)
      .range(1, 900)
      .label("Frame Map New")
      .description("How many frames the Map Old will last")
      .update(NC_SCENE | ND_FRAME, "rna_Scene_framelen_update");

  srna.add_float("dither_intensity")
      .sdna("dither_intensity")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 2.0)
      .step(0.1)
      .precision(2)
      .label("Dither Intensity")
      .description("Amount of dithering noise added to the rendered image to break up banding")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("filter_size", PROP_PIXEL)
      .sdna("gauss")
      .range(0.0f, 500.0f)
      .soft_range(0.01f, 10.0f)
      .step(1)
      .precision(2)
      .label("Filter Size")
      .description("Width over which the reconstruction filter combines samples")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("film_transparent")
      .sdna("alphamode", R_ALPHAPREMUL)
      .label("Transparent")
      .description(
          "World background is transparent, for compositing the render over another background")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  srna.add_bool("use_freestyle")
      .animatable(false)
      .sdna("mode", R_EDGE_FRS)
      .label("Use Freestyle")
      .description("Draw stylized strokes using Freestyle")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_use_freestyle_update");

  /* threads */
  srna.add_int("threads")
      .sdna("threads")
      .range(1, BLENDER_MAX_THREADS)
      .funcs("rna_RenderSettings_threads_get")
      .label("Threads")
      .description(
          "Maximum number of CPU cores to use simultaneously while rendering "
          "(for multi-core/CPU systems)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("threads_mode")
      .sdna_bitflag("mode")
      .items(threads_mode_items)
      .funcs("rna_RenderSettings_threads_mode_get")
      .label("Threads Mode")
      .description("Determine the amount of render threads used")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* motion blur */
  srna.add_bool("use_motion_blur")
      .sdna("mode", R_MBLUR)
      .label("Motion Blur")
      .description("Use multi-sampled 3D scene motion blur")
      .animatable(false)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  srna.add_float("motion_blur_shutter", PROP_FACTOR)
      .range(0.0f, FLT_MAX)
      .soft_range(0.01f, 1.0f)
      .step(1)
      .precision(2)
      .label("Shutter")
      .description("Time taken in frames between shutter open and close")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  srna.add_enum("motion_blur_position")
      .items(motion_blur_position_items)
      .label("Motion Blur Position")
      .description(
          "Offset for the shutter's time interval, "
          "allows to change the motion blur trails")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_pointer("motion_blur_shutter_curve")
      .never_null()
      .sdna("mblur_shutter_curve")
      .struct_type("CurveMapping")
      .label("Shutter Curve")
      .description("Curve defining the shutter's openness over time");

  /* Hairs */
  srna.add_enum("hair_type")
      .items(hair_shape_type_items)
      .label("Curves Shape Type")
      .description("Curves shape type")
      .translation_context(BLT_I18NCONTEXT_ID_CURVES)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  srna.add_int("hair_subdiv")
      .range(0, 3)
      .label("Additional Subdivision")
      .description("Additional subdivision along the curves")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  /* Performance */
  srna.add_bool("use_high_quality_normals")
      .sdna("perf_flag", SCE_PERF_HQ_NORMALS)
      .label("High Quality Normals")
      .description("Use high quality tangent space at the cost of lower performance")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_mesh_quality_update");

  srna.add_enum("anisotropic_filter")
      .sdna("anisotropic_filter")
      .items(anisotropic_items)
      .label("Anisotropic Filtering")
      .description("Quality of anisotropic filtering in materials")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_update");

  /* border */
  srna.add_bool("use_border")
      .sdna("mode", R_BORDER)
      .animatable(false)
      .label("Render Region")
      .description("Render a user-defined render region, within the frame size")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("border_min_x")
      .sdna("border.xmin")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Region Minimum X")
      .description("Minimum X value for the render region")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("border_min_y")
      .sdna("border.ymin")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Region Minimum Y")
      .description("Minimum Y value for the render region")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("border_max_x")
      .sdna("border.xmax")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Region Maximum X")
      .description("Maximum X value for the render region")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("border_max_y")
      .sdna("border.ymax")
      .range(0.0f, 1.0f)
      .animatable(false)
      .label("Region Maximum Y")
      .description("Maximum Y value for the render region")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_crop_to_border")
      .sdna("mode", R_CROP)
      .animatable(false)
      .label("Crop to Render Region")
      .description("Crop the rendered frame to the defined render region size")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_placeholder")
      .sdna("mode", R_TOUCH)
      .animatable(false)
      .label("Placeholders")
      .description(
          "Create empty placeholder files while rendering frames (similar to Unix 'touch')")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_overwrite")
      .sdna_negative("mode", R_NO_OVERWRITE)
      .label("Overwrite")
      .description("Overwrite existing files while rendering")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("save_output")
      .sdna("mode", R_SAVE_OUTPUT)
      .label("Save Output")
      .description("Write frames to disk for animation renders")
      .animatable(false)
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  srna.add_bool("use_compositing")
      .sdna("scemode", R_DOCOMP)
      .animatable(false)
      .label("Compositing")
      .description(
          "Process the render result through the compositing pipeline, "
          "if a compositing node group is assigned to the scene")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_sequencer")
      .sdna("scemode", R_DOSEQ)
      .animatable(false)
      .label("Sequencer")
      .description(
          "Process the render (and composited) result through the video sequence "
          "editor pipeline, if sequencer strips exist")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  prop = srna.add_bool("use_file_extension")
             .sdna("scemode", R_EXTENSION)
             .animatable(false)
             .label("File Extensions")
             .description(
                 "Add the file format extensions to the rendered file name (eg: filename + .jpg)")
             .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

#  if 0 /* moved */
  prop = srna.add_enum("file_format")
      .sdna("imtype")
      .items(rna_enum_image_type_all_items)
      .funcs(nullptr, "rna_RenderSettings_file_format_set")
      .label("File Format")
      .description("File format to save the rendered images as")
      .update(NC_SCENE | ND_RENDER_OPTIONS);
#  endif

  srna.add_string("file_extension")
      .funcs("rna_SceneRender_file_ext_get", "rna_SceneRender_file_ext_length")
      .label("Extension")
      .description("The file extension used for saving renders")
      .editable(false);

  srna.add_bool("is_movie_format")
      .funcs("rna_RenderSettings_is_movie_format_get")
      .editable(false)
      .label("Movie Format")
      .description("When true the format is a movie");

  srna.add_bool("use_lock_interface")
      .sdna("use_lock_interface", 1)
      .animatable(false)
      .icon(ICON_UNLOCKED, true)
      .label("Lock Interface")
      .description(
          "Lock interface during rendering in favor of giving more memory to the renderer")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("pic")
      .path_output()
      .path_supports_blend_relative()
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_RENDER_OUTPUT)
      .label("Output Path")
      .description(
          "Directory/name to save animations, # characters define the position "
          "and padding of frame numbers")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_render_output_update");

  /* Render result EXR cache. */
  srna.add_bool("use_render_cache")
      .sdna("scemode", R_EXR_CACHE_FILE)
      .animatable(false)
      .label("Cache Result")
      .description(
          "Save render cache to EXR files (useful for heavy compositing, "
          "Note: affects indirectly rendered scenes)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* stamp */

  srna.add_bool("use_stamp_time")
      .sdna("stamp", R_STAMP_TIME)
      .label("Stamp Time")
      .description("Include the rendered frame timecode as HH:MM:SS.FF in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_date")
      .sdna("stamp", R_STAMP_DATE)
      .label("Stamp Date")
      .description("Include the current date in image/video metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_frame")
      .sdna("stamp", R_STAMP_FRAME)
      .label("Stamp Frame")
      .description("Include the frame number in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_frame_range")
      .sdna("stamp", R_STAMP_FRAME_RANGE)
      .label("Stamp Frame")
      .description("Include the rendered frame range in image/video metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_camera")
      .sdna("stamp", R_STAMP_CAMERA)
      .label("Stamp Camera")
      .description("Include the name of the active camera in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_lens")
      .sdna("stamp", R_STAMP_CAMERALENS)
      .label("Stamp Lens")
      .description("Include the active camera's lens in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_scene")
      .sdna("stamp", R_STAMP_SCENE)
      .label("Stamp Scene")
      .description("Include the name of the active scene in image/video metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_note")
      .sdna("stamp", R_STAMP_NOTE)
      .label("Stamp Note")
      .description("Include a custom note in image/video metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_marker")
      .sdna("stamp", R_STAMP_MARKER)
      .label("Stamp Marker")
      .description("Include the name of the last marker in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_filename")
      .sdna("stamp", R_STAMP_FILENAME)
      .label("Stamp Filename")
      .description("Include the .blend filename in image/video metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_sequencer_strip")
      .sdna("stamp", R_STAMP_SEQSTRIP)
      .label("Stamp Sequence Strip")
      .description("Include the name of the foreground sequence strip in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_render_time")
      .sdna("stamp", R_STAMP_RENDERTIME)
      .label("Stamp Render Time")
      .description("Include the render time in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_string("stamp_note_text")
      .sdna("stamp_udata")
      .label("Stamp Note Text")
      .description("Custom text to appear in the stamp note")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp")
      .sdna("stamp", R_STAMP_DRAW)
      .label("Stamp Output")
      .description("Render the stamp info text in the rendered image")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_labels")
      .sdna_negative("stamp", R_STAMP_HIDE_LABELS)
      .label("Stamp Labels")
      .description("Display stamp labels (\"Camera\" in front of camera name, etc.)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("metadata_input") /* as an enum */
      .sdna_bitflag("stamp")
      .items(meta_input_items)
      .label("Metadata Input")
      .description("Where to take the metadata from")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_memory")
      .sdna("stamp", R_STAMP_MEMORY)
      .label("Stamp Peak Memory")
      .description("Include the peak memory usage in image metadata")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_stamp_hostname")
      .sdna("stamp", R_STAMP_HOSTNAME)
      .label("Stamp Hostname")
      .description("Include the hostname of the machine that rendered the frame")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("stamp_font_size", PROP_PIXEL)
      .sdna("stamp_font_id")
      .range(8, 64)
      .label("Font Size")
      .description("Size of the font used when rendering stamp text")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float_array("stamp_foreground", 4, PROP_COLOR_GAMMA)
      .sdna("fg_stamp")
      .range(0.0, 1.0)
      .label("Text Color")
      .description("Color to use for stamp text")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float_array("stamp_background", 4, PROP_COLOR_GAMMA)
      .sdna("bg_stamp")
      .range(0.0, 1.0)
      .label("Background")
      .description("Color to use behind stamp text")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* sequencer draw options */

  srna.add_enum("sequencer_gl_preview")
      .sdna("seq_prev_type")
      .items(rna_enum_shading_type_items)
      .label("Sequencer Preview Shading")
      .description("Display method used in the sequencer view")
      .update(NC_SCENE | ND_SEQUENCER, "rna_SceneSequencer_update");

  srna.add_bool("use_sequencer_override_scene_strip")
      .sdna("seq_flag", R_SEQ_OVERRIDE_SCENE_SETTINGS)
      .label("Override Scene Settings")
      .description(
          "Use Workbench render and world settings from the sequencer scene, "
          "instead of each strip's scene")
      .update(NC_SCENE | ND_SEQUENCER, "rna_SceneSequencer_update");

  srna.add_bool("use_single_layer")
      .sdna("scemode", R_SINGLE_LAYER)
      .label("Render Single Layer")
      .description(
          "Only render the active layer. Only affects rendering from the "
          "interface, ignored for rendering from command line.")
      .animatable(false)
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* views (stereoscopy et al) */
  prop = srna.add_collection("views").struct_type("SceneRenderView").label("Render Views");
  rna_def_render_views(brna, prop);

  srna.add_collection("stereo_views")
      .sdna("views")
      .funcs("rna_RenderSettings_stereoViews_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .struct_type("SceneRenderView")
      .label("Render Views");

  srna.add_bool("use_multiview")
      .sdna("scemode", R_MULTIVIEW)
      .label("Multiple Views")
      .description("Use multiple views in the scene")
      .update(NC_WINDOW, "rna_Scene_render_output_update");

  srna.add_enum("views_format")
      .items(views_format_items)
      .animatable(false)
      .label("Setup Stereo Mode")
      .funcs(nullptr, "rna_RenderSettings_views_format_set")
      .update(NC_WINDOW, "rna_Scene_render_output_update");

  /* engine */
  srna.add_enum("engine")
      .items(engine_items)
      .funcs("rna_RenderSettings_engine_get",
             "rna_RenderSettings_engine_set",
             "rna_RenderSettings_engine_itemf")
      .animatable(false)
      .label("Engine")
      .description("Engine to use for rendering")
      .update(NC_WINDOW, "rna_RenderSettings_engine_update");

  srna.add_bool("has_multiple_engines")
      .funcs("rna_RenderSettings_multiple_engines_get")
      .editable(false)
      .label("Multiple Engines")
      .description("More than one rendering engine is available");

  srna.add_bool("use_spherical_stereo")
      .funcs("rna_RenderSettings_use_spherical_stereo_get")
      .editable(false)
      .label("Use Spherical Stereo")
      .description("Active render engine supports spherical stereo rendering");

  /* simplify */
  srna.add_bool("use_simplify")
      .sdna("mode", R_SIMPLIFY)
      .label("Use Simplify")
      .description("Enable simplification of scene for quicker preview renders")
      .context_update()
      .update("rna_Scene_use_simplify_update");

  srna.add_int("simplify_subdivision", PROP_UNSIGNED)
      .sdna("simplify_subsurf")
      .soft_range(0, 6)
      .label("Simplify Subdivision")
      .description("Global maximum subdivision level")
      .update("rna_Scene_simplify_update");

  srna.add_float("simplify_child_particles", PROP_FACTOR)
      .sdna("simplify_particles")
      .label("Simplify Child Particles")
      .description("Global child particles percentage")
      .update("rna_Scene_simplify_update");

  srna.add_int("simplify_subdivision_render", PROP_UNSIGNED)
      .sdna("simplify_subsurf_render")
      .soft_range(0, 6)
      .label("Simplify Subdivision")
      .description("Global maximum subdivision level during rendering")
      .update("rna_Scene_simplify_update");

  srna.add_float("simplify_child_particles_render", PROP_FACTOR)
      .sdna("simplify_particles_render")
      .default_value(1.0f)
      .label("Simplify Child Particles")
      .description("Global child particles percentage during rendering")
      .update("rna_Scene_simplify_update");

  srna.add_float("simplify_volumes", PROP_FACTOR)
      .range(0.0, 1.0f)
      .label("Simplify Volumes")
      .description("Resolution percentage of volume objects in viewport")
      .context_update()
      .update("rna_Scene_simplify_volume_update");

  srna.add_bool("use_simplify_normals")
      .sdna("mode", R_SIMPLIFY_NORMALS)
      .label("Mesh Normals")
      .description(
          "Skip computing custom normals and face corner normals for displaying "
          "meshes in the viewport")
      .update("rna_Scene_use_simplify_normals_update");

  /* Texture Cache */
  srna.add_bool("use_texture_cache")
      .sdna("scemode", R_USE_TEXTURE_CACHE)
      .animatable(false)
      .label("Texture Cache")
      .description(
          "Load texture tiles at appropriate resolution on demand to reduce memory usage. This "
          "avoids "
          "loading all textures into memory, at the cost of extra disk space and some performance")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_auto_generate_texture_cache")
      .sdna("scemode", R_TEXTURE_CACHE_AUTO_GENERATE)
      .animatable(false)
      .label("Auto Generate Texture Cache")
      .description(
          "Automatically create tx files from image files when rendering, if the "
          "files do not exist or are outdated. The path to store the texture "
          "cache files is configured in the preferences")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Grease Pencil - Simplify Options */
  srna.add_bool("simplify_gpencil")
      .sdna("simplify_gpencil", SIMPLIFY_GPENCIL_ENABLE)
      .label("Simplify")
      .description("Simplify Grease Pencil drawing")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_onplay")
      .sdna("simplify_gpencil", SIMPLIFY_GPENCIL_ON_PLAY)
      .label("Playback Only")
      .description("Simplify Grease Pencil only during animation playback")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_antialiasing")
      .sdna_negative("simplify_gpencil", SIMPLIFY_GPENCIL_AA)
      .label("Antialiasing")
      .description("Use Antialiasing to smooth stroke edges")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_view_fill")
      .sdna_negative("simplify_gpencil", SIMPLIFY_GPENCIL_FILL)
      .label("Fill")
      .description("Display fill strokes in the viewport")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_modifier")
      .sdna_negative("simplify_gpencil", SIMPLIFY_GPENCIL_MODIFIER)
      .label("Modifiers")
      .description("Display modifiers")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_shader_fx")
      .sdna_negative("simplify_gpencil", SIMPLIFY_GPENCIL_FX)
      .label("Shader Effects")
      .description("Display Shader Effects")
      .update(NC_GPENCIL | ND_DATA);

  srna.add_bool("simplify_gpencil_tint")
      .sdna_negative("simplify_gpencil", SIMPLIFY_GPENCIL_TINT)
      .label("Layers Tinting")
      .description("Display layer tint")
      .update(NC_GPENCIL | ND_DATA);

  /* persistent data */
  srna.add_bool("use_persistent_data")
      .sdna("mode", R_PERSISTENT_DATA)
      .label("Persistent Data")
      .description(
          "Keep render data around for faster re-renders and animation renders, "
          "at the cost of increased memory usage")
      .update("rna_Scene_use_persistent_data_update");

  /* Freestyle line thickness options */
  srna.add_enum("line_thickness_mode")
      .sdna("line_thickness_mode")
      .items(freestyle_thickness_items)
      .label("Line Thickness Mode")
      .description("Line thickness mode for Freestyle line drawing")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  srna.add_float("line_thickness", PROP_PIXEL)
      .sdna("unit_line_thickness")
      .range(0.0f, 10000.0f)
      .label("Line Thickness")
      .description("Line thickness in pixels")
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_Scene_freestyle_update");

  /* Bake Settings */
  srna.add_pointer("bake")
      .never_null()
      .sdna("bake")
      .struct_type("BakeSettings")
      .label("Bake Data");

  /* Compositor. */

  srna.add_enum("compositor_device")
      .items(compositor_device_items)
      .label("Compositor Device")
      .description("Set how compositing is executed")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_bool("use_compositor_frames_cache")
      .sdna("compositor_cache_flags", SCE_COMPOSITOR_CACHE_FRAMES)
      .label("Compositor Frames Cache")
      .description("Cache the result of the interactive compositor across frames")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_enum("compositor_precision")
      .sdna("compositor_precision")
      .items(compositor_precision_items)
      .label("Compositor Precision")
      .description("The precision of compositor intermediate result")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_enum("compositor_denoise_device")
      .sdna("compositor_denoise_device")
      .items(compositor_denoise_device_items)
      .default_value(SCE_COMPOSITOR_DENOISE_DEVICE_AUTO)
      .label("Compositor Denoise Node Device")
      .description("The device to use to process the denoise nodes in the compositor")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_enum("compositor_denoise_preview_quality")
      .sdna("compositor_denoise_preview_quality")
      .items(compositor_denoise_quality_items)
      .default_value(SCE_COMPOSITOR_DENOISE_BALANCED)
      .label("Compositor Preview Denoise Quality")
      .description(
          "The quality used by denoise nodes during viewport and interactive "
          "compositing if the nodes' quality option is set to Follow Scene")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_enum("compositor_denoise_final_quality")
      .sdna("compositor_denoise_final_quality")
      .items(compositor_denoise_quality_items)
      .default_value(SCE_COMPOSITOR_DENOISE_HIGH)
      .label("Compositor Final Denoise Quality")
      .description(
          "The quality used by denoise nodes during the compositing of final "
          "renders if the nodes' quality option is set to Follow Scene")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_bool("compositor_proxy_use_preview_scale")
      .sdna("compositor_proxy_flags", int(CompositorProxyFlags::UsePreviewScale))
      .label("Compositor Proxy Use Preview Scale")
      .description(
          "Scale down input media and pixel-unit values by the proxy preview "
          "scale during interactive compositor preview for better performance")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_int("compositor_proxy_preview_scale", PROP_PERCENTAGE)
      .sdna("compositor_proxy_preview_scale")
      .default_value(50)
      .range(5, 100)
      .label("Compositor Proxy Preview Scale")
      .description(
          "The percentage of the render size which input media and pixel-unit values will be "
          "scaled "
          "down to during interactive compositor preview for better performance, if proxy preview "
          "scale is enabled")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  srna.add_bool("compositor_proxy_adapt_to_render_scale")
      .sdna("compositor_proxy_flags", int(CompositorProxyFlags::AdaptToRenderScale))
      .label("Compositor Proxy Adapt To Render Scale")
      .description(
          "Scale input media and pixel-unit values by the render resolution scale or viewport "
          "zoom, "
          "such that results match across resolution scales and viewport zoom levels")
      .update(NC_NODE | ND_DISPLAY, "rna_Scene_compositor_update");

  /* Nestled Data. */
  /* *** Non-Animated *** */
  RNA_define_animate_sdna(false);
  rna_def_bake_data(brna);
  RNA_define_animate_sdna(true);

  /* *** Animated *** */

  /* Scene API */
  RNA_api_scene_render(srna);
}

/* scene.objects */
static void rna_def_scene_objects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("SceneObjects");
  rna::StructBuilder srna = rna::add_struct(brna, "SceneObjects");
  srna.sdna("Scene").label("Scene Objects").description("All of the scene objects");
}

/* scene.timeline_markers */
static void rna_def_timeline_markers(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("TimelineMarkers");
  rna::StructBuilder srna = rna::add_struct(brna, "TimelineMarkers");
  srna.sdna("Scene").label("Timeline Markers").description("Collection of timeline markers");

  rna::FunctionBuilder func = srna.add_function("new", "rna_TimeLine_add");
  func.description("Add a timeline marker");
  func.add_string("name")
      .label("")
      .description("New name for the marker (not unique)")
      .default_value("Marker")
      .required();
  func.add_int("frame")
      .label("")
      .description("The frame for the new marker")
      .default_value(1)
      .range(-MAXFRAME, MAXFRAME);
  func.add_pointer("marker")
      .struct_type("TimelineMarker")
      .label("")
      .description("Newly created timeline marker")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_TimeLine_remove");
  func.description("Remove a timeline marker").use_reports();
  func.add_pointer("marker")
      .struct_type("TimelineMarker")
      .label("")
      .description("Timeline marker to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_TimeLine_clear");
  func.description("Remove all timeline markers");
}

/* scene.keying_sets */
static void rna_def_scene_keying_sets(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("KeyingSets");
  rna::StructBuilder srna = rna::add_struct(brna, "KeyingSets");
  srna.sdna("Scene").label("Keying Sets").description("Scene keying sets");

  /* Add Keying Set */
  rna::FunctionBuilder func = srna.add_function("new", "rna_Scene_keying_set_new");
  func.description("Add a new Keying Set to Scene").use_reports();
  /* name */
  func.add_string("idname")
      .label("IDName")
      .description("Internal identifier of Keying Set")
      .maxlength(MAX_NAME)
      .default_value("KeyingSet");
  func.add_string("name")
      .label("Name")
      .description("User visible name of Keying Set")
      .maxlength(MAX_NAME)
      .default_value("KeyingSet");
  /* returns the new KeyingSet */
  func.add_pointer("keyingset")
      .struct_type("KeyingSet")
      .label("")
      .description("Newly created Keying Set")
      .never_null()
      .function_return();

  srna.add_pointer("active")
      .struct_type("KeyingSet")
      .editable()
      .funcs("rna_Scene_active_keying_set_get", "rna_Scene_active_keying_set_set")
      .label("Active Keying Set")
      .description("Active Keying Set used to insert/delete keyframes")
      .update(NC_SCENE | ND_KEYINGSET);

  srna.add_int("active_index")
      .sdna("active_keyingset")
      .funcs("rna_Scene_active_keying_set_index_get", "rna_Scene_active_keying_set_index_set")
      .label("Active Keying Set Index")
      .description("Current Keying Set index (negative for 'builtin' and positive for 'absolute')")
      .update(NC_SCENE | ND_KEYINGSET);
}

static void rna_def_scene_keying_sets_all(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("KeyingSetsAll");
  rna::StructBuilder srna = rna::add_struct(brna, "KeyingSetsAll");
  srna.sdna("Scene")
      .path_func("rna_Scene_KeyingSetsAll_path")
      .label("Keying Sets All")
      .description("All available keying sets");

  /* NOTE: no add/remove available here, without screwing up this amalgamated list... */

  srna.add_pointer("active")
      .struct_type("KeyingSet")
      .editable()
      .funcs("rna_Scene_active_keying_set_get", "rna_Scene_active_keying_set_set")
      .label("Active Keying Set")
      .description("Active Keying Set used to insert/delete keyframes")
      .update(NC_SCENE | ND_KEYINGSET);

  srna.add_int("active_index")
      .sdna("active_keyingset")
      .funcs("rna_Scene_active_keying_set_index_get", "rna_Scene_active_keying_set_index_set")
      .label("Active Keying Set Index")
      .description("Current Keying Set index (negative for 'builtin' and positive for 'absolute')")
      .update(NC_SCENE | ND_KEYINGSET);
}

/* Runtime property, used to remember uv indices, used only in UV stitch for now.
 */
static void rna_def_selected_uv_element(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SelectedUvElement", "PropertyGroup");
  srna.label("Selected UV Element");

  /* store the index to the UV element selected */
  srna.add_int("element_index", PROP_UNSIGNED).idproperty().label("Element Index");

  srna.add_int("face_index", PROP_UNSIGNED).idproperty().label("Face Index");
}

static void rna_def_display_safe_areas(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DisplaySafeAreas");
  srna.label("Safe Areas")
      .description("Safe areas used in 3D view and the sequencer")
      .sdna("DisplaySafeAreas");

  /* SAFE AREAS */
  srna.add_float_array("title", 2, PROP_XYZ)
      .sdna("title")
      .range(0.0f, 1.0f)
      .label("Title Safe Margins")
      .description("Safe area for text and graphics")
      .update(NC_SCENE | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float_array("action", 2, PROP_XYZ)
      .sdna("action")
      .range(0.0f, 1.0f)
      .label("Action Safe Margins")
      .description("Safe area for general elements")
      .update(NC_SCENE | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float_array("title_center", 2, PROP_XYZ)
      .sdna("title_center")
      .range(0.0f, 1.0f)
      .label("Center Title Safe Margins")
      .description("Safe area for text and graphics in a different aspect ratio")
      .update(NC_SCENE | ND_DRAW_RENDER_VIEWPORT);

  srna.add_float_array("action_center", 2, PROP_XYZ)
      .sdna("action_center")
      .range(0.0f, 1.0f)
      .label("Center Action Safe Margins")
      .description("Safe area for general elements in a different aspect ratio")
      .update(NC_SCENE | ND_DRAW_RENDER_VIEWPORT);
}

static void rna_def_scene_display(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SceneDisplay");
  srna.label("Scene Display")
      .description("Scene display settings for 3D viewport")
      .sdna("SceneDisplay");

  srna.add_float_array("light_direction", 3, PROP_DIRECTION)
      .sdna("light_direction")
      .animatable(false)
      .label("Light Direction")
      .description("Direction of the light for shadows and highlights")
      .update(NC_SCENE | NA_EDITED, "rna_Scene_set_update");

  srna.add_float("shadow_shift", PROP_ANGLE)
      .label("Shadow Shift")
      .description("Shadow termination angle")
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .animatable(false)
      .update(NC_SCENE | NA_EDITED, "rna_Scene_set_update");

  srna.add_float("shadow_focus", PROP_FACTOR)
      .default_value(0.0)
      .label("Shadow Focus")
      .description("Shadow factor hardness")
      .range(0.0f, 1.0f)
      .step(1)
      .precision(2)
      .animatable(false)
      .update(NC_SCENE | NA_EDITED, "rna_Scene_set_update");

  srna.add_float("matcap_ssao_distance", PROP_DISTANCE)
      .label("Distance")
      .description("Distance of object that contribute to the cavity/edge effect")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 100.0f)
      .step(1);

  srna.add_float("matcap_ssao_attenuation")
      .label("Attenuation")
      .description("Attenuation constant")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 100.0f)
      .step(1);

  srna.add_int("matcap_ssao_samples")
      .label("Samples")
      .description("Number of samples")
      .range(1, 500);

  srna.add_float("wireframe_threshold", PROP_FACTOR)
      .label("Wireframe Threshold")
      .description("Adjust the angle threshold for displaying edges (1.0 for all)")
      .range(0.0f, 1.0f)
      .animatable(false)
      .deg_sync_only()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("render_aa")
      .items(rna_enum_scene_display_aa_methods)
      .label("Render Anti-Aliasing")
      .description("Method of anti-aliasing when rendering final image")
      .animatable(false);

  srna.add_enum("viewport_aa")
      .items(rna_enum_scene_display_aa_methods)
      .label("Viewport Anti-Aliasing")
      .description("Method of anti-aliasing when rendering 3d viewport")
      .animatable(false);

  /* OpenGL render engine settings. */
  srna.add_pointer("shading")
      .never_null()
      .label("Shading Settings")
      .description("Shading settings for OpenGL render engine");
}

static void rna_def_raytrace_eevee(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RaytraceEEVEE");
  srna.path_func("rna_RaytraceEEVEE_path")
      .label("EEVEE Raytrace Options")
      .description("Quality options for the raytracing pipeline");

  srna.add_enum("resolution_scale")
      .items(eevee_resolution_scale_items)
      .label("Resolution")
      .description(
          "Determines the number of rays per pixel. "
          "Higher resolution uses more memory.")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_backface_hit")
      .sdna("flag", RAYTRACE_EEVEE_USE_BACKFACE)
      .label("Hit Backfaces")
      .description("Consider rays hitting backfaces as valid")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("backface_radiance_scale", PROP_FACTOR)
      .label("Backface Radiance Scale")
      .description(
          "Amount of the front face lighting to reuse for backface "
          "lighting approximation")
      .range(0.0f, 1.0f)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_denoise")
      .sdna("flag", RAYTRACE_EEVEE_USE_DENOISE)
      .label("Denoise")
      .description("Enable noise reduction techniques for raytraced effects")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("denoise_spatial")
      .sdna("denoise_stages", RAYTRACE_EEVEE_DENOISE_SPATIAL)
      .label("Spatial Reuse")
      .description("Reuse neighbor pixels' rays")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("denoise_temporal")
      .sdna("denoise_stages", RAYTRACE_EEVEE_DENOISE_TEMPORAL)
      .label("Temporal Accumulation")
      .description("Accumulate samples by reprojecting last tracing results")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("denoise_bilateral")
      .sdna("denoise_stages", RAYTRACE_EEVEE_DENOISE_BILATERAL)
      .label("Bilateral Filter")
      .description("Blur the resolved radiance using a bilateral filter")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("screen_trace_thickness", PROP_DISTANCE)
      .label("Screen-Trace Thickness")
      .description("Surface thickness used to detect intersection when using screen-tracing")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .step(5)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("trace_max_roughness", PROP_FACTOR)
      .label("Raytrace Max Roughness")
      .description(
          "Maximum roughness to use the tracing pipeline for. Higher "
          "roughness surfaces will use fast GI approximation. A value of 1 will "
          "disable fast GI approximation.")
      .range(0.0f, 1.0f)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("screen_trace_quality", PROP_FACTOR)
      .label("Screen-Trace Precision")
      .description("Precision of the screen space ray-tracing")
      .range(0.0f, 1.0f)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);
}

static void rna_def_scene_eevee(BlenderRNA *brna)
{
  static const EnumPropertyItem eevee_shadow_size_items[] = {
      {128, "128", 0, "128 px", ""},
      {256, "256", 0, "256 px", ""},
      {512, "512", 0, "512 px", ""},
      {1024, "1024", 0, "1024 px", ""},
      {2048, "2048", 0, "2048 px", ""},
      {4096, "4096", 0, "4096 px", ""},
  };

  static const EnumPropertyItem eevee_pool_size_items[] = {
      {16, "16", 0, "16 MB", ""},
      {32, "32", 0, "32 MB", ""},
      {64, "64", 0, "64 MB", ""},
      {128, "128", 0, "128 MB", ""},
      {256, "256", 0, "256 MB", ""},
      {512, "512", 0, "512 MB", ""},
      {1024, "1024", 0, "1 GB", ""},
  };

  static const EnumPropertyItem eevee_shadow_pool_size_items[] = {
      {16, "16", 0, "16 MB", ""},
      {32, "32", 0, "32 MB", ""},
      {64, "64", 0, "64 MB", ""},
      {128, "128", 0, "128 MB", ""},
      {256, "256", 0, "256 MB", ""},
      {512, "512", 0, "512 MB", ""},
      {1024, "1024", 0, "1 GB", ""},
      {1536, "1536", 0, "1.5 GB", ""},
      {2048, "2048", 0, "2 GB", ""},
  };

  static const EnumPropertyItem eevee_gi_visibility_size_items[] = {
      {8, "8", 0, "8 px", ""},
      {16, "16", 0, "16 px", ""},
      {32, "32", 0, "32 px", ""},
      {64, "64", 0, "64 px", ""},
  };

  static const EnumPropertyItem ray_tracing_method_items[] = {
      {RAYTRACE_EEVEE_METHOD_PROBE,
       "PROBE",
       0,
       "Light Probe",
       "Use light probes to find scene intersection"},
      {RAYTRACE_EEVEE_METHOD_SCREEN,
       "SCREEN",
       0,
       "Screen-Trace",
       "Raytrace against the depth buffer. Fallback to light probes for invalid rays."},
  };

  static const EnumPropertyItem fast_gi_method_items[] = {
      {FAST_GI_AO_ONLY,
       "AMBIENT_OCCLUSION_ONLY",
       0,
       "Ambient Occlusion",
       "Use ambient occlusion instead of full global illumination"},
      {FAST_GI_FULL,
       "GLOBAL_ILLUMINATION",
       0,
       "Global Illumination",
       "Compute global illumination taking into account light bouncing off surrounding objects"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SceneEEVEE");
  srna.path_func("rna_SceneEEVEE_path")
      .label("Scene Display")
      .description("Scene display settings for 3D viewport");

  /* Indirect Lighting */
  srna.add_int("gi_diffuse_bounces")
      .label("Diffuse Bounces")
      .description(
          "Number of times the light is reinjected inside light grids, "
          "0 disable indirect diffuse light")
      .range(0, INT_MAX)
      .overridable_library();

  srna.add_enum("gi_cubemap_resolution")
      .items(eevee_shadow_size_items)
      .label("Cubemap Size")
      .description("Size of every cubemaps")
      .overridable_library()
      .update("rna_SceneEEVEE_gi_cubemap_resolution_update");

  srna.add_enum("gi_visibility_resolution")
      .items(eevee_gi_visibility_size_items)
      .label("Irradiance Visibility Size")
      .description("Size of the shadow map applied to each irradiance sample")
      .overridable_library();

  srna.add_float("gi_glossy_clamp")
      .label("Clamp Glossy")
      .description(
          "Clamp pixel intensity to reduce noise inside glossy reflections "
          "from reflection cubemaps (0 to disable)")
      .range(0.0f, FLT_MAX)
      .overridable_library();

  srna.add_enum("gi_irradiance_pool_size")
      .items(eevee_pool_size_items)
      .label("Irradiance Pool Size")
      .description(
          "Size of the irradiance pool, "
          "a bigger pool size allows for more irradiance grid in the scene "
          "but might not fit into GPU memory and decrease performance")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Temporal Anti-Aliasing (super sampling) */
  srna.add_int("taa_samples")
      .label("Viewport Samples")
      .description("Number of samples, unlimited if 0")
      .range(0, INT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .animatable();

  srna.add_int("taa_render_samples")
      .label("Render Samples")
      .description("Number of samples per pixel for rendering")
      .range(1, INT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .animatable();

  srna.add_bool("use_taa_reprojection")
      .sdna("flag", SCE_EEVEE_TAA_REPROJECTION)
      .label("Viewport Denoising")
      .description(
          "Denoise image using temporal reprojection "
          "(can leave some ghosting)")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .animatable();

  srna.add_enum("ray_tracing_method")
      .items(ray_tracing_method_items)
      .label("Tracing Method")
      .description("Select the tracing method used to find scene-ray intersections")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_shadow_jitter_viewport")
      .sdna("flag", SCE_EEVEE_SHADOW_JITTERED_VIEWPORT)
      .label("Jittered Shadows (Viewport)")
      .description(
          "Enable jittered shadows on the viewport. (Jittered shadows are always "
          "enabled for final renders).")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("time_limit", PROP_TIME_ABSOLUTE)
      .label("Time Limit")
      .description("Limit the render time. Zero disables the limit.")
      .range(0.0f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Clamping */
  srna.add_float("clamp_surface_direct")
      .label("Clamp Surface Direct")
      .description(
          "If non-zero, the maximum value for lights contribution on a surface. "
          "Higher values will be scaled down to avoid too "
          "much noise and slow convergence at the cost of accuracy. "
          "Used by light objects.")
      .range(0.0f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("clamp_surface_indirect")
      .label("Clamp Surface Indirect")
      .description(
          "If non-zero, the maximum value for indirect lighting on surface. "
          "Higher values will be scaled down to avoid too "
          "much noise and slow convergence at the cost of accuracy. "
          "Used by ray-tracing and light-probes.")
      .range(0.0f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS, "rna_SceneEEVEE_clamp_surface_indirect_update");

  srna.add_float("clamp_volume_direct")
      .label("Clamp Volume Direct")
      .description(
          "If non-zero, the maximum value for lights contribution in volumes. "
          "Higher values will be scaled down to avoid too "
          "much noise and slow convergence at the cost of accuracy. "
          "Used by light objects.")
      .range(0.0f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("clamp_volume_indirect")
      .label("Clamp Volume Indirect")
      .description(
          "If non-zero, the maximum value for indirect lighting in volumes. "
          "Higher values will be scaled down to avoid too "
          "much noise and slow convergence at the cost of accuracy. "
          "Used by light-probes.")
      .range(0.0f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("direct_light_intensity")
      .label("Direct Light Strength")
      .description("Scale the contribution of direct lighting")
      .range(0, FLT_MAX)
      .soft_range(0.0f, 3.0f)
      .step(1)
      .animatable()
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("indirect_light_intensity")
      .label("Indirect Light Strength")
      .description("Scale the contribution of indirect lighting")
      .range(0, FLT_MAX)
      .soft_range(0.0f, 3.0f)
      .step(1)
      .animatable()
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Volumetrics */
  srna.add_float("volumetric_start", PROP_DISTANCE)
      .label("Start")
      .description("Start distance of the volumetric effect")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("volumetric_end", PROP_DISTANCE)
      .label("End")
      .description("End distance of the volumetric effect")
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("volumetric_tile_size")
      .items(eevee_resolution_scale_items)
      .label("Resolution")
      .description(
          "Control the quality of the volumetric effects. "
          "Higher resolution uses more memory.")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("volumetric_samples")
      .label("Steps")
      .description(
          "Number of steps to compute volumetric effects. "
          "Higher step count increase VRAM usage and quality.")
      .range(1, 256)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("volumetric_sample_distribution", PROP_FACTOR)
      .label("Exponential Sampling")
      .description("Distribute more samples closer to the camera")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("volumetric_ray_depth")
      .label("Volume Max Ray Depth")
      .description(
          "Maximum surface intersection count used by the accurate volume "
          "intersection method. Will create artifact if it is exceeded. "
          "Higher count increases VRAM usage.")
      .range(1, 16)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("volumetric_light_clamp")
      .range(0.0f, FLT_MAX)
      .label("Clamp")
      .description("Maximum light contribution, reducing noise")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_volumetric_shadows")
      .sdna("flag", SCE_EEVEE_VOLUMETRIC_SHADOWS)
      .label("Volumetric Shadows")
      .description(
          "Cast shadows from volumetric materials onto volumetric materials (Very expensive)")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("volumetric_shadow_samples")
      .range(1, 128)
      .label("Volumetric Shadow Samples")
      .description("Number of samples to compute volumetric shadowing")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_volume_custom_range")
      .sdna("flag", SCE_EEVEE_VOLUME_CUSTOM_RANGE)
      .label("Volume Custom Range")
      .description("Enable custom start and end clip distances for volume computation")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Fast GI approximation */

  srna.add_bool("use_fast_gi")
      .sdna("flag", SCE_EEVEE_FAST_GI_ENABLED)
      .label("Fast GI Approximation")
      .description("Use faster global illumination technique for high roughness surfaces")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Could be renamed to `fast_gi_thickness`, but would break API. */
  srna.add_float("fast_gi_thickness_near", PROP_DISTANCE)
      .sdna("fast_gi_thickness_near")
      .label("Thickness")
      .description(
          "Geometric thickness of the surfaces when computing fast GI and ambient occlusion. "
          "Reduces light leaking and missing contact occlusion.")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 100.0f)
      .step(1.0f)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("fast_gi_quality", PROP_FACTOR)
      .label("Trace Precision")
      .description("Precision of the fast GI ray marching")
      .range(0.0f, 1.0f)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("fast_gi_step_count", PROP_UNSIGNED)
      .range(1, 64)
      .label("Step Count")
      .description("Amount of screen sample per GI ray")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("fast_gi_ray_count", PROP_UNSIGNED)
      .range(1, 16)
      .label("Ray Count")
      .description("Amount of GI ray to trace for each pixel")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("fast_gi_method")
      .items(fast_gi_method_items)
      .label("Method")
      .description("Fast GI approximation method")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("fast_gi_distance", PROP_DISTANCE)
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .label("Distance")
      .description(
          "If non-zero, the maximum distance at which other surfaces will "
          "contribute to the fast GI approximation")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("fast_gi_bias", PROP_FACTOR)
      .label("Bias")
      .description("Bias the shading normal to reduce self intersection artifacts")
      .range(0.0f, 1.0f)
      .soft_range(0.0f, 0.5f)
      .step(1.0f)
      .precision(2)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("fast_gi_resolution")
      .items(eevee_resolution_scale_items)
      .label("Resolution")
      .description(
          "Control the quality of the fast GI lighting. "
          "Higher resolution uses more memory.")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Depth of Field */

  srna.add_float("bokeh_max_size", PROP_PIXEL)
      .label("Max Size")
      .description("Max size of the bokeh shape for the depth of field (lower is faster)")
      .range(0.0f, 2000.0f)
      .soft_range(0.0f, 200.0f)
      .step(100.0f)
      .precision(1)
      .overridable_library();

  srna.add_float("bokeh_threshold", PROP_FACTOR)
      .label("Sprite Threshold")
      .description("Brightness threshold for using sprite base depth of field")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 10.0f)
      .precision(2)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("bokeh_neighbor_max", PROP_FACTOR)
      .label("Neighbor Rejection")
      .description(
          "Maximum brightness to consider when rejecting bokeh sprites "
          "based on neighborhood (lower is faster)")
      .range(0.0f, 100000.0f)
      .soft_range(0.0f, 40.0f)
      .precision(2)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_bool("use_bokeh_jittered")
      .sdna("flag", SCE_EEVEE_DOF_JITTER)
      .label("Jitter Camera")
      .description(
          "Jitter camera position to create accurate blurring "
          "using render samples (only for final render)")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("bokeh_overblur", PROP_PERCENTAGE)
      .label("Over-blur")
      .description(
          "Apply blur to each jittered sample to reduce "
          "under-sampling artifacts")
      .range(0, 100)
      .soft_range(0.0f, 20.0f)
      .step(1)
      .precision(1)
      .overridable_library();

  /* Motion blur */
  srna.add_float("motion_blur_depth_scale")
      .label("Bleeding Bias")
      .description(
          "Lower values will reduce background"
          " bleeding onto foreground elements")
      .range(0.0f, FLT_MAX)
      .soft_range(0.01f, 1000.0f)
      .step(1)
      .precision(2)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("motion_blur_max", PROP_PIXEL)
      .label("Max Blur")
      .description("Maximum blur distance a pixel can spread over")
      .range(0, 2048)
      .soft_range(0, 512)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("motion_blur_steps")
      .label("Motion steps")
      .description(
          "Controls accuracy of motion blur, "
          "more steps means longer render time")
      .range(1, INT_MAX)
      .soft_range(1, 64)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Shadows */
  srna.add_bool("use_shadows")
      .sdna("flag", SCE_EEVEE_SHADOW_ENABLED)
      .label("Shadows")
      .description("Enable shadow casting from lights")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_enum("shadow_pool_size")
      .items(eevee_shadow_pool_size_items)
      .label("Shadow Pool Size")
      .description(
          "Size of the shadow pool, "
          "a bigger pool size allows for more shadows in the scene "
          "but might not fit into GPU memory")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("shadow_ray_count", PROP_UNSIGNED)
      .range(1, 4)
      .label("Shadow Ray Count")
      .description("Amount of shadow ray to trace for each light")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("shadow_step_count", PROP_UNSIGNED)
      .range(1, 16)
      .label("Shadow Step Count")
      .description("Amount of shadow map sample per shadow ray")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("light_threshold", PROP_UNSIGNED)
      .label("Light Threshold")
      .description("Minimum light intensity for a light to contribute to the lighting")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Overscan */
  srna.add_bool("use_overscan")
      .sdna("flag", SCE_EEVEE_OVERSCAN)
      .label("Overscan")
      .description(
          "Internally render past the image border to avoid "
          "screen-space effects disappearing")
      .overridable_library();

  srna.add_float("overscan_size", PROP_PERCENTAGE)
      .sdna("overscan")
      .label("Overscan Size")
      .description(
          "Percentage of render size to add as overscan to the "
          "internal render buffers")
      .range(0.0f, 50.0f)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .precision(2)
      .overridable_library();

  srna.add_pointer("ray_tracing_options")
      .never_null()
      .struct_type("RaytraceEEVEE")
      .label("Reflection Trace Options")
      .description("EEVEE settings for tracing reflections");

  srna.add_bool("use_raytracing")
      /* Reuse the same property as legacy EEVEE for compatibility. */
      .sdna("flag", SCE_EEVEE_SSR_ENABLED)
      .label("Use Ray-Tracing")
      .description("Enable the ray-tracing module")
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("shadow_resolution_scale", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Shadows Resolution Scale")
      .description("Resolution percentage of shadow maps")
      .overridable_library()
      .update("rna_SceneEEVEE_shadow_resolution_update");
}

static void rna_def_scene_gpencil(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SceneGpencil");
  srna.path_func("rna_SceneGpencil_path")
      .label("Grease Pencil Render")
      .description("Render settings");

  srna.add_float("antialias_threshold")
      .sdna("smaa_threshold")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("SMAA Threshold Viewport")
      .description(
          "Threshold for edge detection algorithm (higher values might over-blur "
          "some part of the image)")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_float("antialias_threshold_render")
      .sdna("smaa_threshold_render")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 2.0f)
      .step(1)
      .label("SMAA Threshold Render")
      .description(
          "Threshold for edge detection algorithm (higher values might over-blur "
          "some part of the image). Only applies to final render")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  srna.add_int("aa_samples")
      .label("Anti-Aliasing Samples")
      .description("Number of supersampling anti-aliasing samples per pixel for final render")
      .range(1, INT_MAX)
      .soft_range(1, 256)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .animatable();

  srna.add_int("motion_blur_steps")
      .label("Motion Blur Steps")
      .description(
          "Controls accuracy of motion blur, more steps result in longer render "
          "time. Only used when Motion Blur is enabled. Set to 0 to disable "
          "motion blur for Grease Pencil")
      .range(0, INT_MAX)
      .soft_range(0, 64)
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS)
      .animatable()
      .overridable_library()
      .update(NC_SCENE | ND_RENDER_OPTIONS);
}

static void rna_def_compositor_effect_nodes_properties(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SceneCompositorEffectProperties");
  srna.label("Scene Effect Properties")
      .refine_func("rna_SceneCompositorEffectProperties_refine")
      .system_idprops_func("rna_SceneCompositorEffect_idprops")
      .path_func("rna_SceneCompositorEffectProperties_path");

  srna = rna::add_struct(brna, "SceneCompositorEffectPropertiesEmpty");
  srna.label("Scene Effect Empty Properties")
      .system_idprops_func("rna_SceneCompositorEffect_idprops")
      .path_func("rna_SceneCompositorEffectProperties_path");
}

static void rna_def_compositor_effect(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SceneCompositorEffect");
  srna.sdna("SceneCompositorEffect")
      .label("Scene Effect")
      .description("Compositor effect for scene")
      .icon(ICON_NODE_COMPOSITING)
      .path_func("rna_SceneCompositorEffect_path");

  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_SceneCompositorEffect_name_set")
      .label("Name")
      .name_property()
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("enable_for_render")
      .sdna("flags", uint8_t(SceneCompositorEffectFlags::EnableForRender))
      .label("Render")
      .description("Use effect during render")
      .icon(ICON_RESTRICT_RENDER_ON, 1)
      .overridable_library()
      .update(NC_SCENE | ND_COMPO_RESULT, "rna_Scene_compositor_update");

  srna.add_bool("enable_for_preview")
      .sdna("flags", uint8_t(SceneCompositorEffectFlags::EnableForPreview))
      .label("Preview")
      .description("Use effect during preview")
      .icon(ICON_RESTRICT_VIEW_ON, 1)
      .overridable_library()
      .update(NC_SCENE | ND_COMPO_RESULT, "rna_Scene_compositor_update");

  srna.add_bool("is_active")
      .sdna("flags", uint8_t(SceneCompositorEffectFlags::IsActive))
      .funcs(nullptr, "rna_SceneCompositorEffect_is_active_set")
      .animatable(false)
      .label("Is Active")
      .description("This effect is active")
      .overridable_library()
      .update(NC_SCENE | ND_COMPO_RESULT, "rna_Scene_compositor_update");

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna("ui_panel_data_expansion", UI_PANEL_DATA_EXPAND_ROOT)
      .label("Expanded")
      .description("Show effect expanded")
      .overridable_library()
      .update(NC_SPACE | ND_SPACE_PROPERTIES);

  srna.add_bool("show_node_group_selector")
      .sdna("flags", uint8_t(SceneCompositorEffectFlags::ShowNodeGroupSelector))
      .label("Show Node Group Selector")
      .no_deg_update()
      .update(NC_SPACE | ND_SPACE_PROPERTIES);

  srna.add_pointer("node_group")
      .label("Node Group")
      .description("Node group that controls what this effect does")
      .funcs(nullptr, nullptr, nullptr, "rna_SceneCompositorEffect_node_group_poll")
      .editable()
      .update(NC_SCENE | ND_SEQUENCER, "rna_SceneCompositorEffect_node_group_update");

  rna_def_compositor_effect_nodes_properties(brna);

  srna.add_pointer("properties")
      .struct_type("SceneCompositorEffectProperties")
      .label("Properties")
      .funcs("rna_SceneCompositorEffectProperties_get");
}

static void rna_def_compositor_effects(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("SceneCompositorEffects");
  rna::StructBuilder srna = rna::add_struct(brna, "SceneCompositorEffects");
  srna.sdna("Scene").label("Scene Effects").description("Collection of scene effects");

  /* add effect */
  rna::FunctionBuilder func = srna.add_function("new", "rna_SceneCompositorEffects_new");
  func.use_self_id().no_self().description("Add a new effect");
  func.add_string("name")
      .label("")
      .description("New name for the effect")
      .default_value("Name")
      .required();
  /* return type */
  func.add_pointer("effect")
      .struct_type("SceneCompositorEffect")
      .label("")
      .description("Newly created effect")
      .never_null()
      .function_return();

  /* remove effect */
  func = srna.add_function("remove", "rna_SceneCompositorEffects_remove");
  func.use_self_id().use_main().use_reports().no_self().description(
      "Remove an existing effect from the scene");
  /* effect to remove */
  func.add_pointer("effect")
      .struct_type("SceneCompositorEffect")
      .label("")
      .description("Effect to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  /* clear all effects */
  func = srna.add_function("clear", "rna_SceneCompositorEffects_clear");
  func.use_self_id().use_main().no_self().description("Remove all effects from the strip");

  /* Active effect. */
  srna.add_pointer("active")
      .struct_type("SceneCompositorEffect")
      .funcs("rna_SceneCompositorEffects_active_get", "rna_SceneCompositorEffects_active_set")
      .editable()
      .never_null()
      .label("Active Effect")
      .description("The active strip effect in the list")
      .update(NC_SCENE | ND_COMPO_RESULT, "rna_Scene_compositor_update");
}

static void rna_def_scene_hydra(BlenderRNA *brna)
{
  static const EnumPropertyItem hydra_export_method_items[] = {
      {SCE_HYDRA_EXPORT_HYDRA,
       "HYDRA",
       0,
       "Hydra",
       "Fast interactive editing through native Hydra integration"},
      {SCE_HYDRA_EXPORT_USD,
       "USD",
       0,
       "USD",
       "Export scene through USD file, for accurate comparison with USD file export"},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SceneHydra");
  srna.path_func("rna_SceneHydra_path")
      .label("Scene Hydra")
      .description("Scene Hydra render engine settings");

  srna.add_enum("export_method")
      .items(hydra_export_method_items)
      .label("Export Method")
      .description("How to export the Blender scene to the Hydra render engine")
      .update(NC_SCENE | ND_RENDER_OPTIONS);
}

void RNA_def_scene(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::FunctionBuilder func;

  static const EnumPropertyItem audio_distance_model_items[] = {
      {0, "NONE", 0, "None", "No distance attenuation"},
      {1, "INVERSE", 0, "Inverse", "Inverse distance model"},
      {2, "INVERSE_CLAMPED", 0, "Inverse Clamped", "Inverse distance model with clamping"},
      {3, "LINEAR", 0, "Linear", "Linear distance model"},
      {4, "LINEAR_CLAMPED", 0, "Linear Clamped", "Linear distance model with clamping"},
      {5, "EXPONENT", 0, "Exponential", "Exponential distance model"},
      {6,
       "EXPONENT_CLAMPED",
       0,
       "Exponential Clamped",
       "Exponential distance model with clamping"},
  };

  static const EnumPropertyItem sync_mode_items[] = {
      {0, "NONE", 0, "Play Every Frame", "Do not sync, play every frame"},
      {SCE_FRAME_DROP, "FRAME_DROP", 0, "Frame Dropping", "Drop frames if playback is too slow"},
      {AUDIO_SYNC, "AUDIO_SYNC", 0, "Sync to Audio", "Sync to audio playback, dropping frames"},
  };

  static const EnumPropertyItem playback_loop_mode_items[] = {
      {SCE_LOOP_MODE_INFINITE,
       "INFINITE",
       0,
       "Infinite",
       "After the last frame, jump back to the first and keep playing, infinitely"},
      {SCE_LOOP_MODE_STOP_END_FRAME,
       "STOP_END_FRAME",
       0,
       "Stop at End Frame",
       "Stop playback at the last frame, without looping"},
      {SCE_LOOP_MODE_STOP_START_FRAME,
       "STOP_START_FRAME",
       0,
       "Stop at Start Frame",
       "After the last frame, jump back to the first and stop playback"},
      {SCE_LOOP_MODE_RESTORE,
       "RESTORE",
       0,
       "Restore Frame",
       "After the last frame, stop at the frame the playback started from"},
      {SCE_LOOP_MODE_BOUNCE, "BOUNCE", 0, "Bounce", "At the last frame, reverse playback"},
  };

  static const EnumPropertyItem time_jump_unit_items[] = {
      {SCE_TIME_JUMP_FRAME, "FRAME", 0, "Frame", "Jump by frames"},
      {SCE_TIME_JUMP_SECOND, "SECOND", 0, "Second", "Jump by seconds"},
  };

  /* Struct definition */
  rna::StructBuilder srna = rna::add_struct(brna, "Scene", "ID");
  srna.label("Scene")
      .description(
          "Scene data-block, consisting in objects and "
          "defining time and render related settings")
      .icon(ICON_SCENE_DATA)
      .id_refcount(false);

  /* Global Settings */
  srna.add_pointer("camera")
      .editable()
      .overridable_library()
      .funcs(nullptr, nullptr, nullptr, "rna_Camera_object_poll")
      .label("Camera")
      .description("Active camera, used for rendering the scene")
      .update(NC_SCENE | NA_EDITED, "rna_Scene_camera_update");

  srna.add_pointer("background_set")
      .sdna("set")
      .struct_type("Scene")
      .editable()
      .id_self_check()
      .overridable_library()
      .funcs(nullptr, "rna_Scene_set_set")
      .label("Background Scene")
      .description("Background set scene")
      .update(NC_SCENE | NA_EDITED, "rna_Scene_set_update");

  srna.add_pointer("world")
      .editable()
      .overridable_library()
      .label("World")
      .description("World used for rendering the scene")
      .translation_context(BLT_I18NCONTEXT_ID_WORLD)
      .update(NC_SCENE | ND_WORLD, "rna_Scene_world_update");

  prop = srna.add_collection("objects").struct_type("Object").label("Objects").funcs(
      "rna_Scene_objects_begin",
      "rna_Scene_objects_next",
      "rna_Scene_objects_end",
      "rna_Scene_objects_get");
  rna_def_scene_objects(brna, prop);

  srna.add_pointer("dynamic_override")
      .struct_type("DynamicOverride")
      .editable()
      .label("Dynamic Override")
      .description("Active dynamic override, used for evaluating the scene and all of its data")
      .update(NC_SCENE | NA_EDITED, "rna_Scene_dynamic_override_update");

  /* Frame-time callbacks tag ID_RECALC_FRAME_CHANGE themselves. Do not also tag a generic user
   * edit, which would invalidate derived caches on a pure time change. */
  srna.add_int("frame_current", PROP_TIME)
      .no_deg_update()
      .animatable(false)
      .sdna("r.cfra")
      .range(MINAFRAME, MAXFRAME)
      .funcs(nullptr, "rna_Scene_frame_current_set")
      .label("Current Frame")
      .description("Current frame, to update animation data from Python frame_set() instead")
      .context_update()
      .update(NC_SCENE | ND_FRAME, "rna_Scene_frame_update_context");

  srna.add_float("frame_subframe", PROP_TIME)
      .no_deg_update()
      .sdna("r.subframe")
      .label("Current Subframe")
      .animatable(false)
      .range(0.0f, 1.0f)
      .step(0.01)
      .precision(2)
      .update(NC_SCENE | ND_FRAME, "rna_Scene_frame_update");

  srna.add_float("frame_float", PROP_TIME)
      .no_deg_update()
      .label("Current Subframe")
      .animatable(false)
      .range(MINAFRAME, MAXFRAME)
      .step(0.1)
      .precision(2)
      .funcs("rna_Scene_frame_float_get", "rna_Scene_frame_float_set")
      .update(NC_SCENE | ND_FRAME, "rna_Scene_frame_update");

  srna.add_int("frame_start", PROP_TIME)
      .animatable(false)
      .sdna("r.sfra")
      .funcs(nullptr, "rna_Scene_start_frame_set")
      .range(MINFRAME, MAXFRAME)
      .label("Start Frame")
      .description("First frame of the playback/rendering range")
      .update(NC_SCENE | ND_FRAME_RANGE, "rna_Scene_frame_range_update");

  srna.add_int("frame_end", PROP_TIME)
      .animatable(false)
      .sdna("r.efra")
      .funcs(nullptr, "rna_Scene_end_frame_set")
      .range(MINFRAME, MAXFRAME)
      .label("End Frame")
      .description("Final frame of the playback/rendering range")
      .update(NC_SCENE | ND_FRAME_RANGE, "rna_Scene_frame_range_update");

  srna.add_int("frame_step", PROP_TIME)
      .animatable(false)
      .sdna("r.frame_step")
      .range(0, MAXFRAME)
      .soft_range(1, 100)
      .label("Frame Step")
      .description("Number of frames to skip forward while rendering/playing back each frame")
      .update(NC_SCENE | ND_FRAME, "rna_Scene_render_output_update");

  srna.add_enum("time_jump_unit")
      .sdna_bitflag("r.time_jump_unit")
      .animatable(false)
      .items(time_jump_unit_items)
      .label("Time Jump Unit")
      .description("Which unit to use for time jumps in the timeline")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_SCENE | ND_FRAME_RANGE);

  srna.add_float("time_jump_delta", PROP_TIME)
      .animatable(false)
      .sdna("r.time_jump_delta")
      .range(0.1f, FLT_MAX)
      .label("Time Jump Delta")
      .description("Number of frames or seconds to jump forward or backward")
      .update(NC_SCENE | ND_FRAME_RANGE);

  srna.add_float("frame_current_final", PROP_TIME)
      .animatable(false)
      .editable(false)
      .range(MINAFRAME, MAXFRAME)
      .funcs("rna_Scene_frame_current_final_get")
      .label("Current Frame Final")
      .description("Current frame with subframe and time remapping applied");

  srna.add_bool("lock_frame_selection_to_range")
      .animatable(false)
      .sdna("r.flag", SCER_LOCK_FRAME_SELECTION)
      .label("Lock Frame Selection")
      .description("Don't allow frame to be selected with mouse outside of frame range")
      .update(NC_SCENE | ND_FRAME);

  srna.add_bool("allow_preroll")
      .animatable(false)
      .sdna("r.flag", SCER_ALLOW_PREROLL)
      .label("Allow Preroll")
      .description("Allows playing back frames before the playback start frame")
      .update(NC_SCENE | ND_FRAME);

  /* Preview Range (frame-range for UI playback) */
  srna.add_bool("use_preview_range")
      .animatable(false)
      .sdna("r.flag", SCER_PRV_RANGE)
      .funcs(nullptr, "rna_Scene_use_preview_range_set")
      .label("Use Preview Range")
      .description(
          "Use an alternative start/end frame range for animation playback and view renders")
      .update(NC_SCENE | ND_FRAME)
      .icon(ICON_PREVIEW_RANGE);

  srna.add_int("frame_preview_start", PROP_TIME)
      .animatable(false)
      .sdna("r.psfra")
      .funcs(nullptr, "rna_Scene_preview_range_start_frame_set")
      .label("Preview Range Start Frame")
      .description("Alternative start frame for UI playback")
      .update(NC_SCENE | ND_FRAME);

  srna.add_int("frame_preview_end", PROP_TIME)
      .animatable(false)
      .sdna("r.pefra")
      .funcs(nullptr, "rna_Scene_preview_range_end_frame_set")
      .label("Preview Range End Frame")
      .description("Alternative end frame for UI playback")
      .update(NC_SCENE | ND_FRAME);

  /* Sub-frame for motion-blur debug. */
  srna.add_bool("show_subframe")
      .animatable(false)
      .sdna("r.flag", SCER_SHOW_SUBFRAME)
      .label("Show Subframe")
      .description("Display and allow setting fractional frame values for the current frame")
      .update(NC_SCENE | ND_FRAME, "rna_Scene_show_subframe_update");

  /* Timeline / Time Navigation settings */
  srna.add_bool("show_keys_from_selected_only")
      .sdna_negative("flag", SCE_KEYS_NO_SELONLY)
      .label("Only Show Selected")
      .description("Only include channels relating to selected objects and data")
      .update(NC_SCENE | ND_FRAME);

  srna.add_bool("wrap_timeline_navigation")
      .animatable(false)
      .sdna("r.flag", SCER_WRAP_TIMELINE_NAVIGATION)
      .label("Wrap Timeline")
      .description("Wrap the playhead around the playback range when navigating the timeline")
      .update(NC_SCENE | ND_FRAME);

  /* Stamp */
  srna.add_string("use_stamp_note")
      .sdna("r.stamp_udata")
      .label("Stamp Note")
      .description("User defined note for the render stamping")
      .update(NC_SCENE | ND_RENDER_OPTIONS);

  /* Animation Data (for Scene) */
  rna_def_animdata_common(srna);

  /* Readonly Properties */
  prop = srna.add_bool("is_nla_tweakmode")
             .sdna("flag", SCE_NLA_EDIT_ON)
             .editable(false) /* DO NOT MAKE THIS EDITABLE, OR NLA EDITOR BREAKS */
             .label("NLA Tweak Mode")
             .description(
                 "Whether there is any action referenced by NLA being edited (strictly read-only)")
             .update(NC_SPACE | ND_SPACE_GRAPH);

  /* Frame dropping flag for playback and sync enum */
#  if 0 /* XXX: Is this actually needed? */
  prop = srna.add_bool("use_frame_drop")
      .sdna("flag", SCE_FRAME_DROP)
      .label("Frame Dropping")
      .description("Play back dropping frames if frame display is too slow")
      .update(NC_SCENE);
#  endif

  srna.add_bool("use_custom_simulation_range")
      .sdna("flag", SCE_CUSTOM_SIMULATION_RANGE)
      .label("Custom Simulation Range")
      .description(
          "Use a simulation range that is different from the scene range for "
          "simulation nodes that don't override the frame range themselves")
      .animatable(false)
      .update(NC_SCENE, "rna_Scene_set_update");

  srna.add_int("simulation_frame_start")
      .label("Simulation Frame Start")
      .description("Frame at which simulations start")
      .animatable(false)
      .update(NC_SCENE, "rna_Scene_set_update");

  srna.add_int("simulation_frame_end")
      .label("Simulation Frame End")
      .description("Frame at which simulations end")
      .animatable(false)
      .update(NC_SCENE, "rna_Scene_set_update");

  srna.add_enum("sync_mode")
      .funcs("rna_Scene_sync_mode_get", "rna_Scene_sync_mode_set")
      .items(sync_mode_items)
      .default_value(0)
      .label("Sync Mode")
      .description("How to sync playback")
      .update(NC_SCENE);

  srna.add_enum("playback_loop_mode")
      .items(playback_loop_mode_items)
      .default_value(SCE_LOOP_MODE_INFINITE)
      .label("Loop Mode")
      .description("What to do when playback reaches the last frame")
      .update(NC_SCENE);

  prop = srna.add_collection("compositor_effects")
             .struct_type("SceneCompositorEffect")
             .label("Scene Effects")
             .description("Compositor effects for this scene");
  rna_def_compositor_effects(brna, prop);

  /* Nodes (Compositing) */
  srna.add_pointer("compositing_node_group")
      .struct_type("NodeTree")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Node Tree")
      .description(
          "Returns and sets the node group of the active scene compositor "
          "effect. Creates a new effect if none exists")
      .update("rna_Scene_compositing_node_group_update")
      .funcs("rna_Scene_compositing_node_group_get",
             "rna_Scene_compositing_node_group_set",
             nullptr,
             "rna_Scene_compositing_node_group_poll")
      .deprecated("Use compositor_effects instead.", 500, 600);

  /* Todo(#140111): Remove in 6.0. */
  srna.add_bool("use_nodes")
      .sdna("use_nodes", 1)
      .context_update()
      .label("Use Nodes")
      .description("Enable the compositing node group.")
      .funcs("rna_Scene_use_nodes_get", "rna_Scene_use_nodes_set")
      .deprecated(
          "Unused but kept for compatibility reasons. Setting the property "
          "has no effect, and getting it always returns True. Use #scene.render.use_compositing "
          "to "
          "turn compositing to enable or disable compositing.",
          500,
          600);

  /* Sequencer */
  srna.add_pointer("sequence_editor")
      .sdna("ed")
      .struct_type("SequenceEditor")
      .label("Sequence Editor");

  /* Keying Sets */
  prop = srna.add_collection("keying_sets")
             .sdna("keyingsets")
             .struct_type("KeyingSet")
             .label("Absolute Keying Sets")
             .description("Absolute Keying Sets for this Scene")
             .update(NC_SCENE | ND_KEYINGSET);
  rna_def_scene_keying_sets(brna, prop);

  prop = srna.add_collection("keying_sets_all")
             .funcs("rna_Scene_all_keyingsets_begin",
                    "rna_Scene_all_keyingsets_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("KeyingSet")
             .label("All Keying Sets")
             .description(
                 "All Keying Sets available for use (Builtins and Absolute Keying Sets for this "
                 "Scene)")
             .update(NC_SCENE | ND_KEYINGSET);
  rna_def_scene_keying_sets_all(brna, prop);

  /* Rigid Body Simulation */
  srna.add_pointer("rigidbody_world")
      .sdna("rigidbody_world")
      .struct_type("RigidBodyWorld")
      .label("Rigid Body World")
      .update(NC_SCENE, "rna_Physics_relations_update");

  /* Tool Settings */
  srna.add_pointer("tool_settings")
      .never_null()
      .override_no_comparison()
      .sdna("toolsettings")
      .struct_type("ToolSettings")
      .label("Tool Settings");

  /* Unit Settings */
  srna.add_pointer("unit_settings")
      .never_null()
      .sdna("unit")
      .struct_type("UnitSettings")
      .label("Unit Settings")
      .description("Unit editing settings");

  /* Physics Settings */
  srna.add_float_array("gravity", 3, PROP_ACCELERATION)
      .sdna("physics_settings.gravity")
      .soft_range(-200.0f, 200.0f)
      .step(1)
      .precision(2)
      .label("Gravity")
      .description("Constant acceleration in a given direction")
      .update("rna_Physics_update");

  srna.add_bool("use_gravity")
      .sdna("physics_settings.flag", PHYS_GLOBAL_GRAVITY)
      .label("Global Gravity")
      .description("Use global gravity for all dynamics")
      .update("rna_Physics_update");

  /* Render Data */
  srna.add_pointer("render")
      .never_null()
      .sdna("r")
      .struct_type("RenderSettings")
      .label("Render Data");

  /* Safe Areas */
  srna.add_pointer("safe_areas")
      .sdna("safe_areas")
      .never_null()
      .struct_type("DisplaySafeAreas")
      .label("Safe Areas");

  /* Markers */
  prop = srna.add_collection("timeline_markers")
             .sdna("markers")
             .struct_type("TimelineMarker")
             .label("Timeline Markers")
             .description("Markers used in all timelines for the current scene");
  rna_def_timeline_markers(brna, prop);

  /* Transform Orientations */
  srna.add_collection("transform_orientation_slots")
      .funcs("rna_Scene_transform_orientation_slots_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_Scene_transform_orientation_slots_length")
      .struct_type("TransformOrientationSlot")
      .label("Transform Orientation Slots");

  /* 3D View Cursor */
  srna.add_pointer("cursor")
      .never_null()
      .sdna("cursor")
      .struct_type("View3DCursor")
      .label("3D Cursor");

  /* Audio Settings */
  prop = srna.add_bool("use_audio")
             .funcs("rna_Scene_use_audio_get", "rna_Scene_use_audio_set")
             .label("Play Audio")
             .description("Play back of audio from Sequence Editor, otherwise mute audio")
             .update(NC_SCENE, "rna_Scene_use_audio_update");

#  if 0 /* XXX: Is this actually needed? */
  prop = srna.add_bool("use_audio_sync")
      .sdna("audio.flag", AUDIO_SYNC)
      .label("Audio Sync")
      .description("Play back and sync with audio clock, dropping frames if frame display is too slow")
      .update(NC_SCENE);
#  endif

  srna.add_bool("use_audio_scrub")
      .sdna("audio.flag", AUDIO_SCRUB)
      .label("Audio Scrubbing")
      .description("Play audio from Sequence Editor while scrubbing")
      .update(NC_SCENE);

  srna.add_float("audio_doppler_speed")
      .sdna("audio.speed_of_sound")
      .animatable(false)
      .range(0.01f, FLT_MAX)
      .label("Speed of Sound")
      .description("Speed of sound for Doppler effect calculation")
      .update(NC_SCENE, "rna_Scene_listener_update");

  srna.add_float("audio_doppler_factor")
      .sdna("audio.doppler_factor")
      .animatable(false)
      .range(0.0, FLT_MAX)
      .label("Doppler Factor")
      .description("Pitch factor for Doppler effect calculation")
      .update(NC_SCENE, "rna_Scene_listener_update");

  srna.add_enum("audio_distance_model")
      .sdna_bitflag("audio.distance_model")
      .animatable(false)
      .items(audio_distance_model_items)
      .label("Distance Model")
      .description("Distance model for distance attenuation calculation")
      .update(NC_SCENE, "rna_Scene_listener_update");

  srna.add_float("audio_volume")
      .sdna("audio.volume")
      .range(0.0f, 100.0f)
      .label("Volume")
      .description("Audio volume")
      .translation_context(BLT_I18NCONTEXT_ID_SOUND)
      .update(NC_SCENE)
      .update(NC_SCENE, "rna_Scene_volume_update");

  func = srna.add_function("update_render_engine", "rna_Scene_update_render_engine");
  func.use_main().no_self().description("Trigger a render engine update");

  /* Statistics */
  func = srna.add_function("statistics", "rna_Scene_statistics_string_get");
  func.use_main().use_reports();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("View Layer")
      .never_null()
      .required();
  func.add_string("statistics").label("Statistics").function_return();

  /* Grease Pencil */
  srna.add_pointer("annotation")
      .sdna("gpd")
      .struct_type("Annotation")
      .funcs(nullptr, nullptr, nullptr, "rna_GPencil_datablocks_annotations_poll")
      .editable()
      .id_refcount()
      .overridable_library()
      .label("Annotations")
      .description("Data-block used for annotations in the 3D view")
      .update(NC_GPENCIL | ND_DATA | NA_EDITED);

  /* active MovieClip */
  srna.add_pointer("active_clip")
      .sdna("clip")
      .editable()
      .struct_type("MovieClip")
      .label("Active Movie Clip")
      .description(
          "Active Movie Clip that can be used by motion tracking constraints "
          "or as a camera's background image")
      .update(NC_SCENE | ND_DRAW_RENDER_VIEWPORT);

  /* color management */
  srna.add_pointer("view_settings")
      .never_null()
      .sdna("view_settings")
      .struct_type("ColorManagedViewSettings")
      .label("View Settings")
      .description("Color management settings applied on image before saving");

  srna.add_pointer("display_settings")
      .never_null()
      .sdna("display_settings")
      .struct_type("ColorManagedDisplaySettings")
      .label("Display Settings")
      .description("Settings of device saved image would be displayed on");

  srna.add_pointer("sequencer_colorspace_settings")
      .never_null()
      .sdna("sequencer_colorspace_settings")
      .struct_type("ColorManagedSequencerColorspaceSettings")
      .label("Sequencer Color Space Settings")
      .description("Settings of color space sequencer is working in");

  /* Layer and Collections */
  prop = srna.add_collection("view_layers")
             .sdna("view_layers")
             .struct_type("ViewLayer")
             .label("View Layers");
  rna_def_view_layers(brna, prop);

  srna.add_pointer("collection")
      .never_null()
      .sdna("master_collection")
      .struct_type("Collection")
      .no_ownership(false)
      .overridable_library()
      .label("Collection")
      .description(
          "Scene root collection that owns all the objects and other collections "
          "instantiated in the scene");

  srna.add_pointer("render_image")
      .struct_type("Image")
      .funcs("rna_Scene_render_image_get")
      .editable(false)
      .label("Render Image")
      .description("Image with the render result and render slots of the scene");

  srna.add_int("render_keep_previous")
      .sdna("render_keep_previous")
      .range(0, 100)
      .animatable(false)
      .label("Keep Previous Renders")
      .description(
          "Number of previous renders to automatically keep in render slots, for comparison with "
          "the last render. Cached on disk for the duration of the session")
      .update(NC_IMAGE | ND_DISPLAY, "rna_Scene_render_keep_previous_update");

  srna.add_pointer("viewer_image")
      .struct_type("Image")
      .funcs("rna_Scene_viewer_image_get")
      .editable(false)
      .label("Viewer Image")
      .description("Image with the output of the active compositor viewer node");

  /* Scene Display */
  srna.add_pointer("display")
      .never_null()
      .sdna("display")
      .struct_type("SceneDisplay")
      .label("Scene Display")
      .description("Scene display settings for 3D viewport");

  /* EEVEE */
  srna.add_pointer("eevee")
      .never_null()
      .struct_type("SceneEEVEE")
      .label("EEVEE")
      .description("EEVEE settings for the scene");

  /* Grease Pencil */
  srna.add_pointer("grease_pencil_settings")
      .never_null()
      .struct_type("SceneGpencil")
      .label("Grease Pencil")
      .description("Grease Pencil settings for the scene");

  /* Hydra */
  srna.add_pointer("hydra")
      .never_null()
      .struct_type("SceneHydra")
      .label("Hydra")
      .description("Hydra settings for the scene");

  /* Nestled Data. */
  /* *** Non-Animated *** */
  RNA_define_animate_sdna(false);
  rna_def_tool_settings(brna);
  rna_def_gpencil_interpolate(brna);
  rna_def_curve_paint_settings(brna);
  rna_def_sequencer_tool_settings(brna);
  rna_def_statvis(brna);
  rna_def_unit_settings(brna);
  rna_def_scene_image_format_data(brna);
  rna_def_transform_orientation(brna);
  rna_def_transform_orientation_slot(brna);
  rna_def_view3d_cursor(brna);
  rna_def_selected_uv_element(brna);
  rna_def_display_safe_areas(brna);
  rna_def_scene_display(brna);
  rna_def_raytrace_eevee(brna);
  rna_def_scene_eevee(brna);
  rna_def_scene_hydra(brna);
  rna_def_view_layer_aov(brna);
  rna_def_view_layer_lightgroup(brna);
  rna_def_view_layer_eevee(brna);
  rna_def_scene_gpencil(brna);
  RNA_define_animate_sdna(true);
  /* *** Animated *** */
  rna_def_compositor_effect(brna);
  rna_def_scene_render_data(brna);
  rna_def_scene_render_view(brna);

  /* Scene API */
  RNA_api_scene(srna);
}

}  // namespace blender

#endif
