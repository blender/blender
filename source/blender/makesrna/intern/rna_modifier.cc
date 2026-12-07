/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cfloat>
#include <climits>
#include <cstdlib>

#include "DNA_armature_types.h"
#include "DNA_grease_pencil_modifier_types.h"
#include "DNA_lineart_types.h"
#include "DNA_modifier_types.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"

#include "BLI_math_rotation_c.hh"

#include "BLT_translation.hh"

#include "BKE_animsys.hh"
#include "BKE_customdata.hh"
#include "BKE_data_transfer.h"
#include "BKE_global.hh"
#include "BKE_mesh_remap.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"
#include "BKE_node_tree_interface.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_path.hh"

#include "rna_internal.hh"

#include "WM_api.hh"
#include "WM_types.hh"

#include "NOD_eval_log.hh"

namespace blender {

const EnumPropertyItem rna_enum_object_modifier_type_items[] = {
    RNA_ENUM_ITEM_HEADING(N_("Modify"), nullptr),
    {eModifierType_GreasePencilWeightProximity,
     "GREASE_PENCIL_VERTEX_WEIGHT_PROXIMITY",
     ICON_MOD_VERTEX_WEIGHT,
     "Vertex Weight Proximity",
     "Generate vertex weights based on distance to object"},

    RNA_ENUM_ITEM_HEADING(N_("Modify"), nullptr),
    {eModifierType_DataTransfer,
     "DATA_TRANSFER",
     ICON_MOD_DATA_TRANSFER,
     "Data Transfer",
     "Transfer several types of data (vertex groups, UV maps, vertex colors, custom normals) from "
     "one mesh to another"},
    {eModifierType_MeshCache,
     "MESH_CACHE",
     ICON_MOD_MESHDEFORM,
     "Mesh Cache",
     "Deform the mesh using an external frame-by-frame vertex transform cache"},
    {eModifierType_MeshSequenceCache,
     "MESH_SEQUENCE_CACHE",
     ICON_MOD_MESHDEFORM,
     "Mesh Sequence Cache",
     "Deform the mesh or curve using an external mesh cache in Alembic format"},
    {eModifierType_NormalEdit,
     "NORMAL_EDIT",
     ICON_MOD_NORMALEDIT,
     "Normal Edit",
     "Modify the direction of the surface normals"},
    {eModifierType_WeightedNormal,
     "WEIGHTED_NORMAL",
     ICON_MOD_NORMALEDIT,
     "Weighted Normal",
     "Modify the direction of the surface normals using a weighting method"},
    {eModifierType_UVProject,
     "UV_PROJECT",
     ICON_MOD_UVPROJECT,
     "UV Project",
     "Project the UV map coordinates from the negative Z axis of another object"},
    {eModifierType_UVWarp,
     "UV_WARP",
     ICON_MOD_UVPROJECT,
     "UV Warp",
     "Transform the UV map using the difference between two objects"},
    {eModifierType_WeightVGEdit,
     "VERTEX_WEIGHT_EDIT",
     ICON_MOD_VERTEX_WEIGHT,
     "Vertex Weight Edit",
     "Modify of the weights of a vertex group"},
    {eModifierType_WeightVGMix,
     "VERTEX_WEIGHT_MIX",
     ICON_MOD_VERTEX_WEIGHT,
     "Vertex Weight Mix",
     "Mix the weights of two vertex groups"},
    {eModifierType_WeightVGProximity,
     "VERTEX_WEIGHT_PROXIMITY",
     ICON_MOD_VERTEX_WEIGHT,
     "Vertex Weight Proximity",
     "Set the vertex group weights based on the distance to another target object"},
    {eModifierType_GreasePencilColor,
     "GREASE_PENCIL_COLOR",
     ICON_MOD_HUE_SATURATION,
     "Hue/Saturation",
     "Change hue/saturation/value of the strokes"},
    {eModifierType_GreasePencilTint,
     "GREASE_PENCIL_TINT",
     ICON_MOD_TINT,
     "Tint",
     "Tint the color of the strokes"},
    {eModifierType_GreasePencilOpacity,
     "GREASE_PENCIL_OPACITY",
     ICON_MOD_OPACITY,
     "Opacity",
     "Change the opacity of the strokes"},
    {eModifierType_GreasePencilWeightAngle,
     "GREASE_PENCIL_VERTEX_WEIGHT_ANGLE",
     ICON_MOD_VERTEX_WEIGHT,
     "Vertex Weight Angle",
     "Generate vertex weights based on stroke angle"},
    {eModifierType_GreasePencilTime,
     "GREASE_PENCIL_TIME",
     ICON_MOD_TIME,
     "Time Offset",
     "Offset keyframes"},
    {eModifierType_GreasePencilTexture,
     "GREASE_PENCIL_TEXTURE",
     ICON_MOD_UVPROJECT,
     "Texture Mapping",
     "Change stroke UV texture values"},

    RNA_ENUM_ITEM_HEADING(N_("Generate"), nullptr),
    {eModifierType_Array,
     "ARRAY",
     ICON_MOD_ARRAY,
     "Array",
     "Create copies of the shape with offsets"},
    {eModifierType_Bevel,
     "BEVEL",
     ICON_MOD_BEVEL,
     "Bevel",
     "Generate sloped corners by adding geometry to the mesh's edges or vertices"},
    {eModifierType_Boolean,
     "BOOLEAN",
     ICON_MOD_BOOLEAN,
     "Boolean",
     "Use another shape to cut, combine or perform a difference operation"},
    {eModifierType_Build,
     "BUILD",
     ICON_MOD_BUILD,
     "Build",
     "Cause the faces of the mesh object to appear or disappear one after the other over time"},
    {eModifierType_Decimate,
     "DECIMATE",
     ICON_MOD_DECIM,
     "Decimate",
     "Reduce the geometry density"},
    {eModifierType_EdgeSplit,
     "EDGE_SPLIT",
     ICON_MOD_EDGESPLIT,
     "Edge Split",
     "Split away joined faces at the edges"},
    {eModifierType_Nodes, "NODES", ICON_GEOMETRY_NODES, "Geometry Nodes", ""},
    {eModifierType_Mask,
     "MASK",
     ICON_MOD_MASK,
     "Mask",
     "Dynamically hide vertices based on a vertex group or armature"},
    {eModifierType_Mirror,
     "MIRROR",
     ICON_MOD_MIRROR,
     "Mirror",
     "Mirror along the local X, Y and/or Z axes, over the object origin"},
    {eModifierType_MeshToVolume,
     "MESH_TO_VOLUME",
     ICON_VOLUME_DATA,
     "Mesh to Volume",
     ""}, /* TODO: Use correct icon. */
    {eModifierType_Multires,
     "MULTIRES",
     ICON_MOD_MULTIRES,
     "Multiresolution",
     "Subdivide the mesh in a way that allows editing the higher subdivision levels"},
    {eModifierType_Remesh,
     "REMESH",
     ICON_MOD_REMESH,
     "Remesh",
     "Generate new mesh topology based on the current shape"},
    {eModifierType_Screw,
     "SCREW",
     ICON_MOD_SCREW,
     "Screw",
     "Lathe around an axis, treating the input mesh as a profile"},
    {eModifierType_Skin,
     "SKIN",
     ICON_MOD_SKIN,
     "Skin",
     "Create a solid shape from vertices and edges, using the vertex radius to define the "
     "thickness"},
    {eModifierType_Solidify, "SOLIDIFY", ICON_MOD_SOLIDIFY, "Solidify", "Make the surface thick"},
    {eModifierType_Subsurf,
     "SUBSURF",
     ICON_MOD_SUBSURF,
     "Subdivision Surface",
     "Split the faces into smaller parts, giving it a smoother appearance"},
    {eModifierType_Triangulate,
     "TRIANGULATE",
     ICON_MOD_TRIANGULATE,
     "Triangulate",
     "Convert all polygons to triangles"},
    {eModifierType_VolumeToMesh,
     "VOLUME_TO_MESH",
     ICON_VOLUME_DATA,
     "Volume to Mesh",
     ""}, /* TODO: Use correct icon. */
    {eModifierType_Weld,
     "WELD",
     ICON_AUTOMERGE_OFF,
     "Weld",
     "Find groups of vertices closer than dist and merge them together"},
    {eModifierType_Wireframe,
     "WIREFRAME",
     ICON_MOD_WIREFRAME,
     "Wireframe",
     "Convert faces into thickened edges"},
    {eModifierType_GreasePencilArray,
     "GREASE_PENCIL_ARRAY",
     ICON_MOD_ARRAY,
     "Array",
     "Duplicate strokes into an array"},
    {eModifierType_GreasePencilBuild,
     "GREASE_PENCIL_BUILD",
     ICON_MOD_BUILD,
     "Build",
     "Grease Pencil build modifier"},
    {eModifierType_GreasePencilLength,
     "GREASE_PENCIL_LENGTH",
     ICON_MOD_LENGTH,
     "Length",
     "Grease Pencil length modifier"},
    {eModifierType_GreasePencilLineart,
     "LINEART",
     ICON_MOD_LINEART,
     "Line Art",
     "Generate Line Art from scene geometries"},
    {eModifierType_GreasePencilMirror,
     "GREASE_PENCIL_MIRROR",
     ICON_MOD_MIRROR,
     "Mirror",
     "Duplicate strokes like a mirror"},
    {eModifierType_GreasePencilMultiply,
     "GREASE_PENCIL_MULTIPLY",
     ICON_GP_MULTIFRAME_EDITING,
     "Multiple Strokes",
     "Generate multiple strokes around original strokes"},
    {eModifierType_GreasePencilSimplify,
     "GREASE_PENCIL_SIMPLIFY",
     ICON_MOD_SIMPLIFY,
     "Simplify",
     "Simplify stroke reducing number of points"},
    {eModifierType_GreasePencilSubdiv,
     "GREASE_PENCIL_SUBDIV",
     ICON_MOD_SUBSURF,
     "Subdivide",
     "Grease Pencil subdivide modifier"},
    {eModifierType_GreasePencilEnvelope,
     "GREASE_PENCIL_ENVELOPE",
     ICON_MOD_ENVELOPE,
     "Envelope",
     "Create an envelope shape"},
    {eModifierType_GreasePencilOutline,
     "GREASE_PENCIL_OUTLINE",
     ICON_MOD_OUTLINE,
     "Outline",
     "Convert stroke to outline"},

    RNA_ENUM_ITEM_HEADING(N_("Deform"), nullptr),
    {eModifierType_Armature,
     "ARMATURE",
     ICON_MOD_ARMATURE,
     "Armature",
     "Deform the shape using an armature object"},
    {eModifierType_Cast,
     "CAST",
     ICON_MOD_CAST,
     "Cast",
     "Shift the shape towards a predefined primitive"},
    {eModifierType_Curve, "CURVE", ICON_MOD_CURVE, "Curve", "Bend the mesh using a curve object"},
    {eModifierType_Displace,
     "DISPLACE",
     ICON_MOD_DISPLACE,
     "Displace",
     "Offset vertices based on a texture"},
    {eModifierType_Hook, "HOOK", ICON_HOOK, "Hook", "Deform specific points using another object"},
    {eModifierType_LaplacianDeform,
     "LAPLACIANDEFORM",
     ICON_MOD_MESHDEFORM,
     "Laplacian Deform",
     "Deform based a series of anchor points"},
    {eModifierType_Lattice,
     "LATTICE",
     ICON_MOD_LATTICE,
     "Lattice",
     "Deform using the shape of a lattice object"},
    {eModifierType_MeshDeform,
     "MESH_DEFORM",
     ICON_MOD_MESHDEFORM,
     "Mesh Deform",
     "Deform using a different mesh, which acts as a deformation cage"},
    {eModifierType_Shrinkwrap,
     "SHRINKWRAP",
     ICON_MOD_SHRINKWRAP,
     "Shrinkwrap",
     "Project the shape onto another object"},
    {eModifierType_SimpleDeform,
     "SIMPLE_DEFORM",
     ICON_MOD_SIMPLEDEFORM,
     "Simple Deform",
     "Deform the shape by twisting, bending, tapering or stretching"},
    {eModifierType_Smooth,
     "SMOOTH",
     ICON_MOD_SMOOTH,
     "Smooth",
     "Smooth the mesh by flattening the angles between adjacent faces"},
    {eModifierType_CorrectiveSmooth,
     "CORRECTIVE_SMOOTH",
     ICON_MOD_SMOOTH,
     "Smooth Corrective",
     "Smooth the mesh while still preserving the volume"},
    {eModifierType_LaplacianSmooth,
     "LAPLACIANSMOOTH",
     ICON_MOD_SMOOTH,
     "Smooth Laplacian",
     "Reduce the noise on a mesh surface with minimal changes to its shape"},
    {eModifierType_SurfaceDeform,
     "SURFACE_DEFORM",
     ICON_MOD_MESHDEFORM,
     "Surface Deform",
     "Transfer motion from another mesh"},
    {eModifierType_Warp,
     "WARP",
     ICON_MOD_WARP,
     "Warp",
     "Warp parts of a mesh to a new location in a very flexible way thanks to 2 specified "
     "objects"},
    {eModifierType_Wave,
     "WAVE",
     ICON_MOD_WAVE,
     "Wave",
     "Adds a ripple-like motion to an object's geometry"},
    {eModifierType_VolumeDisplace,
     "VOLUME_DISPLACE",
     ICON_VOLUME_DATA,
     "Volume Displace",
     "Deform volume based on noise or other vector fields"}, /* TODO: Use correct icon. */
    {eModifierType_GreasePencilHook,
     "GREASE_PENCIL_HOOK",
     ICON_HOOK,
     "Hook",
     "Deform stroke points using objects"},
    {eModifierType_GreasePencilNoise,
     "GREASE_PENCIL_NOISE",
     ICON_MOD_NOISE,
     "Noise",
     "Generate noise wobble in Grease Pencil strokes"},
    {eModifierType_GreasePencilOffset,
     "GREASE_PENCIL_OFFSET",
     ICON_MOD_OFFSET,
     "Offset",
     "Change stroke location, rotation, or scale"},
    {eModifierType_GreasePencilSmooth,
     "GREASE_PENCIL_SMOOTH",
     ICON_SMOOTHCURVE,
     "Smooth",
     "Smooth Grease Pencil strokes"},
    {eModifierType_GreasePencilThickness,
     "GREASE_PENCIL_THICKNESS",
     ICON_MOD_THICKNESS,
     "Thickness",
     "Change stroke thickness"},
    {eModifierType_GreasePencilLattice,
     "GREASE_PENCIL_LATTICE",
     ICON_MOD_LATTICE,
     "Lattice",
     "Deform strokes using a lattice object"},
    {eModifierType_GreasePencilDash,
     "GREASE_PENCIL_DASH",
     ICON_MOD_DASH,
     "Dot Dash",
     "Generate dot-dash styled strokes"},
    {eModifierType_GreasePencilArmature,
     "GREASE_PENCIL_ARMATURE",
     ICON_MOD_ARMATURE,
     "Armature",
     "Deform stroke points using armature object"},
    {eModifierType_GreasePencilShrinkwrap,
     "GREASE_PENCIL_SHRINKWRAP",
     ICON_MOD_SHRINKWRAP,
     "Shrinkwrap",
     "Project the shape onto another object"},

    RNA_ENUM_ITEM_HEADING(N_("Physics"), nullptr),
    {eModifierType_Cloth, "CLOTH", ICON_MOD_CLOTH, "Cloth", "Physic simulation for cloth"},
    {eModifierType_Collision,
     "COLLISION",
     ICON_MOD_PHYSICS,
     "Collision",
     "For colliders participating in physics simulation, control which level in the modifier "
     "stack is used as the collision surface"},
    {eModifierType_DynamicPaint,
     "DYNAMIC_PAINT",
     ICON_MOD_DYNAMICPAINT,
     "Dynamic Paint",
     "Turn objects into paint canvases and brushes, creating color attributes, image sequences, "
     "or displacement"},
    {eModifierType_Explode,
     "EXPLODE",
     ICON_MOD_EXPLODE,
     "Explode",
     "Break apart the mesh faces and let them follow particles"},
    {eModifierType_Fluid,
     "FLUID",
     ICON_MOD_FLUIDSIM,
     "Fluid",
     "Physics simulation for fluids, like water, oil and smoke"},
    {eModifierType_Ocean, "OCEAN", ICON_MOD_OCEAN, "Ocean", "Generate a moving ocean surface"},
    {eModifierType_ParticleInstance,
     "PARTICLE_INSTANCE",
     ICON_MOD_PARTICLE_INSTANCE,
     "Particle Instance",
     "Duplicate mesh at the location of particles"},
    {eModifierType_ParticleSystem,
     "PARTICLE_SYSTEM",
     ICON_MOD_PARTICLES,
     "Particle System",
     "Spawn particles from the shape"},
    {eModifierType_Softbody,
     "SOFT_BODY",
     ICON_MOD_SOFT,
     "Soft Body",
     "Simulate soft deformable objects"},
    {eModifierType_Surface, "SURFACE", ICON_MODIFIER, "Surface", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_modifier_triangulate_quad_method_items[] = {
    {MOD_TRIANGULATE_QUAD_BEAUTY,
     "BEAUTY",
     0,
     "Beauty",
     "Split the quads in nice triangles, slower method"},
    {MOD_TRIANGULATE_QUAD_FIXED,
     "FIXED",
     0,
     "Fixed",
     "Split the quads on the first and third vertices"},
    {MOD_TRIANGULATE_QUAD_ALTERNATE,
     "FIXED_ALTERNATE",
     0,
     "Fixed Alternate",
     "Split the quads on the 2nd and 4th vertices"},
    {MOD_TRIANGULATE_QUAD_SHORTEDGE,
     "SHORTEST_DIAGONAL",
     0,
     "Shortest Diagonal",
     "Split the quads along their shortest diagonal"},
    {MOD_TRIANGULATE_QUAD_LONGEDGE,
     "LONGEST_DIAGONAL",
     0,
     "Longest Diagonal",
     "Split the quads along their longest diagonal"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_modifier_triangulate_ngon_method_items[] = {
    {MOD_TRIANGULATE_NGON_BEAUTY,
     "BEAUTY",
     0,
     "Beauty",
     "Arrange the new triangles evenly (slow)"},
    {MOD_TRIANGULATE_NGON_EARCLIP,
     "CLIP",
     0,
     "Clip",
     "Split the polygons with an ear clipping algorithm"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_modifier_shrinkwrap_mode_items[] = {
    {MOD_SHRINKWRAP_ON_SURFACE,
     "ON_SURFACE",
     0,
     "On Surface",
     "The point is constrained to the surface of the target object, "
     "with distance offset towards the original point location"},
    {MOD_SHRINKWRAP_INSIDE,
     "INSIDE",
     0,
     "Inside",
     "The point is constrained to be inside the target object"},
    {MOD_SHRINKWRAP_OUTSIDE,
     "OUTSIDE",
     0,
     "Outside",
     "The point is constrained to be outside the target object"},
    {MOD_SHRINKWRAP_OUTSIDE_SURFACE,
     "OUTSIDE_SURFACE",
     0,
     "Outside Surface",
     "The point is constrained to the surface of the target object, "
     "with distance offset always to the outside, towards or away from the original location"},
    {MOD_SHRINKWRAP_ABOVE_SURFACE,
     "ABOVE_SURFACE",
     0,
     "Above Surface",
     "The point is constrained to the surface of the target object, "
     "with distance offset applied exactly along the target normal"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_shrinkwrap_type_items[] = {
    {MOD_SHRINKWRAP_NEAREST_SURFACE,
     "NEAREST_SURFACEPOINT",
     0,
     "Nearest Surface Point",
     "Shrink the mesh to the nearest target surface"},
    {MOD_SHRINKWRAP_PROJECT,
     "PROJECT",
     0,
     "Project",
     "Shrink the mesh to the nearest target surface along a given axis"},
    {MOD_SHRINKWRAP_NEAREST_VERTEX,
     "NEAREST_VERTEX",
     0,
     "Nearest Vertex",
     "Shrink the mesh to the nearest target vertex"},
    {MOD_SHRINKWRAP_TARGET_PROJECT,
     "TARGET_PROJECT",
     0,
     "Target Normal Project",
     "Shrink the mesh to the nearest target surface "
     "along the interpolated vertex normals of the target"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_shrinkwrap_face_cull_items[] = {
    {0, "OFF", 0, "Off", "No culling"},
    {MOD_SHRINKWRAP_CULL_TARGET_FRONTFACE,
     "FRONT",
     0,
     "Front",
     "No projection when in front of the face"},
    {MOD_SHRINKWRAP_CULL_TARGET_BACKFACE, "BACK", 0, "Back", "No projection when behind the face"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_node_warning_type_items[] = {
    {int(nodes::NodeWarningType::Error), "ERROR", ICON_STATUS_ERROR_FILLED, "Error", ""},
    {int(nodes::NodeWarningType::Warning), "WARNING", ICON_STATUS_WARNING_FILLED, "Warning", ""},
    {int(nodes::NodeWarningType::Info), "INFO", ICON_STATUS_INFO_FILLED, "Info", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

#ifndef RNA_RUNTIME
/* use eWarp_Falloff_*** & eHook_Falloff_***, they're in sync */
static const EnumPropertyItem modifier_warp_falloff_items[] = {
    {eWarp_Falloff_None, "NONE", 0, "No Falloff", ""},
    {eWarp_Falloff_Curve, "CURVE", 0, "Curve", ""},
    {eWarp_Falloff_Smooth, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", ""},
    {eWarp_Falloff_Sphere, "SPHERE", ICON_SPHERECURVE, "Sphere", ""},
    {eWarp_Falloff_Root, "ROOT", ICON_ROOTCURVE, "Root", ""},
    {eWarp_Falloff_InvSquare, "INVERSE_SQUARE", ICON_INVERSESQUARECURVE, "Inverse Square", ""},
    {eWarp_Falloff_Sharp, "SHARP", ICON_SHARPCURVE, "Sharp", ""},
    {eWarp_Falloff_Linear, "LINEAR", ICON_LINCURVE, "Linear", ""},
    {eWarp_Falloff_Const, "CONSTANT", ICON_NOCURVE, "Constant", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

/* ***** Data Transfer ***** */

const EnumPropertyItem rna_enum_dt_method_vertex_items[] = {
    {MREMAP_MODE_TOPOLOGY, "TOPOLOGY", 0, "Topology", "Copy from identical topology meshes"},
    {MREMAP_MODE_VERT_NEAREST, "NEAREST", 0, "Nearest Vertex", "Copy from closest vertex"},
    {MREMAP_MODE_VERT_EDGE_NEAREST,
     "EDGE_NEAREST",
     0,
     "Nearest Edge Vertex",
     "Copy from closest vertex of closest edge"},
    {MREMAP_MODE_VERT_EDGEINTERP_NEAREST,
     "EDGEINTERP_NEAREST",
     0,
     "Nearest Edge Interpolated",
     "Copy from interpolated values of vertices from closest point on closest edge"},
    {MREMAP_MODE_VERT_FACE_NEAREST,
     "POLY_NEAREST",
     0,
     "Nearest Face Vertex",
     "Copy from closest vertex of closest face"},
    {MREMAP_MODE_VERT_POLYINTERP_NEAREST,
     "POLYINTERP_NEAREST",
     0,
     "Nearest Face Interpolated",
     "Copy from interpolated values of vertices from closest point on closest face"},
    {MREMAP_MODE_VERT_POLYINTERP_VNORPROJ,
     "POLYINTERP_VNORPROJ",
     0,
     "Projected Face Interpolated",
     "Copy from interpolated values of vertices from point on closest face hit by "
     "normal-projection"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_method_edge_items[] = {
    {MREMAP_MODE_TOPOLOGY, "TOPOLOGY", 0, "Topology", "Copy from identical topology meshes"},
    {MREMAP_MODE_EDGE_VERT_NEAREST,
     "VERT_NEAREST",
     0,
     "Nearest Vertices",
     "Copy from most similar edge (edge which vertices are the closest of destination edge's "
     "ones)"},
    {MREMAP_MODE_EDGE_NEAREST,
     "NEAREST",
     0,
     "Nearest Edge",
     "Copy from closest edge (using midpoints)"},
    {MREMAP_MODE_EDGE_POLY_NEAREST,
     "POLY_NEAREST",
     0,
     "Nearest Face Edge",
     "Copy from closest edge of closest face (using midpoints)"},
    {MREMAP_MODE_EDGE_EDGEINTERP_VNORPROJ,
     "EDGEINTERP_VNORPROJ",
     0,
     "Projected Edge Interpolated",
     "Interpolate all source edges hit by the projection of destination one along its own normal "
     "(from vertices)"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_method_loop_items[] = {
    {MREMAP_MODE_TOPOLOGY, "TOPOLOGY", 0, "Topology", "Copy from identical topology meshes"},
    {MREMAP_MODE_LOOP_NEAREST_LOOPNOR,
     "NEAREST_NORMAL",
     0,
     "Nearest Corner and Best Matching Normal",
     "Copy from nearest corner which has the best matching normal"},
    {MREMAP_MODE_LOOP_NEAREST_POLYNOR,
     "NEAREST_POLYNOR",
     0,
     "Nearest Corner and Best Matching Face Normal",
     "Copy from nearest corner which has the face with the best matching normal to destination "
     "corner's face one"},
    {MREMAP_MODE_LOOP_POLY_NEAREST,
     "NEAREST_POLY",
     0,
     "Nearest Corner of Nearest Face",
     "Copy from nearest corner of nearest face"},
    {MREMAP_MODE_LOOP_POLYINTERP_NEAREST,
     "POLYINTERP_NEAREST",
     0,
     "Nearest Face Interpolated",
     "Copy from interpolated corners of the nearest source face"},
    {MREMAP_MODE_LOOP_POLYINTERP_LNORPROJ,
     "POLYINTERP_LNORPROJ",
     0,
     "Projected Face Interpolated",
     "Copy from interpolated corners of the source face hit by corner normal projection"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_method_poly_items[] = {
    {MREMAP_MODE_TOPOLOGY, "TOPOLOGY", 0, "Topology", "Copy from identical topology meshes"},
    {MREMAP_MODE_POLY_NEAREST,
     "NEAREST",
     0,
     "Nearest Face",
     "Copy from nearest face (using center points)"},
    {MREMAP_MODE_POLY_NOR,
     "NORMAL",
     0,
     "Best Normal-Matching",
     "Copy from source face which normal is the closest to destination one"},
    {MREMAP_MODE_POLY_POLYINTERP_PNORPROJ,
     "POLYINTERP_PNORPROJ",
     0,
     "Projected Face Interpolated",
     "Interpolate all source polygons intersected by the projection of destination one along its "
     "own normal"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_mix_mode_items[] = {
    {CDT_MIX_TRANSFER, "REPLACE", 0, "Replace", "Overwrite all elements' data"},
    {CDT_MIX_REPLACE_ABOVE_THRESHOLD,
     "ABOVE_THRESHOLD",
     0,
     "Above Threshold",
     "Only replace destination elements where data is above given threshold (exact behavior "
     "depends on data type)"},
    {CDT_MIX_REPLACE_BELOW_THRESHOLD,
     "BELOW_THRESHOLD",
     0,
     "Below Threshold",
     "Only replace destination elements where data is below given threshold (exact behavior "
     "depends on data type)"},
    {CDT_MIX_MIX,
     "MIX",
     0,
     "Mix",
     "Mix source value into destination one, using given threshold as factor"},
    {CDT_MIX_ADD,
     "ADD",
     0,
     "Add",
     "Add source value to destination one, using given threshold as factor"},
    {CDT_MIX_SUB,
     "SUB",
     0,
     "Subtract",
     "Subtract source value to destination one, using given threshold as factor"},
    {CDT_MIX_MUL,
     "MUL",
     0,
     "Multiply",
     "Multiply source value to destination one, using given threshold as factor"},
    /* Etc. */
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_layers_select_src_items[] = {
    {DT_LAYERS_ACTIVE_SRC, "ACTIVE", 0, "Active Layer", "Only transfer active data layer"},
    {DT_LAYERS_ALL_SRC, "ALL", 0, "All Layers", "Transfer all data layers"},
    {DT_LAYERS_VGROUP_SRC_BONE_SELECT,
     "BONE_SELECT",
     0,
     "Selected Pose Bones",
     "Transfer all vertex groups used by selected pose bones"},
    {DT_LAYERS_VGROUP_SRC_BONE_DEFORM,
     "BONE_DEFORM",
     0,
     "Deform Pose Bones",
     "Transfer all vertex groups used by deform bones"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_dt_layers_select_dst_items[] = {
    {DT_LAYERS_ACTIVE_DST, "ACTIVE", 0, "Active Layer", "Affect active data layer of all targets"},
    {DT_LAYERS_NAME_DST, "NAME", 0, "By Name", "Match target data layers to affect by name"},
    {DT_LAYERS_INDEX_DST,
     "INDEX",
     0,
     "By Order",
     "Match target data layers to affect by order (indices)"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_axis_xy_items[] = {
    {0, "X", 0, "X", ""},
    {1, "Y", 0, "Y", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_axis_xyz_items[] = {
    {0, "X", 0, "X", ""},
    {1, "Y", 0, "Y", ""},
    {2, "Z", 0, "Z", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_axis_flag_xyz_items[] = {
    {(1 << 0), "X", 0, "X", ""},
    {(1 << 1), "Y", 0, "Y", ""},
    {(1 << 2), "Z", 0, "Z", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_subdivision_uv_smooth_items[] = {
    {SUBSURF_UV_SMOOTH_NONE, "NONE", 0, "None", "UVs are not smoothed, boundaries are kept sharp"},
    {SUBSURF_UV_SMOOTH_PRESERVE_CORNERS,
     "PRESERVE_CORNERS",
     0,
     "Keep Corners",
     "UVs are smoothed, corners on discontinuous boundary are kept sharp"},
    {SUBSURF_UV_SMOOTH_PRESERVE_CORNERS_AND_JUNCTIONS,
     "PRESERVE_CORNERS_AND_JUNCTIONS",
     0,
     "Keep Corners, Junctions",
     "UVs are smoothed, corners on discontinuous boundary and "
     "junctions of 3 or more regions are kept sharp"},
    {SUBSURF_UV_SMOOTH_PRESERVE_CORNERS_JUNCTIONS_AND_CONCAVE,
     "PRESERVE_CORNERS_JUNCTIONS_AND_CONCAVE",
     0,
     "Keep Corners, Junctions, Concave",
     "UVs are smoothed, corners on discontinuous boundary, "
     "junctions of 3 or more regions and darts and concave corners are kept sharp"},
    {SUBSURF_UV_SMOOTH_PRESERVE_BOUNDARIES,
     "PRESERVE_BOUNDARIES",
     0,
     "Keep Boundaries",
     "UVs are smoothed, boundaries are kept sharp"},
    {SUBSURF_UV_SMOOTH_ALL, "SMOOTH_ALL", 0, "All", "UVs and boundaries are smoothed"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_subdivision_boundary_smooth_items[] = {
    {SUBSURF_BOUNDARY_SMOOTH_PRESERVE_CORNERS,
     "PRESERVE_CORNERS",
     0,
     "Keep Corners",
     "Smooth boundaries, but corners are kept sharp"},
    {SUBSURF_BOUNDARY_SMOOTH_ALL, "ALL", 0, "All", "Smooth boundaries, including corners"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem grease_pencil_build_time_mode_items[] = {
    {MOD_GREASE_PENCIL_BUILD_TIMEMODE_DRAWSPEED,
     "DRAWSPEED",
     0,
     "Natural Drawing Speed",
     "Use recorded speed multiplied by a factor"},
    {MOD_GREASE_PENCIL_BUILD_TIMEMODE_FRAMES,
     "FRAMES",
     0,
     "Number of Frames",
     "Set a fixed number of frames for all build animations"},
    {MOD_GREASE_PENCIL_BUILD_TIMEMODE_PERCENTAGE,
     "PERCENTAGE",
     0,
     "Percentage Factor",
     "Set a manual percentage to build"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <algorithm>
#  include <fmt/format.h>

#  include "DNA_curve_types.h"
#  include "DNA_fluid_types.h"
#  include "DNA_material_types.h"
#  include "DNA_mesh_types.h"
#  include "DNA_object_force_types.h"
#  include "DNA_particle_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_attribute.hh"
#  include "BKE_bake_geometry_nodes_modifier.hh"
#  include "BKE_cachefile.hh"
#  include "BKE_compute_contexts.hh"
#  include "BKE_context.hh"
#  include "BKE_curveprofile.h"
#  include "BKE_deform.hh"
#  include "BKE_dynamic_override.hh"
#  include "BKE_fluid.h"
#  include "BKE_lib_id.hh"
#  include "BKE_lib_override.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_material.hh"
#  include "BKE_mesh_runtime.hh"
#  include "BKE_modifier.hh"
#  include "BKE_multires.hh"
#  include "BKE_object.hh"
#  include "BKE_ocean.h"
#  include "BKE_particle.h"

#  include "BLI_sort_utils.hh"
#  include "BLI_string_utils.hh"

#  include "DEG_depsgraph.hh"
#  include "DEG_depsgraph_build.hh"
#  include "DEG_depsgraph_query.hh"

#  include "MOD_nodes.hh"

#  include "NOD_nodes_srna.hh"

#  include "ED_object.hh"

#  ifdef WITH_ALEMBIC
#    include "ABC_alembic.h"
#  endif

namespace blender {

static void rna_UVProject_projectors_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  UVProjectModifierData *uvp = static_cast<UVProjectModifierData *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           static_cast<void *>(uvp->projectors),
                           sizeof(Object *),
                           uvp->projectors_num,
                           0,
                           nullptr);
}

static StructRNA *rna_Modifier_refine(PointerRNA *ptr)
{
  ModifierData *md = static_cast<ModifierData *>(ptr->data);
  const ModifierTypeInfo *modifier_type = BKE_modifier_get_info(md->type);
  if (modifier_type != nullptr) {
    return *modifier_type->srna;
  }
  return RNA_Modifier;
}

static void rna_Modifier_name_set(PointerRNA *ptr, const char *value)
{
  ModifierData *md = static_cast<ModifierData *>(ptr->data);
  char oldname[sizeof(md->name)];

  /* make a copy of the old name first */
  STRNCPY(oldname, md->name);

  /* copy the new name into the name slot */
  STRNCPY_UTF8(md->name, value);

  /* make sure the name is truly unique */
  if (ptr->owner_id) {
    Object *ob = id_cast<Object *>(ptr->owner_id);
    BKE_modifier_unique_name(&ob->modifiers, md);

    if (Main *bmain = ob->id.owner_bmain_for_write()) {
      const std::string old_infix = RNA_path_name_to_infix(oldname);
      const std::string new_infix = RNA_path_name_to_infix(md->name);
      BKE_animdata_fix_paths(ob->id,
                             "modifiers",
                             old_infix,
                             new_infix,
                             /*verify_paths=*/true,
                             *bmain);
      bke::dynoverride::fix_rna_paths_rename(*bmain,
                                             ob->id,
                                             "modifiers",
                                             old_infix,
                                             new_infix,
                                             0,
                                             0,
                                             /*verify_paths=*/true,
                                             /*infix_is_name=*/false);
    }
  }
}

static void rna_Modifier_name_update(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  DEG_relations_tag_update(bmain);
}

static std::optional<std::string> rna_Modifier_path(const PointerRNA *ptr)
{
  const ModifierData *md = static_cast<const ModifierData *>(ptr->data);
  char name_esc[sizeof(md->name) * 2];

  BLI_str_escape(name_esc, md->name);
  return fmt::format("modifiers[\"{}\"]", name_esc);
}

static void rna_Modifier_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_GEOMETRY);
  WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ptr->owner_id);
}

static void rna_Modifier_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Modifier_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
}

static void rna_NodesModifier_bake_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Modifier_update(bmain, scene, ptr);
  WM_main_add_notifier(NC_NODE | NA_EDITED, ptr->owner_id);
}

static void rna_Modifier_is_active_set(PointerRNA *ptr, bool value)
{
  ModifierData *md = static_cast<ModifierData *>(ptr->data);

  if (value) {
    /* Disable the active flag of all other modifiers. */
    for (ModifierData *prev_md = md->prev; prev_md != nullptr; prev_md = prev_md->prev) {
      prev_md->flag &= ~eModifierFlag_Active;
    }
    for (ModifierData *next_md = md->next; next_md != nullptr; next_md = next_md->next) {
      next_md->flag &= ~eModifierFlag_Active;
    }

    md->flag |= eModifierFlag_Active;
    WM_main_add_notifier(NC_OBJECT | ND_MODIFIER, ptr->owner_id);
  }
}

static void rna_Modifier_use_pin_to_last_set(PointerRNA *ptr, bool value)
{
  Object *object = reinterpret_cast<Object *>(ptr->owner_id);
  ModifierData *md = static_cast<ModifierData *>(ptr->data);
  SET_FLAG_FROM_TEST(md->flag, value, eModifierFlag_PinLast);

  int to_index = BLI_findindex(&object->modifiers, md);
  if (value) {
    ModifierData *md_iter = md;
    while (md_iter->next && (md_iter->next->flag & eModifierFlag_PinLast) == 0) {
      to_index++;
      md_iter = md_iter->next;
    }
  }
  else {
    ModifierData *md_iter = md;
    while (md_iter->prev && (md_iter->prev->flag & eModifierFlag_PinLast)) {
      to_index--;
      md_iter = md_iter->prev;
    }
  }
  ed::object::modifier_move_to_index(nullptr, RPT_ERROR, object, md, to_index, true);
}

/* Vertex Groups */

#  define RNA_MOD_VGROUP_NAME_SET(_type, _prop) \
    static void rna_##_type##Modifier_##_prop##_set(PointerRNA *ptr, const char *value) \
    { \
      _type##ModifierData *tmd = (_type##ModifierData *)ptr->data; \
      rna_object_vgroup_name_set(ptr, value, tmd->_prop); \
    }

RNA_MOD_VGROUP_NAME_SET(Armature, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Bevel, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Cast, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Curve, name);
RNA_MOD_VGROUP_NAME_SET(DataTransfer, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Decimate, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(CorrectiveSmooth, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Displace, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Hook, name);
RNA_MOD_VGROUP_NAME_SET(LaplacianDeform, anchor_grp_name);
RNA_MOD_VGROUP_NAME_SET(LaplacianSmooth, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Lattice, name);
RNA_MOD_VGROUP_NAME_SET(Mask, vgroup);
RNA_MOD_VGROUP_NAME_SET(MeshCache, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(MeshDeform, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(NormalEdit, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Shrinkwrap, vgroup_name);
RNA_MOD_VGROUP_NAME_SET(SimpleDeform, vgroup_name);
RNA_MOD_VGROUP_NAME_SET(Smooth, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Solidify, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Solidify, shell_defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Solidify, rim_defgrp_name);
RNA_MOD_VGROUP_NAME_SET(SurfaceDeform, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(UVWarp, vgroup_name);
RNA_MOD_VGROUP_NAME_SET(Warp, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Wave, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightVGEdit, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightVGEdit, mask_defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightVGMix, defgrp_name_a);
RNA_MOD_VGROUP_NAME_SET(WeightVGMix, defgrp_name_b);
RNA_MOD_VGROUP_NAME_SET(WeightVGMix, mask_defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightVGProximity, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightVGProximity, mask_defgrp_name);
RNA_MOD_VGROUP_NAME_SET(WeightedNormal, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Weld, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(Wireframe, defgrp_name);
RNA_MOD_VGROUP_NAME_SET(GreasePencilWeightAngle, target_vgname);
RNA_MOD_VGROUP_NAME_SET(GreasePencilWeightProximity, target_vgname);
RNA_MOD_VGROUP_NAME_SET(GreasePencilLineart, vgname);
RNA_MOD_VGROUP_NAME_SET(GreasePencilBuild, target_vgname);

static void rna_ExplodeModifier_vgroup_get(PointerRNA *ptr, char *value)
{
  ExplodeModifierData *emd = static_cast<ExplodeModifierData *>(ptr->data);
  rna_object_vgroup_name_index_get(ptr, value, emd->vgroup);
}

static int rna_ExplodeModifier_vgroup_length(PointerRNA *ptr)
{
  ExplodeModifierData *emd = static_cast<ExplodeModifierData *>(ptr->data);
  return rna_object_vgroup_name_index_length(ptr, emd->vgroup);
}

static void rna_ExplodeModifier_vgroup_set(PointerRNA *ptr, const char *value)
{
  ExplodeModifierData *emd = static_cast<ExplodeModifierData *>(ptr->data);
  rna_object_vgroup_name_index_set(ptr, value, &emd->vgroup);
}

#  undef RNA_MOD_VGROUP_NAME_SET

/* UV layers */

#  define RNA_MOD_UVLAYER_NAME_SET(_type, _prop) \
    static void rna_##_type##Modifier_##_prop##_set(PointerRNA *ptr, const char *value) \
    { \
      _type##ModifierData *tmd = (_type##ModifierData *)ptr->data; \
      rna_object_uvlayer_name_set(ptr, value, tmd->_prop); \
    }

RNA_MOD_UVLAYER_NAME_SET(MappingInfo, uvlayer_name);
RNA_MOD_UVLAYER_NAME_SET(UVProject, uvlayer_name);
RNA_MOD_UVLAYER_NAME_SET(UVWarp, uvlayer_name);
RNA_MOD_UVLAYER_NAME_SET(WeightVGEdit, mask_tex_uvlayer_name);
RNA_MOD_UVLAYER_NAME_SET(WeightVGMix, mask_tex_uvlayer_name);
RNA_MOD_UVLAYER_NAME_SET(WeightVGProximity, mask_tex_uvlayer_name);

#  undef RNA_MOD_UVLAYER_NAME_SET

/* Objects */

static void modifier_object_set(Object *self, Object **ob_p, int type, PointerRNA value)
{
  Object *ob = static_cast<Object *>(value.data);

  if (!self || ob != self) {
    if (!ob || type == OB_EMPTY || ob->type == type) {
      id_lib_extern(id_cast<ID *>(ob));
      *ob_p = ob;
    }
  }
}

#  define RNA_MOD_OBJECT_SET(_type, _prop, _obtype) \
    static void rna_##_type##Modifier_##_prop##_set( \
        PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/) \
    { \
      _type##ModifierData *tmd = (_type##ModifierData *)ptr->data; \
      modifier_object_set((Object *)ptr->owner_id, &tmd->_prop, _obtype, value); \
    }

RNA_MOD_OBJECT_SET(Armature, object, OB_ARMATURE);
RNA_MOD_OBJECT_SET(Array, start_cap, OB_MESH);
RNA_MOD_OBJECT_SET(Array, end_cap, OB_MESH);
RNA_MOD_OBJECT_SET(Array, curve_ob, OB_CURVES_LEGACY);
RNA_MOD_OBJECT_SET(Boolean, object, OB_MESH);
RNA_MOD_OBJECT_SET(Cast, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(Curve, object, OB_CURVES_LEGACY);
RNA_MOD_OBJECT_SET(DataTransfer, ob_source, OB_MESH);
RNA_MOD_OBJECT_SET(Lattice, object, OB_LATTICE);
RNA_MOD_OBJECT_SET(Mask, ob_arm, OB_ARMATURE);
RNA_MOD_OBJECT_SET(MeshDeform, object, OB_MESH);
RNA_MOD_OBJECT_SET(NormalEdit, target, OB_EMPTY);
RNA_MOD_OBJECT_SET(Shrinkwrap, target, OB_MESH);
RNA_MOD_OBJECT_SET(Shrinkwrap, auxTarget, OB_MESH);
RNA_MOD_OBJECT_SET(SurfaceDeform, target, OB_MESH);
RNA_MOD_OBJECT_SET(GreasePencilMirror, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilTint, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilLattice, object, OB_LATTICE);
RNA_MOD_OBJECT_SET(GreasePencilWeightProximity, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilHook, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilArmature, object, OB_ARMATURE);
RNA_MOD_OBJECT_SET(GreasePencilOutline, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilShrinkwrap, target, OB_MESH);
RNA_MOD_OBJECT_SET(GreasePencilShrinkwrap, aux_target, OB_MESH);
RNA_MOD_OBJECT_SET(GreasePencilBuild, object, OB_EMPTY);
RNA_MOD_OBJECT_SET(GreasePencilLineart, source_camera, OB_CAMERA);

static void rna_HookModifier_object_set(PointerRNA *ptr,
                                        PointerRNA value,
                                        ReportList * /*reports*/)
{
  Object *owner = id_cast<Object *>(ptr->owner_id);
  HookModifierData *hmd = static_cast<HookModifierData *>(ptr->data);
  Object *ob = static_cast<Object *>(value.data);

  hmd->object = ob;
  id_lib_extern(id_cast<ID *>(ob));
  BKE_object_modifier_hook_reset(owner, hmd);
}

static bool rna_HookModifier_object_override_apply(Main *bmain,
                                                   RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PointerRNA *ptr_src = &rnaapply_ctx.ptr_src;
  PointerRNA *ptr_storage = &rnaapply_ctx.ptr_storage;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;
  PropertyRNA *prop_src = rnaapply_ctx.prop_src;
  const int len_dst = rnaapply_ctx.len_src;
  const int len_src = rnaapply_ctx.len_src;
  const int len_storage = rnaapply_ctx.len_storage;
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;

  BLI_assert(len_dst == len_src && (!ptr_storage || len_dst == len_storage) && len_dst == 0);
  BLI_assert(opop->operation == LIBOVERRIDE_OP_REPLACE &&
             "Unsupported RNA override operation on Hook modifier target object pointer");
  UNUSED_VARS_NDEBUG(ptr_storage, len_dst, len_src, len_storage, opop);

  /* We need a special handling here because setting hook target resets invert parent matrix,
   * which is evil in our case. */
  HookModifierData *hmd = static_cast<HookModifierData *>(ptr_dst->data);
  Object *owner = id_cast<Object *>(ptr_dst->owner_id);
  Object *target_dst = static_cast<Object *>(RNA_property_pointer_get(ptr_dst, prop_dst).data);
  Object *target_src = static_cast<Object *>(RNA_property_pointer_get(ptr_src, prop_src).data);

  BLI_assert(target_dst == hmd->object);

  if (target_src == target_dst) {
    return false;
  }

  hmd->object = target_src;
  if (target_src == nullptr) {
    /* The only case where we do want default behavior (with matrix reset). */
    BKE_object_modifier_hook_reset(owner, hmd);
  }
  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
  }
  return true;
}

static void rna_HookModifier_subtarget_set(PointerRNA *ptr, const char *value)
{
  Object *owner = id_cast<Object *>(ptr->owner_id);
  HookModifierData *hmd = static_cast<HookModifierData *>(ptr->data);

  STRNCPY(hmd->subtarget, value);
  BKE_object_modifier_hook_reset(owner, hmd);
}

static int rna_HookModifier_vertex_indices_get_length(const PointerRNA *ptr,
                                                      int length[RNA_MAX_ARRAY_DIMENSION])
{
  const HookModifierData *hmd = static_cast<const HookModifierData *>(ptr->data);
  int indexar_num = hmd->indexar ? hmd->indexar_num : 0;
  return (length[0] = indexar_num);
}

static void rna_HookModifier_vertex_indices_get(PointerRNA *ptr, int *values)
{
  HookModifierData *hmd = static_cast<HookModifierData *>(ptr->data);
  if (hmd->indexar != nullptr) {
    memcpy(values, hmd->indexar, sizeof(int) * hmd->indexar_num);
  }
}

static void rna_HookModifier_vertex_indices_set(HookModifierData *hmd,
                                                ReportList *reports,
                                                const int *indices,
                                                int indices_num)
{
  if (indices_num <= 0) {
    MEM_SAFE_DELETE(hmd->indexar);
    hmd->indexar_num = 0;
  }
  else {
    /* Reject negative indices. */
    for (int i = 0; i < indices_num; i++) {
      if (indices[i] < 0) {
        BKE_reportf(reports, RPT_ERROR, "Negative vertex index in vertex_indices_set");
        return;
      }
    }

    /* Copy and sort the index array. */
    size_t size = sizeof(int) * indices_num;
    int *buffer = MEM_new_array_uninitialized<int>(size_t(indices_num), "hook indexar");
    memcpy(buffer, indices, size);

    qsort(buffer, indices_num, sizeof(int), BLI_sortutil_cmp_int);

    /* Reject duplicate indices. */
    for (int i = 1; i < indices_num; i++) {
      if (buffer[i] == buffer[i - 1]) {
        BKE_reportf(reports, RPT_ERROR, "Duplicate index %d in vertex_indices_set", buffer[i]);
        MEM_delete(buffer);
        return;
      }
    }

    /* Success - save the new array. */
    MEM_SAFE_DELETE(hmd->indexar);
    hmd->indexar = buffer;
    hmd->indexar_num = indices_num;
  }
}

static PointerRNA rna_UVProjector_object_get(PointerRNA *ptr)
{
  Object **ob = static_cast<Object **>(ptr->data);
  return RNA_id_pointer_create(reinterpret_cast<ID *>(*ob));
}

static void rna_UVProjector_object_set(PointerRNA *ptr, PointerRNA value, ReportList * /*reports*/)
{
  Object **ob_p = static_cast<Object **>(ptr->data);
  Object *ob = static_cast<Object *>(value.data);
  id_lib_extern(id_cast<ID *>(ob));
  *ob_p = ob;
}

#  undef RNA_MOD_OBJECT_SET

/* Other rna callbacks */

static void rna_fluid_set_type(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  FluidModifierData *fmd = static_cast<FluidModifierData *>(ptr->data);
  Object *ob = id_cast<Object *>(ptr->owner_id);

  /* nothing changed */
  if ((fmd->type & MOD_FLUID_TYPE_DOMAIN) && fmd->domain) {
    return;
  }

#  ifdef WITH_FLUID
  BKE_fluid_modifier_free(fmd);             /* XXX TODO: completely free all 3 pointers */
  BKE_fluid_modifier_create_type_data(fmd); /* create regarding of selected type */
#  endif

  switch (fmd->type) {
    case MOD_FLUID_TYPE_DOMAIN:
      ob->dt = OB_WIRE;
      break;
    case MOD_FLUID_TYPE_FLOW:
    case MOD_FLUID_TYPE_EFFEC:
    default:
      break;
  }

  /* update dependency since a domain - other type switch could have happened */
  rna_Modifier_dependency_update(bmain, scene, ptr);
}

static void rna_MultiresModifier_level_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  MultiresModifierData *mmd = static_cast<MultiresModifierData *>(ptr->data);

  *min = 0;
  *max = max_ii(0, mmd->totlvl); /* intentionally _not_ -1 */
}

static bool rna_MultiresModifier_external_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  Mesh *mesh = id_cast<Mesh *>(ob->data);

  return CustomData_external_test(&mesh->corner_data, CD_MDISPS);
}

static void rna_MultiresModifier_filepath_get(PointerRNA *ptr, char *value)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  CustomDataExternal *external = (id_cast<Mesh *>(ob->data))->corner_data.external;

  strcpy(value, (external) ? external->filepath : "");
}

static void rna_MultiresModifier_filepath_set(PointerRNA *ptr, const char *value)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  CustomDataExternal *external = (id_cast<Mesh *>(ob->data))->corner_data.external;

  if (external && !STREQ(external->filepath, value)) {
    STRNCPY(external->filepath, value);
    multires_force_external_reload(ob);
  }
}

static int rna_MultiresModifier_filepath_length(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  CustomDataExternal *external = (id_cast<Mesh *>(ob->data))->corner_data.external;

  return strlen((external) ? external->filepath : "");
}

static int rna_ShrinkwrapModifier_face_cull_get(PointerRNA *ptr)
{
  ShrinkwrapModifierData *swm = static_cast<ShrinkwrapModifierData *>(ptr->data);
  return swm->shrinkOpts & MOD_SHRINKWRAP_CULL_TARGET_MASK;
}

static void rna_ShrinkwrapModifier_face_cull_set(PointerRNA *ptr, int value)
{
  ShrinkwrapModifierData *swm = static_cast<ShrinkwrapModifierData *>(ptr->data);
  swm->shrinkOpts = (swm->shrinkOpts & ~MOD_SHRINKWRAP_CULL_TARGET_MASK) | value;
}

static bool rna_MeshDeformModifier_is_bound_get(PointerRNA *ptr)
{
  return ((static_cast<MeshDeformModifierData *>(ptr->data))->bindcagecos != nullptr);
}

static PointerRNA rna_SoftBodyModifier_settings_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(*ptr, RNA_SoftBodySettings, ob->soft);
}

static PointerRNA rna_SoftBodyModifier_point_cache_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(*ptr, RNA_PointCache, ob->soft->shared->pointcache);
}

static PointerRNA rna_CollisionModifier_settings_get(PointerRNA *ptr)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  return RNA_pointer_create_with_parent(*ptr, RNA_CollisionSettings, ob->pd);
}

/* Special update function for setting the number of segments of the modifier that also resamples
 * the segments in the custom profile. */
static void rna_BevelModifier_update_segments(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BevelModifierData *bmd = static_cast<BevelModifierData *>(ptr->data);
  if (RNA_enum_get(ptr, "profile_type") == MOD_BEVEL_PROFILE_CUSTOM) {
    short segments = short(RNA_int_get(ptr, "segments"));
    BKE_curveprofile_init(bmd->custom_profile, segments);
  }
  rna_Modifier_update(bmain, scene, ptr);
}

static void rna_BevelModifier_weight_attribute_visit_for_search(
    const bContext * /*C*/,
    PointerRNA *ptr,
    PropertyRNA * /*prop*/,
    const char * /*edit_text*/,
    FunctionRef<void(StringPropertySearchVisitParams)> visit_fn)
{
  Object *ob = id_cast<Object *>(ptr->owner_id);
  if (ob->type != OB_MESH) {
    return;
  }
  PointerRNA mesh_ptr = RNA_id_pointer_create(ob->data);
  PropertyRNA *attributes_prop = RNA_struct_find_property(&mesh_ptr, "attributes");
  RNA_PROP_BEGIN (&mesh_ptr, itemptr, attributes_prop) {
    const StringRefNull name = rna_Attribute_name_get(itemptr);
    if (bke::allow_procedural_attribute_access(name)) {
      StringPropertySearchVisitParams visit_params{};
      visit_params.text = name;
      visit_fn(visit_params);
    }
  }
  RNA_PROP_END;
}

static void rna_UVProjectModifier_num_projectors_set(PointerRNA *ptr, int value)
{
  UVProjectModifierData *md = static_cast<UVProjectModifierData *>(ptr->data);
  int a;

  md->projectors_num = std::clamp(value, 1, MOD_UVPROJECT_MAXPROJECTORS);
  for (a = md->projectors_num; a < MOD_UVPROJECT_MAXPROJECTORS; a++) {
    md->projectors[a] = nullptr;
  }
}

static void rna_OceanModifier_init_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  OceanModifierData *omd = static_cast<OceanModifierData *>(ptr->data);

  BKE_ocean_free_modifier_cache(omd);
  rna_Modifier_update(bmain, scene, ptr);
}

static void rna_OceanModifier_ocean_chop_set(PointerRNA *ptr, float value)
{
  OceanModifierData *omd = static_cast<OceanModifierData *>(ptr->data);
  float old_value = omd->chop_amount;

  omd->chop_amount = value;

  if ((old_value == 0.0f && value > 0.0f) || (old_value > 0.0f && value == 0.0f)) {
    BKE_ocean_free_modifier_cache(omd);
  }
}

static void rna_OceanModifier_start_frame_set(PointerRNA *ptr, int value)
{
  OceanModifierData *omd = static_cast<OceanModifierData *>(ptr->data);
  CLAMP(value, MINAFRAME, MAXFRAME);
  omd->bakestart = std::min(value, omd->bakeend);
}

static void rna_OceanModifier_end_frame_set(PointerRNA *ptr, int value)
{
  OceanModifierData *omd = static_cast<OceanModifierData *>(ptr->data);
  CLAMP(value, MINAFRAME, MAXFRAME);
  omd->bakeend = std::max(value, omd->bakestart);
}

static bool rna_LaplacianDeformModifier_is_bind_get(PointerRNA *ptr)
{
  LaplacianDeformModifierData *lmd = static_cast<LaplacianDeformModifierData *>(ptr->data);
  return ((lmd->flag & MOD_LAPLACIANDEFORM_BIND) && (lmd->vertexco != nullptr));
}

/* NOTE: Curve and array modifiers requires curve path to be evaluated,
 * dependency graph will make sure that curve eval would create such a path,
 * but if curve was already evaluated we might miss path.
 *
 * So what we do here is: if path was not calculated for target curve we
 * tag it for update.
 */

static void rna_CurveModifier_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  CurveModifierData *cmd = static_cast<CurveModifierData *>(ptr->data);
  rna_Modifier_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
  if (cmd->object != nullptr) {
    Curve *curve = id_cast<Curve *>(cmd->object->data);
    if ((curve->flag & CU_PATH) == 0) {
      DEG_id_tag_update(&curve->id, ID_RECALC_GEOMETRY);
    }
  }
}

static void rna_ArrayModifier_dependency_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  ArrayModifierData *amd = static_cast<ArrayModifierData *>(ptr->data);
  rna_Modifier_update(bmain, scene, ptr);
  DEG_relations_tag_update(bmain);
  if (amd->curve_ob != nullptr) {
    Curve *curve = id_cast<Curve *>(amd->curve_ob->data);
    if ((curve->flag & CU_PATH) == 0) {
      DEG_id_tag_update(&curve->id, ID_RECALC_GEOMETRY);
    }
  }
}

static void rna_DataTransferModifier_use_data_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DataTransferModifierData *dtmd = static_cast<DataTransferModifierData *>(ptr->data);

  if (!(dtmd->flags & MOD_DATATRANSFER_USE_VERT)) {
    dtmd->data_types &= ~DT_TYPE_VERT_ALL;
  }
  if (!(dtmd->flags & MOD_DATATRANSFER_USE_EDGE)) {
    dtmd->data_types &= ~DT_TYPE_EDGE_ALL;
  }
  if (!(dtmd->flags & MOD_DATATRANSFER_USE_LOOP)) {
    dtmd->data_types &= ~DT_TYPE_LOOP_ALL;
  }
  if (!(dtmd->flags & MOD_DATATRANSFER_USE_POLY)) {
    dtmd->data_types &= ~DT_TYPE_POLY_ALL;
  }

  rna_Modifier_dependency_update(bmain, scene, ptr);
}

static void rna_DataTransferModifier_data_types_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  DataTransferModifierData *dtmd = static_cast<DataTransferModifierData *>(ptr->data);
  const int item_types = BKE_object_data_transfer_get_dttypes_item_types(dtmd->data_types);

  if (item_types & ME_VERT) {
    dtmd->flags |= MOD_DATATRANSFER_USE_VERT;
  }
  if (item_types & ME_EDGE) {
    dtmd->flags |= MOD_DATATRANSFER_USE_EDGE;
  }
  if (item_types & ME_LOOP) {
    dtmd->flags |= MOD_DATATRANSFER_USE_LOOP;
  }
  if (item_types & ME_POLY) {
    dtmd->flags |= MOD_DATATRANSFER_USE_POLY;
  }

  rna_Modifier_dependency_update(bmain, scene, ptr);
}

/* Add the color attributes of a domain, in the order data transfer indexes them. */
static void rna_DataTransferModifier_color_layers_add(const Mesh &mesh,
                                                      const bke::AttrDomain domain,
                                                      EnumPropertyItem **r_item,
                                                      int *r_totitem)
{
  int idx = 0;
  for (const bke::AttrType type : {bke::AttrType::ColorFloat, bke::AttrType::ColorByte}) {
    RNA_enum_item_add_separator(r_item, r_totitem);

    mesh.attributes().foreach_attribute([&](const bke::AttributeIter &iter) {
      if (iter.domain != domain || iter.data_type != type) {
        return;
      }
      EnumPropertyItem tmp_item = {0};
      tmp_item.value = idx++;
      tmp_item.identifier = tmp_item.name = iter.name.c_str();
      RNA_enum_item_add(r_item, r_totitem, &tmp_item);
    });
  }
}

static const EnumPropertyItem *rna_DataTransferModifier_layers_select_src_itemf(bContext *C,
                                                                                PointerRNA *ptr,
                                                                                PropertyRNA *prop,
                                                                                bool *r_free)
{
  DataTransferModifierData *dtmd = static_cast<DataTransferModifierData *>(ptr->data);
  EnumPropertyItem *item = nullptr, tmp_item = {0};
  int totitem = 0;

  if (!C) { /* needed for docs and i18n tools */
    return rna_enum_dt_layers_select_src_items;
  }

  /* No active here! */
  RNA_enum_items_add_value(
      &item, &totitem, rna_enum_dt_layers_select_src_items, DT_LAYERS_ALL_SRC);

  if (STREQ(RNA_property_identifier(prop), "layers_vgroup_select_src")) {
    Object *ob_src = dtmd->ob_source;

#  if 0 /* XXX Don't think we want this in modifier version... */
    if (BKE_object_pose_armature_get(ob_src)) {
      RNA_enum_items_add_value(
          &item, &totitem, rna_enum_dt_layers_select_src_items, DT_LAYERS_VGROUP_SRC_BONE_SELECT);
      RNA_enum_items_add_value(
          &item, &totitem, rna_enum_dt_layers_select_src_items, DT_LAYERS_VGROUP_SRC_BONE_DEFORM);
    }
#  endif

    if (ob_src) {
      const bDeformGroup *dg;
      int i;

      RNA_enum_item_add_separator(&item, &totitem);

      const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob_src);
      for (i = 0, dg = defbase->first(); dg; i++, dg = dg->next) {
        tmp_item.value = i;
        tmp_item.identifier = tmp_item.name = dg->name;
        RNA_enum_item_add(&item, &totitem, &tmp_item);
      }
    }
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_shapekey_select_src")) {
    /* TODO */
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_uv_select_src")) {
    Object *ob_src = dtmd->ob_source;

    if (ob_src) {
      Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
      const Object *ob_eval = DEG_get_evaluated(depsgraph, ob_src);
      if (!ob_eval) {
        RNA_enum_item_end(&item, &totitem);
        *r_free = true;
        return item;
      }
      const Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob_eval);
      if (!mesh_eval) {
        RNA_enum_item_end(&item, &totitem);
        *r_free = true;
        return item;
      }

      const VectorSet<StringRefNull> uv_map_names = mesh_eval->uv_map_names();
      const int num_data = uv_map_names.size();

      RNA_enum_item_add_separator(&item, &totitem);

      for (int i = 0; i < num_data; i++) {
        tmp_item.value = i;
        tmp_item.identifier = tmp_item.name = uv_map_names[i].c_str();
        RNA_enum_item_add(&item, &totitem, &tmp_item);
      }
    }
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_vcol_vert_select_src") ||
           STREQ(RNA_property_identifier(prop), "layers_vcol_loop_select_src"))
  {
    Object *ob_src = dtmd->ob_source;

    if (ob_src) {
      bke::AttrDomain domain = STREQ(RNA_property_identifier(prop),
                                     "layers_vcol_vert_select_src") ?
                                   bke::AttrDomain::Point :
                                   bke::AttrDomain::Corner;

      Depsgraph *depsgraph = CTX_data_ensure_evaluated_depsgraph(C);
      const Object *ob_eval = DEG_get_evaluated(depsgraph, ob_src);
      if (!ob_eval) {
        RNA_enum_item_end(&item, &totitem);
        *r_free = true;
        return item;
      }
      const Mesh *mesh_eval = BKE_object_get_evaluated_mesh(ob_eval);
      if (!mesh_eval) {
        RNA_enum_item_end(&item, &totitem);
        *r_free = true;
        return item;
      }

      rna_DataTransferModifier_color_layers_add(*mesh_eval, domain, &item, &totitem);
    }
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_DataTransferModifier_layers_select_dst_itemf(bContext *C,
                                                                                PointerRNA *ptr,
                                                                                PropertyRNA *prop,
                                                                                bool *r_free)
{
  DataTransferModifierData *dtmd = static_cast<DataTransferModifierData *>(ptr->data);
  EnumPropertyItem *item = nullptr, tmp_item = {0};
  int totitem = 0;

  if (!C) { /* needed for docs and i18n tools */
    return rna_enum_dt_layers_select_dst_items;
  }

  /* No active here! */
  RNA_enum_items_add_value(
      &item, &totitem, rna_enum_dt_layers_select_dst_items, DT_LAYERS_NAME_DST);
  RNA_enum_items_add_value(
      &item, &totitem, rna_enum_dt_layers_select_dst_items, DT_LAYERS_INDEX_DST);

  if (STREQ(RNA_property_identifier(prop), "layers_vgroup_select_dst")) {
    /* Only list destination layers if we have a single source! */
    if (dtmd->layers_select_src[DT_MULTILAYER_INDEX_MDEFORMVERT] >= 0) {
      Object *ob_dst = CTX_data_active_object(C); /* XXX Is this OK? */

      if (ob_dst && BKE_object_supports_vertex_groups(ob_dst)) {
        const bDeformGroup *dg;
        int i;

        RNA_enum_item_add_separator(&item, &totitem);

        const ListBaseT<bDeformGroup> *defbase = BKE_object_defgroup_list(ob_dst);
        for (i = 0, dg = defbase->first(); dg; i++, dg = dg->next) {
          tmp_item.value = i;
          tmp_item.identifier = tmp_item.name = dg->name;
          RNA_enum_item_add(&item, &totitem, &tmp_item);
        }
      }
    }
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_shapekey_select_dst")) {
    /* TODO */
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_uv_select_dst")) {
    /* Only list destination layers if we have a single source! */
    if (dtmd->layers_select_src[DT_MULTILAYER_INDEX_UV] >= 0) {
      Object *ob_dst = CTX_data_active_object(C); /* XXX Is this OK? */

      if (ob_dst && ob_dst->type == OB_MESH && ob_dst->data) {
        Mesh *me_dst = id_cast<Mesh *>(ob_dst->data);
        const VectorSet<StringRefNull> uv_map_names = me_dst->uv_map_names();
        const int num_data = uv_map_names.size();

        RNA_enum_item_add_separator(&item, &totitem);

        for (int i = 0; i < num_data; i++) {
          tmp_item.value = i;
          tmp_item.identifier = tmp_item.name = uv_map_names[i].c_str();
          RNA_enum_item_add(&item, &totitem, &tmp_item);
        }
      }
    }
  }
  else if (STREQ(RNA_property_identifier(prop), "layers_vcol_vert_select_dst") ||
           STREQ(RNA_property_identifier(prop), "layers_vcol_loop_select_dst"))
  {
    int multilayer_index = STREQ(RNA_property_identifier(prop), "layers_vcol_vert_select_dst") ?
                               DT_MULTILAYER_INDEX_VCOL_VERT :
                               DT_MULTILAYER_INDEX_VCOL_LOOP;

    /* Only list destination layers if we have a single source! */
    if (dtmd->layers_select_src[multilayer_index] >= 0) {
      Object *ob_dst = CTX_data_active_object(C); /* XXX Is this OK? */

      if (ob_dst && ob_dst->type == OB_MESH && ob_dst->data) {
        const Mesh *me_dst = id_cast<const Mesh *>(ob_dst->data);
        const bke::AttrDomain domain = STREQ(RNA_property_identifier(prop),
                                             "layers_vcol_vert_select_dst") ?
                                           bke::AttrDomain::Point :
                                           bke::AttrDomain::Corner;

        rna_DataTransferModifier_color_layers_add(*me_dst, domain, &item, &totitem);
      }
    }
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static const EnumPropertyItem *rna_DataTransferModifier_mix_mode_itemf(bContext *C,
                                                                       PointerRNA *ptr,
                                                                       PropertyRNA * /*prop*/,
                                                                       bool *r_free)
{
  DataTransferModifierData *dtmd = static_cast<DataTransferModifierData *>(ptr->data);
  EnumPropertyItem *item = nullptr;
  int totitem = 0;

  bool support_advanced_mixing, support_threshold;

  if (!C) { /* needed for docs and i18n tools */
    return rna_enum_dt_mix_mode_items;
  }

  RNA_enum_items_add_value(&item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_TRANSFER);

  BKE_object_data_transfer_get_dttypes_capacity(
      dtmd->data_types, &support_advanced_mixing, &support_threshold);

  if (support_threshold) {
    RNA_enum_items_add_value(
        &item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_REPLACE_ABOVE_THRESHOLD);
    RNA_enum_items_add_value(
        &item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_REPLACE_BELOW_THRESHOLD);
  }

  if (support_advanced_mixing) {
    RNA_enum_item_add_separator(&item, &totitem);
    RNA_enum_items_add_value(&item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_MIX);
    RNA_enum_items_add_value(&item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_ADD);
    RNA_enum_items_add_value(&item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_SUB);
    RNA_enum_items_add_value(&item, &totitem, rna_enum_dt_mix_mode_items, CDT_MIX_MUL);
  }

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

static void rna_CorrectiveSmoothModifier_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  CorrectiveSmoothModifierData *csmd = static_cast<CorrectiveSmoothModifierData *>(ptr->data);

  MEM_SAFE_DELETE(csmd->delta_cache.deltas);

  rna_Modifier_update(bmain, scene, ptr);
}

static void rna_CorrectiveSmoothModifier_rest_source_update(Main *bmain,
                                                            Scene *scene,
                                                            PointerRNA *ptr)
{
  CorrectiveSmoothModifierData *csmd = static_cast<CorrectiveSmoothModifierData *>(ptr->data);

  if (csmd->rest_source != MOD_CORRECTIVESMOOTH_RESTSOURCE_BIND) {
    implicit_sharing::free_shared_data(&csmd->bind_coords, &csmd->bind_coords_sharing_info);
    csmd->bind_coords_num = 0;
  }

  rna_CorrectiveSmoothModifier_update(bmain, scene, ptr);
}

static bool rna_CorrectiveSmoothModifier_is_bind_get(PointerRNA *ptr)
{
  CorrectiveSmoothModifierData *csmd = static_cast<CorrectiveSmoothModifierData *>(ptr->data);
  return (csmd->bind_coords != nullptr);
}

static bool rna_SurfaceDeformModifier_is_bound_get(PointerRNA *ptr)
{
  return ((static_cast<SurfaceDeformModifierData *>(ptr->data))->verts != nullptr);
}

static bool rna_ParticleInstanceModifier_particle_system_poll(PointerRNA *ptr,
                                                              const PointerRNA value)
{
  ParticleInstanceModifierData *psmd = static_cast<ParticleInstanceModifierData *>(ptr->data);
  ParticleSystem *psys = static_cast<ParticleSystem *>(value.data);

  if (!psmd->ob) {
    return false;
  }

  /* make sure psys is in the object */
  return BLI_findindex(&psmd->ob->particlesystem, psys) != -1;
}

static PointerRNA rna_ParticleInstanceModifier_particle_system_get(PointerRNA *ptr)
{
  ParticleInstanceModifierData *psmd = static_cast<ParticleInstanceModifierData *>(ptr->data);
  ParticleSystem *psys;

  if (!psmd->ob) {
    return {};
  }

  psys = static_cast<ParticleSystem *>(BLI_findlink(&psmd->ob->particlesystem, psmd->psys - 1));
  PointerRNA rptr = RNA_pointer_create_discrete(id_cast<ID *>(psmd->ob), RNA_ParticleSystem, psys);
  return rptr;
}

static void rna_ParticleInstanceModifier_particle_system_set(PointerRNA *ptr,
                                                             const PointerRNA value,
                                                             ReportList * /*reports*/)
{
  ParticleInstanceModifierData *psmd = static_cast<ParticleInstanceModifierData *>(ptr->data);

  if (!psmd->ob) {
    return;
  }

  psmd->psys = BLI_findindex(&psmd->ob->particlesystem, value.data) + 1;
  CLAMP_MIN(psmd->psys, 1);
}

/**
 * Special set callback that just changes the first bit of the expansion flag.
 * This way the expansion state of all the sub-panels is not changed by RNA.
 */
static void rna_Modifier_show_expanded_set(PointerRNA *ptr, bool value)
{
  ModifierData *md = static_cast<ModifierData *>(ptr->data);
  SET_FLAG_FROM_TEST(md->ui_expand_flag, value, UI_PANEL_DATA_EXPAND_ROOT);
}

/**
 * Only check the first bit of the expansion flag for the main panel's expansion,
 * maintaining compatibility with older versions where there was only one expansion
 * value.
 */
static bool rna_Modifier_show_expanded_get(PointerRNA *ptr)
{
  ModifierData *md = static_cast<ModifierData *>(ptr->data);
  return md->ui_expand_flag & UI_PANEL_DATA_EXPAND_ROOT;
}

static bool rna_NodesModifier_node_group_poll(PointerRNA * /*ptr*/, PointerRNA value)
{
  bNodeTree *ntree = static_cast<bNodeTree *>(value.data);
  if (ntree->type != NTREE_GEOMETRY) {
    return false;
  }
  if (!ntree->geometry_node_asset_traits) {
    return false;
  }
  if ((ntree->geometry_node_asset_traits->flag & GEO_NODE_ASSET_MODIFIER) == 0) {
    return false;
  }
  return true;
}

static void rna_NodesModifier_node_group_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *object = id_cast<Object *>(ptr->owner_id);
  NodesModifierData *nmd = static_cast<NodesModifierData *>(ptr->data);
  rna_Modifier_dependency_update(bmain, scene, ptr);
  MOD_nodes_update_interface(*bmain, object, nmd);
}

static StructRNA *rna_NodesModifierProperties_refine(PointerRNA *ptr)
{
  auto *nmd = ptr->data_as<NodesModifierData>();
  if (!nmd->node_group || ID_MISSING(nmd->node_group)) {
    return RNA_NodesModifierPropertiesEmpty;
  }
  if (!nmd->node_group->runtime->geometry_nodes_srna_data) {
    return RNA_NodesModifierPropertiesEmpty;
  }
  return nmd->node_group->runtime->geometry_nodes_srna_data->properties_struct;
}

static std::optional<std::string> rna_NodesModifierProperties_path(const PointerRNA *ptr)
{
  const auto *nmd = ptr->data_as<NodesModifierData>();
  return fmt::format("modifiers[\"{}\"].properties", BLI_str_escape(nmd->modifier.name));
}

static IDProperty **rna_Modifier_idprops(PointerRNA *ptr)
{
  auto *md = ptr->data_as<ModifierData>();
  return &md->system_properties;
}

static PointerRNA rna_NodesModifierProperties_get(PointerRNA *ptr)
{
  auto *nmd = ptr->data_as<NodesModifierData>();
  if (!nmd->node_group) {
    return {};
  }
  return RNA_pointer_create_with_parent(*ptr, RNA_NodesModifierProperties, nmd);
}

static nodes::eval_log::NodeTreeLog *get_nodes_modifier_log(const Object &object,
                                                            NodesModifierData &nmd)
{
  if (!nmd.runtime->eval_log) {
    return nullptr;
  }
  bke::DataBlockComputeContext data_block_context{nullptr, object.id};
  bke::GeometryNodesModifierComputeContext modifier_context{&data_block_context, nmd};
  return &nmd.runtime->eval_log->get_tree_log(modifier_context.hash());
}

static Span<nodes::NodeWarning> get_node_modifier_warnings(const Object &object,
                                                           NodesModifierData &nmd)
{
  if (auto *log = get_nodes_modifier_log(object, nmd)) {
    log->ensure_node_warnings(nmd);
    return log->all_warnings;
  }
  return {};
}

static void rna_NodesModifier_node_warnings_iterator_begin(CollectionPropertyIterator *iter,
                                                           PointerRNA *ptr)
{
  Object &object = id_cast<Object &>(*iter->parent.owner_id);
  NodesModifierData *nmd = static_cast<NodesModifierData *>(ptr->data);
  iter->internal.count.item = 0;
  iter->valid = !get_node_modifier_warnings(object, *nmd).is_empty();
}

static void rna_NodesModifier_node_warnings_iterator_next(CollectionPropertyIterator *iter)
{
  Object &object = id_cast<Object &>(*iter->parent.owner_id);
  NodesModifierData *nmd = static_cast<NodesModifierData *>(iter->parent.data);
  iter->internal.count.item++;
  iter->valid = get_node_modifier_warnings(object, *nmd).size() > iter->internal.count.item;
}

static PointerRNA rna_NodesModifier_node_warnings_iterator_get(CollectionPropertyIterator *iter)
{
  Object &object = id_cast<Object &>(*iter->parent.owner_id);
  NodesModifierData *nmd = static_cast<NodesModifierData *>(iter->parent.data);
  Span warnings = get_node_modifier_warnings(object, *nmd);
  return RNA_pointer_create_with_parent(
      iter->parent, RNA_NodesModifierWarning, (void *)&warnings[iter->internal.count.item]);
}

static int rna_NodesModifier_node_warnings_length(PointerRNA *ptr)
{
  Object &object = id_cast<Object &>(*ptr->owner_id);
  NodesModifierData *nmd = static_cast<NodesModifierData *>(ptr->data);
  return get_node_modifier_warnings(object, *nmd).size();
}

static void rna_NodesModifierWarning_message_get(PointerRNA *ptr, char *r_value)
{
  const auto *warning = static_cast<const nodes::NodeWarning *>(ptr->data);
  strcpy(r_value, warning->message.c_str());
}

static int rna_NodesModifierWarning_message_length(PointerRNA *ptr)
{
  const auto *warning = static_cast<const nodes::NodeWarning *>(ptr->data);
  return warning->message.size();
}

static int rna_NodesModifierWarning_type_get(PointerRNA *ptr)
{
  const auto *warning = static_cast<const nodes::NodeWarning *>(ptr->data);
  return int(warning->type);
}

static bool rna_NodesModifier_is_input_visible(PointerRNA nmd_ptr,
                                               ReportList *reports,
                                               const char *identifier)
{
  const Object &object = *id_cast<Object *>(nmd_ptr.owner_id);
  const NodesModifierData *nmd = nmd_ptr.data_as<NodesModifierData>();
  bNodeTree *ntree = nmd->node_group;
  if (ntree == nullptr) {
    return false;
  }

  nmd->runtime->usage_cache.ensure(object, *nmd);
  const auto &input_usages = nmd->runtime->usage_cache.inputs;

  const int index = ntree->interface_input_index_by_identifier(identifier);
  if (index != -1) {
    return input_usages[index].is_visible;
  }

  BKE_reportf(reports, RPT_ERROR, "Input '%s' not found", identifier);
  return false;
}

static bool rna_NodesModifier_is_input_used(PointerRNA nmd_ptr,
                                            ReportList *reports,
                                            const char *identifier)
{
  const Object &object = *id_cast<Object *>(nmd_ptr.owner_id);
  const NodesModifierData *nmd = nmd_ptr.data_as<NodesModifierData>();
  bNodeTree *ntree = nmd->node_group;
  if (ntree == nullptr) {
    return false;
  }

  nmd->runtime->usage_cache.ensure(object, *nmd);
  const auto &input_usages = nmd->runtime->usage_cache.inputs;

  const int index = ntree->interface_input_index_by_identifier(identifier);
  if (index != -1) {
    return input_usages[index].is_used;
  }

  BKE_reportf(reports, RPT_ERROR, "Input '%s' not found", identifier);
  return false;
}

static void rna_Lineart_start_level_set(PointerRNA *ptr, int value)
{
  GreasePencilLineartModifierData *lmd = static_cast<GreasePencilLineartModifierData *>(ptr->data);

  value = std::clamp(value, 0, 128);
  lmd->level_start = value;
  lmd->level_end = std::max(value, int(lmd->level_end));
}

static void rna_Lineart_end_level_set(PointerRNA *ptr, int value)
{
  GreasePencilLineartModifierData *lmd = static_cast<GreasePencilLineartModifierData *>(ptr->data);

  value = std::clamp(value, 0, 128);
  lmd->level_end = value;
  lmd->level_start = std::min(value, int(lmd->level_start));
}

static const NodesModifierData *find_nodes_modifier_by_bake(const Object &object,
                                                            const NodesModifierBake &bake)
{
  for (const ModifierData &md : object.modifiers) {
    if (md.type != eModifierType_Nodes) {
      continue;
    }
    const NodesModifierData *nmd = reinterpret_cast<const NodesModifierData *>(&md);
    const Span<NodesModifierBake> bakes{nmd->bakes, nmd->bakes_num};
    if (bakes.contains_ptr(&bake)) {
      return nmd;
    }
  }
  return nullptr;
}

static PointerRNA rna_NodesModifierBake_node_get(PointerRNA *ptr)
{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  const NodesModifierBake *bake = static_cast<NodesModifierBake *>(ptr->data);
  const NodesModifierData *nmd = find_nodes_modifier_by_bake(*ob, *bake);
  if (!nmd->node_group) {
    return {};
  }
  const bNodeTree *tree;
  const bNode *node = nmd->node_group->find_nested_node(bake->id, &tree);
  if (!node) {
    return {};
  }
  BLI_assert(tree != nullptr);
  return RNA_pointer_create_discrete(
      const_cast<ID *>(&tree->id), RNA_Node, const_cast<bNode *>(node));
}

void rna_NodesModifierBake_override_diff(Main *bmain, RNAPropertyOverrideDiffContext &rnadiff_ctx)
{
  /* This diffing code uses the `LIBOVERRIDE_OP_CUSTOM` liboverride operation to encode a 'packed
   * data is changed into that bake's info. */

  rna_property_override_diff_default(bmain, rnadiff_ctx);

  const bool do_create = rnadiff_ctx.liboverride != nullptr &&
                         (rnadiff_ctx.liboverride_flags & RNA_OVERRIDE_COMPARE_CREATE) != 0 &&
                         rnadiff_ctx.rna_path != nullptr;

  if (rnadiff_ctx.comparison && !do_create) {
    /* Default diffing found a difference, no need to go further. */
    return;
  }

  const NodesModifierData *nmd_a = rnadiff_ctx.prop_a->ptr->data_as<NodesModifierData>();
  const NodesModifierData *nmd_b = rnadiff_ctx.prop_b->ptr->data_as<NodesModifierData>();

  /* In standard context (same nodes in both modifiers), the bake ids and their order should
   * always match. For now, simply ignore cases where they don't. */
  if (nmd_a->bakes_num != nmd_b->bakes_num) {
    return;
  }

  for (int i : IndexRange(nmd_a->bakes_num)) {
    const NodesModifierBake *nmd_bake_a = &nmd_a->bakes[i];
    const NodesModifierBake *nmd_bake_b = &nmd_b->bakes[i];

    if (nmd_bake_a->id != nmd_bake_b->id) {
      /* Bakes for different nodes, cannot do anything else here, ignore. */
      /* NOTE: Not sure if this can actually happen? Maybe in case the user assigns a different
       * node-tree in the overridden version of the modifier, which happens to have exactly the
       * same amount of bake nodes? */
      BLI_assert_unreachable();
      continue;
    }

    if (!nmd_bake_a->packed && !nmd_bake_b->packed) {
      /* There are no packed bake data in either, so regular diffing above should be sufficient to
       * ensure valid diffing and liboverride operations results. */
      continue;
    }

    if (nmd_bake_a->packed && nmd_bake_b->packed) {
      /* Both bakes have packed data, no other solution than doing full byte-wise comparison of the
       * whole packed data. */
      /* TODO: #NodesModifierPackedBake could store a hash of its data, in case this full
       * comparison becomes a performance issue? */
      bool is_different =
          ((nmd_bake_a->packed->meta_files_num != nmd_bake_b->packed->meta_files_num) ||
           (nmd_bake_a->packed->blob_files_num != nmd_bake_b->packed->blob_files_num));
      if (!is_different) {
        for (int i : IndexRange(nmd_bake_a->packed->meta_files_num)) {
          if ((StringRefNull(nmd_bake_a->packed->meta_files[i].name) !=
               StringRefNull(nmd_bake_b->packed->meta_files[i].name)) ||
              (nmd_bake_a->packed->meta_files[i].data() !=
               nmd_bake_b->packed->meta_files[i].data()))
          {
            is_different = true;
            break;
          }
        }
      }
      if (!is_different) {
        for (int i : IndexRange(nmd_bake_a->packed->blob_files_num)) {
          if ((StringRefNull(nmd_bake_a->packed->blob_files[i].name) !=
               StringRefNull(nmd_bake_b->packed->blob_files[i].name)) ||
              (nmd_bake_a->packed->blob_files[i].data() !=
               nmd_bake_b->packed->blob_files[i].data()))
          {
            is_different = true;
            break;
          }
        }
      }
      if (!is_different) {
        continue;
      }
    }

    /* Sign doesn't make sense here, these are not orderable data. */
    rnadiff_ctx.comparison = 1;

    /* The remainder of this function was taken from rna_property_override_diff_default(). It's
     * just formatted a little differently to allow for early returns. */

    if (!do_create) {
      /* Not enough info to create an override operation, so bail out. */
      continue;
    }

    /* Create the override operation. */
    bool created = false;
    IDOverrideLibraryProperty *op = BKE_lib_override_library_property_get(
        rnadiff_ctx.liboverride, rnadiff_ctx.rna_path, &created);
    if (!op) {
      continue;
    }

    if (created || op->rna_prop_type == 0) {
      op->rna_prop_type = PROP_COLLECTION;
    }
    else {
      BLI_assert(op->rna_prop_type == PROP_COLLECTION);
    }
    IDOverrideLibraryPropertyOperation *opop = BKE_lib_override_library_property_operation_get(
        op, LIBOVERRIDE_OP_CUSTOM, nullptr, nullptr, {}, {}, i, i, true, nullptr, &created);
    if (!opop) {
      continue;
    }

    const bNodeTree *owner_ntree = nullptr;
    const bNode *node = nmd_a->node_group->find_nested_node(nmd_bake_a->id, &owner_ntree);
    owner_ntree = owner_ntree ? owner_ntree : nmd_a->node_group;

    if (node) {
      BKE_lib_override_library_property_operation_ui_info_set(
          *opop,
          node->name,
          fmt::format("{}::{}::{}",
                      owner_ntree->id.lib ? BKE_id_name(owner_ntree->id.lib->id) : "LOCAL",
                      BKE_id_name(owner_ntree->id),
                      node->name));
    }

    if (created) {
      rnadiff_ctx.report_flag |= RNA_OVERRIDE_MATCH_RESULT_CREATED;
    }
  }
}

bool rna_NodesModifierBake_override_apply(Main *bmain,
                                          RNAPropertyOverrideApplyContext &rnaapply_ctx)
{
  PointerRNA *ptr_dst = &rnaapply_ctx.ptr_dst;
  PropertyRNA *prop_dst = rnaapply_ctx.prop_dst;

#  ifndef NDEBUG
  IDOverrideLibraryPropertyOperation *opop = rnaapply_ctx.liboverride_operation;
  IDOverrideLibraryPropertyOperation *removed_opop = rnaapply_ctx.liboverride_removed_operation;

  /* `REPLACE` operation will be generated by the 'remove liboverride' feature (see
   * #override_remove_button_exec), to revert the overridden changes. */
  BLI_assert_msg((((opop->operation == LIBOVERRIDE_OP_CUSTOM) && !removed_opop) ||
                  ((opop->operation == LIBOVERRIDE_OP_REPLACE) &&
                   (removed_opop && (removed_opop->operation == LIBOVERRIDE_OP_CUSTOM)))),
                 "Unsupported RNA override operation on Nodes modifier bakes collection");
#  endif

  NodesModifierBake *nmd_bake_src = rnaapply_ctx.ptr_item_src.data_as<NodesModifierBake>();

  /* Ignore index-based default 'destination item' defined by the generic liboverride apply code
   * and stored in RNAPropertyOverrideApplyContext::ptr_item_dst, as changes in source linked
   * node-tree may have re-ordered its bakes. Instead, lookup by bake id. */
  NodesModifierData *nmd_dst = ptr_dst->data_as<NodesModifierData>();
  NodesModifierBake *nmd_bake_dst = nmd_dst->find_bake(nmd_bake_src->id);
  if (!nmd_bake_dst) {
    return false;
  }
  BLI_assert(nmd_bake_dst->id == nmd_bake_src->id);

  if (nmd_bake_dst->packed) {
    nodes_modifier_packed_bake_free(nmd_bake_dst->packed);
    nmd_bake_dst->packed = nullptr;
  }
  nodes_modifier_packed_bake_copy(*nmd_bake_dst, *nmd_bake_src);
  if (nmd_dst->runtime) {
    nmd_dst->runtime->cache->reset_cache(nmd_bake_dst->id);
  }

  if (bmain) {
    RNA_property_update_main(bmain, nullptr, ptr_dst, prop_dst);
    rna_NodesModifier_bake_update(bmain, nullptr, ptr_dst);
  }
  return true;
}

static StructRNA *rna_NodesModifierBake_data_block_typef(PointerRNA *ptr)
{
  NodesModifierDataBlock *data_block = static_cast<NodesModifierDataBlock *>(ptr->data);
  return ID_code_to_RNA_type(data_block->id_type);
}

static std::optional<std::string> rna_NodesModifierBake_path(const PointerRNA *ptr)
{
  const std::optional<AncestorPointerRNA> ancestor = RNA_struct_search_closest_ancestor_by_type(
      ptr, RNA_NodesModifier);
  if (!ancestor) {
    return std::nullopt;
  }

  const ModifierData *md = static_cast<ModifierData *>(ancestor->data);
  BLI_assert(md->type == eModifierType_Nodes);
  const NodesModifierData *nmd = reinterpret_cast<const NodesModifierData *>(md);
  const NodesModifierBake *nmd_bake = ptr->data_as<NodesModifierBake>();
  Span<NodesModifierBake> bakes = {nmd->bakes, nmd->bakes_num};
  if (!bakes.contains_ptr(nmd_bake)) {
    return std::nullopt;
  }
  const int64_t idx = nmd_bake - bakes.begin();

  return fmt::format("modifiers[\"{}\"].bakes[{}]", BLI_str_escape(md->name), idx);
}

bool rna_GreasePencilModifier_material_poll(PointerRNA *ptr, PointerRNA value)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma = reinterpret_cast<Material *>(value.owner_id);

  return BKE_object_material_index_get(ob, ma) != -1;
}

/* Write material to a generic target pointer without the final modifier struct. */
static void rna_GreasePencilModifier_material_set(PointerRNA *ptr,
                                                  PointerRNA value,
                                                  ReportList *reports,
                                                  Material **ma_target)
{
  Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  Material *ma_old = *ma_target;
  Material *ma = reinterpret_cast<Material *>(value.data);

  if (ma == nullptr || BKE_object_material_index_get(ob, ma) != -1) {
    id_us_min(&ma_old->id);
    id_us_plus_no_lib(&ma->id);
    if (!ID_IS_LINKED(&ob->id)) {
      id_lib_extern(&ma->id);
    }
    *ma_target = ma;
  }
  else {
    BKE_reportf(
        reports,
        RPT_ERROR,
        "Cannot assign material '%s', it has to be used by the Grease Pencil object already",
        ma->id.name);
  }
}

#  define RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(_type) \
    static void rna_##_type##Modifier_material_filter_set( \
        PointerRNA *ptr, PointerRNA value, ReportList *reports) \
    { \
      _type##ModifierData *tmd = static_cast<_type##ModifierData *>(ptr->data); \
      rna_GreasePencilModifier_material_set(ptr, value, reports, &tmd->influence.material); \
    }

#  define RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(_type) \
    static void rna_##_type##Modifier_vertex_group_name_set(PointerRNA *ptr, const char *value) \
    { \
      _type##ModifierData *tmd = static_cast<_type##ModifierData *>(ptr->data); \
      rna_object_vgroup_name_set(ptr, value, tmd->influence.vertex_group_name); \
    }

RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilColor);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilMirror);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilOffset);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilOpacity);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilSubdiv);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilTint);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilSmooth);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilNoise);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilThick);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilLattice);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilDash);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilMulti);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilLength);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilWeightAngle);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilArray);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilWeightProximity);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilHook);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilSimplify);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilEnvelope);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilOutline);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilShrinkwrap);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilBuild);
RNA_MOD_GREASE_PENCIL_MATERIAL_FILTER_SET(GreasePencilTexture);

RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilOffset);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilOpacity);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilTint);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilSmooth);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilNoise);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilThick);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilLattice);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilWeightAngle);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilWeightProximity);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilHook);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilArmature);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilSimplify);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilEnvelope);
RNA_MOD_GREASE_PENCIL_VERTEX_GROUP_SET(GreasePencilShrinkwrap);

static void rna_GreasePencilLineartModifier_material_set(PointerRNA *ptr,
                                                         PointerRNA value,
                                                         ReportList *reports)
{
  GreasePencilLineartModifierData *lmd = reinterpret_cast<GreasePencilLineartModifierData *>(
      ptr->data);
  Material **ma_target = &lmd->target_material;

  rna_GreasePencilModifier_material_set(ptr, value, reports, ma_target);
}

static void rna_GreasePencilOpacityModifier_opacity_factor_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  GreasePencilOpacityModifierData *omd = static_cast<GreasePencilOpacityModifierData *>(ptr->data);

  *min = 0.0f;
  *softmin = 0.0f;
  *softmax = (omd->flag & MOD_GREASE_PENCIL_OPACITY_USE_UNIFORM_OPACITY) ? 1.0f : 2.0f;
  *max = *softmax;
}

static void rna_GreasePencilOpacityModifier_opacity_factor_max_set(PointerRNA *ptr, float value)
{
  GreasePencilOpacityModifierData *omd = static_cast<GreasePencilOpacityModifierData *>(ptr->data);

  omd->color_factor = (omd->flag & MOD_GREASE_PENCIL_OPACITY_USE_UNIFORM_OPACITY) ?
                          std::min(value, 1.0f) :
                          value;
}

static const GreasePencilDashModifierData *find_grease_pencil_dash_modifier_of_segment(
    const Object &ob, const GreasePencilDashModifierSegment &dash_segment)
{
  for (const ModifierData &md : ob.modifiers) {
    if (md.type == eModifierType_GreasePencilDash) {
      const auto *dmd = reinterpret_cast<const GreasePencilDashModifierData *>(&md);
      if (dmd->segments().contains_ptr(&dash_segment)) {
        return dmd;
      }
    }
  }
  return nullptr;
}

static std::optional<std::string> rna_GreasePencilDashModifierSegment_path(const PointerRNA *ptr)

{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  const auto *dash_segment = static_cast<GreasePencilDashModifierSegment *>(ptr->data);
  const GreasePencilDashModifierData *dmd = find_grease_pencil_dash_modifier_of_segment(
      *ob, *dash_segment);
  BLI_assert(dmd != nullptr);

  char name_esc[sizeof(dmd->modifier.name) * 2];
  BLI_str_escape(name_esc, dmd->modifier.name);

  char ds_name_esc[sizeof(dash_segment->name) * 2];
  BLI_str_escape(ds_name_esc, dash_segment->name);

  return fmt::format("modifiers[\"{}\"].segments[\"{}\"]", name_esc, ds_name_esc);
}

static void rna_GreasePencilDashModifierSegment_name_set(PointerRNA *ptr, const char *value)
{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  auto *dash_segment = static_cast<GreasePencilDashModifierSegment *>(ptr->data);
  const GreasePencilDashModifierData *dmd = find_grease_pencil_dash_modifier_of_segment(
      *ob, *dash_segment);
  BLI_assert(dmd != nullptr);

  const std::string oldname = dash_segment->name;
  STRNCPY_UTF8(dash_segment->name, value);
  BLI_uniquename_cb(
      [dmd, dash_segment](const StringRef name) {
        for (const GreasePencilDashModifierSegment &ds : dmd->segments()) {
          if (&ds != dash_segment && ds.name == name) {
            return true;
          }
        }
        return false;
      },
      '.',
      dash_segment->name);

  /* Fix all the animation data and dynoverrides which may link to this. */
  char name_esc[sizeof(dmd->modifier.name) * 2];
  BLI_str_escape(name_esc, dmd->modifier.name);
  char rna_path_prefix[36 + sizeof(name_esc) + 1];
  SNPRINTF_UTF8(rna_path_prefix, "modifiers[\"%s\"].segments", name_esc);
  const std::string old_infix = RNA_path_name_to_infix(oldname);
  const std::string new_infix = RNA_path_name_to_infix(dash_segment->name);
  BKE_animdata_fix_paths(*ptr->owner_id,
                         rna_path_prefix,
                         old_infix,
                         new_infix,
                         /*verify_paths=*/true,
                         *ptr->owner_id->owner_bmain_for_write());
  bke::dynoverride::fix_rna_paths_rename(*ptr->owner_id->owner_bmain_for_write(),
                                         *ptr->owner_id,
                                         rna_path_prefix,
                                         old_infix,
                                         new_infix,
                                         0,
                                         0,
                                         /*verify_paths=*/true,
                                         /*infix_is_name=*/false);
}

static void rna_GreasePencilDashModifier_segments_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  auto *dmd = static_cast<GreasePencilDashModifierData *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           dmd->segments_array,
                           sizeof(GreasePencilDashModifierSegment),
                           dmd->segments_num,
                           false,
                           nullptr);
}

const EnumPropertyItem *grease_pencil_build_time_mode_filter(bContext * /*C*/,
                                                             PointerRNA *ptr,
                                                             PropertyRNA * /*prop*/,
                                                             bool *r_free)
{

  auto *md = static_cast<ModifierData *>(ptr->data);
  auto *mmd = reinterpret_cast<BuildGpencilModifierData *>(md);
  const bool is_concurrent = (mmd->mode == GP_BUILD_MODE_CONCURRENT);

  EnumPropertyItem *item_list = nullptr;
  int totitem = 0;

  for (const EnumPropertyItem *item = grease_pencil_build_time_mode_items;
       item->identifier != nullptr;
       item++)
  {
    if (is_concurrent && (item->value == MOD_GREASE_PENCIL_BUILD_TIMEMODE_DRAWSPEED)) {
      continue;
    }
    RNA_enum_item_add(&item_list, &totitem, item);
  }

  RNA_enum_item_end(&item_list, &totitem);
  *r_free = true;

  return item_list;
}

static const GreasePencilTimeModifierData *find_grease_pencil_time_modifier_of_segment(
    const Object &ob, const GreasePencilTimeModifierSegment &time_segment)
{
  for (const ModifierData &md : ob.modifiers) {
    if (md.type == eModifierType_GreasePencilTime) {
      const auto *tmd = reinterpret_cast<const GreasePencilTimeModifierData *>(&md);
      if (tmd->segments().contains_ptr(&time_segment)) {
        return tmd;
      }
    }
  }
  return nullptr;
}

static std::optional<std::string> rna_GreasePencilTimeModifierSegment_path(const PointerRNA *ptr)

{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  const auto *segment = static_cast<GreasePencilTimeModifierSegment *>(ptr->data);
  const GreasePencilTimeModifierData *tmd = find_grease_pencil_time_modifier_of_segment(*ob,
                                                                                        *segment);
  BLI_assert(tmd != nullptr);

  char name_esc[sizeof(tmd->modifier.name) * 2];
  BLI_str_escape(name_esc, tmd->modifier.name);

  char ds_name_esc[sizeof(segment->name) * 2];
  BLI_str_escape(ds_name_esc, segment->name);

  return fmt::format("modifiers[\"{}\"].segments[\"{}\"]", name_esc, ds_name_esc);
}

static void rna_GreasePencilTimeModifierSegment_name_set(PointerRNA *ptr, const char *value)
{
  const Object *ob = reinterpret_cast<Object *>(ptr->owner_id);
  auto *segment = static_cast<GreasePencilTimeModifierSegment *>(ptr->data);
  const GreasePencilTimeModifierData *tmd = find_grease_pencil_time_modifier_of_segment(*ob,
                                                                                        *segment);
  BLI_assert(tmd != nullptr);

  const std::string oldname = segment->name;
  STRNCPY_UTF8(segment->name, value);
  BLI_uniquename_cb(
      [tmd, segment](const StringRef name) {
        for (const GreasePencilTimeModifierSegment &ds : tmd->segments()) {
          if (&ds != segment && ds.name == name) {
            return true;
          }
        }
        return false;
      },
      '.',
      segment->name);

  /* Fix all the animation data and dynoverrides which may link to this. */
  char name_esc[sizeof(tmd->modifier.name) * 2];
  BLI_str_escape(name_esc, tmd->modifier.name);
  char rna_path_prefix[36 + sizeof(name_esc) + 1];
  SNPRINTF_UTF8(rna_path_prefix, "modifiers[\"%s\"].segments", name_esc);
  const std::string old_infix = RNA_path_name_to_infix(oldname);
  const std::string new_infix = RNA_path_name_to_infix(segment->name);
  BKE_animdata_fix_paths(*ptr->owner_id,
                         rna_path_prefix,
                         old_infix,
                         new_infix,
                         /*verify_paths=*/true,
                         *ptr->owner_id->owner_bmain_for_write());
  bke::dynoverride::fix_rna_paths_rename(*ptr->owner_id->owner_bmain_for_write(),
                                         *ptr->owner_id,
                                         rna_path_prefix,
                                         old_infix,
                                         new_infix,
                                         0,
                                         0,
                                         /*verify_paths=*/true,
                                         /*infix_is_name=*/false);
}

static void rna_GreasePencilTimeModifier_segments_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  auto *tmd = static_cast<GreasePencilTimeModifierData *>(ptr->data);
  rna_iterator_array_begin(iter,
                           ptr,
                           tmd->segments_array,
                           sizeof(GreasePencilTimeModifierSegment),
                           tmd->segments_num,
                           false,
                           nullptr);
}

static void rna_GreasePencilTimeModifier_start_frame_set(PointerRNA *ptr, int value)
{
  auto *tmd = static_cast<GreasePencilTimeModifierData *>(ptr->data);
  CLAMP(value, MINAFRAME, MAXFRAME);
  tmd->sfra = value;

  if (tmd->sfra >= tmd->efra) {
    tmd->efra = std::min(tmd->sfra, MAXFRAME);
  }
}

static void rna_GreasePencilTimeModifier_end_frame_set(PointerRNA *ptr, int value)
{
  auto *tmd = static_cast<GreasePencilTimeModifierData *>(ptr->data);
  CLAMP(value, MINAFRAME, MAXFRAME);
  tmd->efra = value;

  if (tmd->sfra >= tmd->efra) {
    tmd->sfra = std::max(tmd->efra, MINAFRAME);
  }
}

static void rna_GreasePencilOutlineModifier_outline_material_set(PointerRNA *ptr,
                                                                 PointerRNA value,
                                                                 ReportList *reports)
{
  GreasePencilOutlineModifierData *omd = static_cast<GreasePencilOutlineModifierData *>(ptr->data);
  rna_GreasePencilModifier_material_set(ptr, value, reports, &omd->outline_material);
}

static int rna_GreasePencilShrinkwrapModifier_face_cull_get(PointerRNA *ptr)
{
  const GreasePencilShrinkwrapModifierData *smd =
      static_cast<GreasePencilShrinkwrapModifierData *>(ptr->data);
  return smd->shrink_opts & MOD_SHRINKWRAP_CULL_TARGET_MASK;
}

static void rna_GreasePencilShrinkwrapModifier_face_cull_set(PointerRNA *ptr, int value)
{
  GreasePencilShrinkwrapModifierData *smd = static_cast<GreasePencilShrinkwrapModifierData *>(
      ptr->data);
  smd->shrink_opts = (smd->shrink_opts & ~MOD_SHRINKWRAP_CULL_TARGET_MASK) | value;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_modifier_panel_open_prop(rna::StructBuilder srna,
                                             const char *identifier,
                                             const int id)
{
  BLI_assert(id >= 0);
  BLI_assert(id < sizeof(ModifierData::layout_panel_open_flag) * 8);

  srna.add_bool(identifier)
      .no_deg_update()
      .sdna("modifier.layout_panel_open_flag", (int64_t(1) << id))
      .update(NC_OBJECT | ND_MODIFIER);
}

static void rna_def_property_subdivision_common(rna::StructBuilder srna)
{
  RNA_define_lib_overridable(true);

  srna.add_enum("uv_smooth")
      .sdna("uv_smooth")
      .items(rna_enum_subdivision_uv_smooth_items)
      .label("UV Smooth")
      .description("Controls how smoothing is applied to UVs")
      .update("rna_Modifier_update");

  srna.add_int("quality", PROP_UNSIGNED)
      .sdna("quality")
      .range(1, 10)
      .soft_range(1, 6)
      .label("Quality")
      .description("Accuracy of vertex positions, lower value is faster but less precise")
      .update("rna_Modifier_update");

  srna.add_enum("boundary_smooth")
      .sdna("boundary_smooth")
      .items(rna_enum_subdivision_boundary_smooth_items)
      .label("Boundary Smooth")
      .description("Controls how open boundaries are smoothed")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_subsurf(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_subdivision_type_items[] = {
      {SUBSURF_TYPE_CATMULL_CLARK,
       "CATMULL_CLARK",
       0,
       "Catmull-Clark",
       "Create a smooth curved surface using the Catmull-Clark subdivision scheme"},
      {SUBSURF_TYPE_SIMPLE, "SIMPLE", 0, "Simple", "Subdivide faces without changing shape"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_adaptive_space_items[] = {
      {SUBSURF_ADAPTIVE_SPACE_PIXEL,
       "PIXEL",
       0,
       "Pixel",
       "Subdivide polygons to reach a specified pixel size on screen"},
      {SUBSURF_ADAPTIVE_SPACE_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Subdivide to reach a specified edge length in object space. This is required to use "
       "adaptive subdivision for instanced meshes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SubsurfModifier", "Modifier");
  srna.label("Subdivision Surface Modifier")
      .description("Subdivision surface modifier")
      .sdna("SubsurfModifierData")
      .icon(ICON_MOD_SUBSURF);

  rna_def_property_subdivision_common(srna);

  RNA_define_lib_overridable(true);

  srna.add_enum("subdivision_type")
      .sdna("subdivType")
      .items(prop_subdivision_type_items)
      .label("Subdivision Type")
      .description("Select type of subdivision algorithm")
      .update("rna_Modifier_update");

  /* see CCGSUBSURF_LEVEL_MAX for max limit */
  srna.add_int("levels", PROP_UNSIGNED)
      .sdna("levels")
      .range(0, 11)
      .soft_range(0, 6)
      .label("Levels")
      .description("Number of subdivisions to perform in the 3D viewport")
      .update("rna_Modifier_update");

  srna.add_int("render_levels", PROP_UNSIGNED)
      .sdna("renderLevels")
      .range(0, 11)
      .soft_range(0, 6)
      .label("Render Levels")
      .description("Number of subdivisions to perform when rendering");

  srna.add_bool("show_only_control_edges")
      .sdna("flags", eSubsurfModifierFlag_ControlEdges)
      .label("Optimal Display")
      .description("Skip displaying interior subdivided edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_creases")
      .sdna("flags", eSubsurfModifierFlag_UseCrease)
      .label("Use Creases")
      .description("Use mesh crease information to sharpen edges or corners")
      .update("rna_Modifier_update");

  srna.add_bool("use_custom_normals")
      .sdna("flags", eSubsurfModifierFlag_UseCustomNormals)
      .label("Use Custom Normals")
      .description("Interpolates existing custom normals to resulting mesh")
      .update("rna_Modifier_update");

  srna.add_bool("use_limit_surface")
      .sdna_negative("flags", eSubsurfModifierFlag_UseRecursiveSubdivision)
      .label("Use Limit Surface")
      .description(
          "Place vertices at the surface that would be produced with infinite "
          "levels of subdivision (smoothest possible shape)")
      .update("rna_Modifier_update");

  srna.add_bool("use_adaptive_subdivision")
      .sdna("flags", eSubsurfModifierFlag_UseAdaptiveSubdivision)
      .label("Use Adaptive Subdivision")
      .description("Adaptively subdivide mesh based on camera distance")
      .update("rna_Modifier_update");

  srna.add_enum("adaptive_space")
      .items(prop_adaptive_space_items)
      .label("Adaptive Space")
      .description("How to adaptively subdivide the mesh")
      .update("rna_Modifier_update");

  srna.add_float("adaptive_pixel_size", PROP_PIXEL)
      .label("Pixel Size")
      .description("Target polygon pixel size for adaptive subdivision")
      .range(0.1f, 1000.0f)
      .soft_range(0.5f, 1000.0f)
      .update("rna_Modifier_update");

  srna.add_float("adaptive_object_edge_length", PROP_DISTANCE)
      .label("Edge Length")
      .description("Target object space edge length for adaptive subdivision")
      .range(0.0001f, 1000.0f)
      .soft_range(0.001f, 1000.0f)
      .update("rna_Modifier_update");

  rna_def_modifier_panel_open_prop(srna, "open_adaptive_subdivision_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_advanced_panel", 1);

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_generic_map_info(rna::StructBuilder srna)
{
  static const EnumPropertyItem prop_texture_coordinates_items[] = {
      {MOD_DISP_MAP_LOCAL,
       "LOCAL",
       0,
       "Local",
       "Use the local coordinate system for the texture coordinates"},
      {MOD_DISP_MAP_GLOBAL,
       "GLOBAL",
       0,
       "Global",
       "Use the global coordinate system for the texture coordinates"},
      {MOD_DISP_MAP_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use the linked object's local coordinate system for the texture coordinates"},
      {MOD_DISP_MAP_UV, "UV", 0, "UV", "Use UV coordinates for the texture coordinates"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_define_lib_overridable(true);

  srna.add_pointer("texture").label("Texture").editable().update("rna_Modifier_dependency_update");

  srna.add_enum("texture_coords")
      .sdna("texmapping")
      .items(prop_texture_coordinates_items)
      .label("Texture Coordinates")
      .update("rna_Modifier_dependency_update");

  srna.add_string("uv_layer")
      .sdna("uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, "rna_MappingInfoModifier_uvlayer_name_set")
      .update("rna_Modifier_update");

  srna.add_pointer("texture_coords_object")
      .sdna("map_object")
      .label("Texture Coordinate Object")
      .description("Object to set the texture coordinates")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("texture_coords_bone")
      .sdna("map_bone")
      .label("Texture Coordinate Bone")
      .description("Bone to set the texture coordinates")
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_warp(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WarpModifier", "Modifier");
  srna.label("Warp Modifier")
      .description("Warp modifier")
      .sdna("WarpModifierData")
      .icon(ICON_MOD_WARP);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object_from")
      .sdna("object_from")
      .label("Object From")
      .description("Object to transform from")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("bone_from")
      .sdna("bone_from")
      .label("Bone From")
      .description("Bone to transform from")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("object_to")
      .sdna("object_to")
      .label("Object To")
      .description("Object to transform to")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("bone_to")
      .sdna("bone_to")
      .label("Bone To")
      .description("Bone defining offset")
      .update("rna_Modifier_dependency_update");

  srna.add_float("strength")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .precision(2)
      .label("Strength")
      .update("rna_Modifier_update");

  srna.add_enum("falloff_type")
      .items(modifier_warp_falloff_items)
      .label("Falloff Type")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Modifier_update");

  srna.add_float("falloff_radius", PROP_DISTANCE)
      .label("Radius")
      .description("Radius to apply")
      .update("rna_Modifier_update");

  srna.add_pointer("falloff_curve")
      .sdna("curfalloff")
      .label("Falloff Curve")
      .description("Custom falloff curve")
      .update("rna_Modifier_update");

  srna.add_bool("use_volume_preserve")
      .sdna("flag", MOD_WARP_VOLUME_PRESERVE)
      .label("Preserve Volume")
      .description("Preserve volume when rotations are used")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for modulating the deform")
      .funcs(nullptr, nullptr, "rna_WarpModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_WARP_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  rna_def_modifier_generic_map_info(srna);
}

static void rna_def_modifier_multires(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MultiresModifier", "Modifier");
  srna.label("Multires Modifier")
      .description("Multiresolution mesh modifier")
      .sdna("MultiresModifierData")
      .icon(ICON_MOD_MULTIRES);

  RNA_define_lib_overridable(true);

  rna_def_property_subdivision_common(srna);

  srna.add_int("levels", PROP_UNSIGNED)
      .sdna("lvl")
      .label("Levels")
      .description("Number of subdivisions to use in the viewport")
      .funcs(nullptr, nullptr, "rna_MultiresModifier_level_range")
      .update("rna_Modifier_update");

  srna.add_int("sculpt_levels", PROP_UNSIGNED)
      .sdna("sculptlvl")
      .label("Sculpt Levels")
      .description("Number of subdivisions to use in sculpt mode")
      .funcs(nullptr, nullptr, "rna_MultiresModifier_level_range")
      .update("rna_Modifier_update");

  srna.add_int("render_levels", PROP_UNSIGNED)
      .sdna("renderlvl")
      .label("Render Levels")
      .description("The subdivision level visible at render time")
      .funcs(nullptr, nullptr, "rna_MultiresModifier_level_range");

  srna.add_int("total_levels", PROP_UNSIGNED)
      .sdna("totlvl")
      .editable(false)
      .label("Total Levels")
      .description("Number of subdivisions for which displacements are stored");

  srna.add_bool("is_external")
      .editable(false)
      .funcs("rna_MultiresModifier_external_get")
      .label("External")
      .description("Store multires displacements outside the .blend file, to save memory");

  srna.add_string("filepath", PROP_FILEPATH)
      .funcs("rna_MultiresModifier_filepath_get",
             "rna_MultiresModifier_filepath_length",
             "rna_MultiresModifier_filepath_set")
      .label("File Path")
      .description("Path to external displacements file")
      .path_supports_blend_relative()
      .update("rna_Modifier_update");

  srna.add_bool("show_only_control_edges")
      .sdna("flags", eMultiresModifierFlag_ControlEdges)
      .label("Optimal Display")
      .description("Skip drawing/rendering of interior subdivided edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_creases")
      .sdna("flags", eMultiresModifierFlag_UseCrease)
      .label("Use Creases")
      .description("Use mesh crease information to sharpen edges or corners")
      .update("rna_Modifier_update");

  srna.add_bool("use_custom_normals")
      .sdna("flags", eMultiresModifierFlag_UseCustomNormals)
      .label("Use Custom Normals")
      .description("Interpolates existing custom normals to resulting mesh")
      .update("rna_Modifier_update");

  srna.add_bool("use_sculpt_base_mesh")
      .sdna("flags", eMultiresModifierFlag_UseSculptBaseMesh)
      .label("Sculpt Base Mesh")
      .description(
          "Make Sculpt Mode tools deform the base mesh while previewing the "
          "displacement of higher subdivision levels")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_lattice(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LatticeModifier", "Modifier");
  srna.label("Lattice Modifier")
      .description("Lattice deformation modifier")
      .sdna("LatticeModifierData")
      .icon(ICON_MOD_LATTICE);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Lattice object to deform with")
      .funcs(nullptr, "rna_LatticeModifier_object_set", nullptr, "rna_Lattice_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_LatticeModifier_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_LATTICE_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_float("strength")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0, 1)
      .precision(2)
      .label("Strength")
      .description("Strength of modifier effect")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_curve(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_deform_axis_items[] = {
      {MOD_CURVE_POSX, "POS_X", 0, "X", ""},
      {MOD_CURVE_POSY, "POS_Y", 0, "Y", ""},
      {MOD_CURVE_POSZ, "POS_Z", 0, "Z", ""},
      {MOD_CURVE_NEGX, "NEG_X", 0, "-X", ""},
      {MOD_CURVE_NEGY, "NEG_Y", 0, "-Y", ""},
      {MOD_CURVE_NEGZ, "NEG_Z", 0, "-Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CurveModifier", "Modifier");
  srna.label("Curve Modifier")
      .description("Curve deformation modifier")
      .sdna("CurveModifierData")
      .icon(ICON_MOD_CURVE);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Curve object to deform with")
      .funcs(nullptr, "rna_CurveModifier_object_set", nullptr, "rna_Curve_object_poll")
      .editable()
      .id_self_check()
      .update("rna_CurveModifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_CurveModifier_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_CURVE_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_enum("deform_axis")
      .sdna("defaxis")
      .items(prop_deform_axis_items)
      .label("Deform Axis")
      .description("The axis that the curve deforms along")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_build(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BuildModifier", "Modifier");
  srna.label("Build Modifier")
      .description("Build effect modifier")
      .sdna("BuildModifierData")
      .icon(ICON_MOD_BUILD);

  RNA_define_lib_overridable(true);

  srna.add_float("frame_start", PROP_TIME)
      .sdna("start")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Start Frame")
      .description("Start frame of the effect")
      .update("rna_Modifier_update");

  srna.add_float("frame_duration", PROP_TIME)
      .sdna("length")
      .range(1, MAXFRAMEF)
      .label("Length")
      .description("Total time the build effect requires")
      .update("rna_Modifier_update");

  srna.add_bool("use_reverse")
      .sdna("flag", MOD_BUILD_FLAG_REVERSE)
      .label("Reversed")
      .description("Deconstruct the mesh instead of building it")
      .update("rna_Modifier_update");

  srna.add_bool("use_random_order")
      .sdna("flag", MOD_BUILD_FLAG_RANDOMIZE)
      .label("Randomize")
      .description("Randomize the faces or edges during build")
      .update("rna_Modifier_update");

  srna.add_int("seed")
      .range(1, MAXFRAMEF)
      .label("Seed")
      .description("Seed for random if used")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_mirror(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MirrorModifier", "Modifier");
  srna.label("Mirror Modifier")
      .description("Mirroring modifier")
      .sdna("MirrorModifierData")
      .icon(ICON_MOD_MIRROR);

  RNA_define_lib_overridable(true);

  srna.add_bool_array("use_axis", 3)
      .sdna_bitset("flag", MOD_MIR_AXIS_X)
      .label("Mirror Axis")
      .description("Enable axis mirror")
      .update("rna_Modifier_update");

  srna.add_bool_array("use_bisect_axis", 3)
      .sdna_bitset("flag", MOD_MIR_BISECT_AXIS_X)
      .label("Bisect Axis")
      .description("Cuts the mesh across the mirror plane")
      .update("rna_Modifier_update");

  srna.add_bool_array("use_bisect_flip_axis", 3)
      .sdna_bitset("flag", MOD_MIR_BISECT_FLIP_AXIS_X)
      .label("Bisect Flip Axis")
      .description("Flips the direction of the slice")
      .update("rna_Modifier_update");

  srna.add_bool("use_clip")
      .sdna("flag", MOD_MIR_CLIPPING)
      .label("Clip")
      .description("Prevent vertices from going through the mirror during transform")
      .update("rna_Modifier_update");

  srna.add_bool("use_mirror_vertex_groups")
      .sdna("flag", MOD_MIR_VGROUP)
      .label("Mirror Vertex Groups")
      .description("Mirror vertex groups (e.g. .R->.L)")
      .update("rna_Modifier_update");

  srna.add_bool("use_mirror_merge")
      .sdna_negative("flag", MOD_MIR_NO_MERGE)
      .label("Merge Vertices")
      .description("Merge vertices within the merge threshold")
      .update("rna_Modifier_update");

  srna.add_bool("use_mirror_u")
      .sdna("flag", MOD_MIR_MIRROR_U)
      .label("Mirror U")
      .description("Mirror the U texture coordinate around the flip offset point")
      .update("rna_Modifier_update");

  srna.add_bool("use_mirror_v")
      .sdna("flag", MOD_MIR_MIRROR_V)
      .label("Mirror V")
      .description("Mirror the V texture coordinate around the flip offset point")
      .update("rna_Modifier_update");

  srna.add_bool("use_mirror_udim")
      .sdna("flag", MOD_MIR_MIRROR_UDIM)
      .label("Mirror UDIM")
      .description("Mirror the texture coordinate around each tile center")
      .update("rna_Modifier_update");

  srna.add_float("mirror_offset_u", PROP_FACTOR)
      .sdna("uv_offset[0]")
      .range(-1, 1)
      .step(2)
      .precision(4)
      .label("Flip U Offset")
      .description("Amount to offset mirrored UVs flipping point from the 0.5 on the U axis")
      .update("rna_Modifier_update");

  srna.add_float("mirror_offset_v", PROP_FACTOR)
      .sdna("uv_offset[1]")
      .range(-1, 1)
      .step(2)
      .precision(4)
      .label("Flip V Offset")
      .description("Amount to offset mirrored UVs flipping point from the 0.5 point on the V axis")
      .update("rna_Modifier_update");

  srna.add_float("offset_u", PROP_FACTOR)
      .sdna("uv_offset_copy[0]")
      .range(-10000.0f, 10000.0f)
      .soft_range(-1, 1)
      .step(2)
      .precision(4)
      .label("U Offset")
      .description("Mirrored UV offset on the U axis")
      .update("rna_Modifier_update");

  srna.add_float("offset_v", PROP_FACTOR)
      .sdna("uv_offset_copy[1]")
      .range(-10000.0f, 10000.0f)
      .soft_range(-1, 1)
      .step(2)
      .precision(4)
      .label("V Offset")
      .description("Mirrored UV offset on the V axis")
      .update("rna_Modifier_update");

  srna.add_float("merge_threshold", PROP_DISTANCE)
      .sdna("tolerance")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .step(0.01)
      .precision(6)
      .label("Merge Distance")
      .description("Distance within which mirrored vertices are merged")
      .update("rna_Modifier_update");

  srna.add_float("bisect_threshold", PROP_DISTANCE)
      .sdna("bisect_threshold")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .step(0.01)
      .precision(6)
      .label("Bisect Distance")
      .description("Distance from the bisect plane within which vertices are removed")
      .update("rna_Modifier_update");

  srna.add_pointer("mirror_object")
      .sdna("mirror_ob")
      .label("Mirror Object")
      .description("Object to use as mirror")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_decimate(BlenderRNA *brna)
{
  static const EnumPropertyItem modifier_decim_mode_items[] = {
      {MOD_DECIM_MODE_COLLAPSE, "COLLAPSE", 0, "Collapse", "Use edge collapsing"},
      {MOD_DECIM_MODE_UNSUBDIV, "UNSUBDIV", 0, "Un-Subdivide", "Use un-subdivide face reduction"},
      {MOD_DECIM_MODE_DISSOLVE,
       "DISSOLVE",
       0,
       "Planar",
       "Dissolve geometry to form planar polygons"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* NOTE: keep in sync with operator `MESH_OT_decimate`. */

  rna::StructBuilder srna = rna::add_struct(brna, "DecimateModifier", "Modifier");
  srna.label("Decimate Modifier")
      .description("Decimation modifier")
      .sdna("DecimateModifierData")
      .icon(ICON_MOD_DECIM);

  RNA_define_lib_overridable(true);

  srna.add_enum("decimate_type")
      .sdna("mode")
      .items(modifier_decim_mode_items)
      .label("Mode")
      .translation_context(BLT_I18NCONTEXT_ID_MESH)
      .update("rna_Modifier_update");

  /* (mode == MOD_DECIM_MODE_COLLAPSE) */
  srna.add_float("ratio", PROP_FACTOR)
      .sdna("percent")
      .range(0, 1)
      .step(1)
      .precision(4)
      .label("Ratio")
      .description("Ratio of triangles to reduce to (collapse only)")
      .update("rna_Modifier_update");

  /* (mode == MOD_DECIM_MODE_UNSUBDIV) */
  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("iter")
      .range(0, SHRT_MAX)
      .soft_range(0, 100)
      .label("Iterations")
      .description("Number of times reduce the geometry (unsubdivide only)")
      .update("rna_Modifier_update");

  /* (mode == MOD_DECIM_MODE_DISSOLVE) */
  srna.add_float("angle_limit", PROP_ANGLE)
      .sdna("angle")
      .range(0, DEG2RAD(180))
      .precision(4)
      .label("Angle Limit")
      .description("Only dissolve angles below this (planar only)")
      .update("rna_Modifier_update");

  /* (mode == MOD_DECIM_MODE_COLLAPSE) */
  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name (collapse only)")
      .funcs(nullptr, nullptr, "rna_DecimateModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_DECIM_FLAG_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence (collapse only)")
      .update("rna_Modifier_update");

  srna.add_bool("use_collapse_triangulate")
      .sdna("flag", MOD_DECIM_FLAG_TRIANGULATE)
      .label("Triangulate")
      .description("Keep triangulated faces resulting from decimation (collapse only)")
      .update("rna_Modifier_update");

  srna.add_bool("use_symmetry")
      .sdna("flag", MOD_DECIM_FLAG_SYMMETRY)
      .label("Symmetry")
      .description("Maintain symmetry on an axis")
      .update("rna_Modifier_update");

  srna.add_enum("symmetry_axis")
      .sdna("symmetry_axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Axis of symmetry")
      .update("rna_Modifier_update");

  srna.add_float("vertex_group_factor", PROP_FACTOR)
      .sdna("defgrp_factor")
      .range(0, 1000)
      .soft_range(0, 10)
      .step(1)
      .precision(4)
      .label("Factor")
      .description("Vertex group strength")
      .update("rna_Modifier_update");
  /* end collapse-only option */

  /* (mode == MOD_DECIM_MODE_DISSOLVE) */
  srna.add_bool("use_dissolve_boundaries")
      .sdna("flag", MOD_DECIM_FLAG_ALL_BOUNDARY_VERTS)
      .label("All Boundaries")
      .description("Dissolve all vertices in between face boundaries (planar only)")
      .update("rna_Modifier_update");

  srna.add_enum_flag("delimit") /* important to run before default set */
      .items(rna_enum_mesh_delimit_mode_items)
      .label("Delimit")
      .description("Limit merging geometry")
      .update("rna_Modifier_update");

  /* end dissolve-only option */

  /* all modes use this */
  srna.add_int("face_count")
      .editable(false)
      .label("Face Count")
      .description("The current number of faces in the decimated mesh");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_wave(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WaveModifier", "Modifier");
  srna.label("Wave Modifier")
      .description("Wave effect modifier")
      .sdna("WaveModifierData")
      .icon(ICON_MOD_WAVE);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", MOD_WAVE_X)
      .label("X")
      .description("X axis motion")
      .update("rna_Modifier_update");

  srna.add_bool("use_y")
      .sdna("flag", MOD_WAVE_Y)
      .label("Y")
      .description("Y axis motion")
      .update("rna_Modifier_update");

  srna.add_bool("use_cyclic")
      .sdna("flag", MOD_WAVE_CYCL)
      .label("Cyclic")
      .description("Cyclic wave effect")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal")
      .sdna("flag", MOD_WAVE_NORM)
      .label("Normals")
      .description("Displace along normals")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal_x")
      .sdna("flag", MOD_WAVE_NORM_X)
      .label("X Normal")
      .description("Enable displacement along the X normal")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal_y")
      .sdna("flag", MOD_WAVE_NORM_Y)
      .label("Y Normal")
      .description("Enable displacement along the Y normal")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal_z")
      .sdna("flag", MOD_WAVE_NORM_Z)
      .label("Z Normal")
      .description("Enable displacement along the Z normal")
      .update("rna_Modifier_update");

  srna.add_float("time_offset", PROP_TIME)
      .sdna("timeoffs")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Time Offset")
      .description(
          "Either the starting frame (for positive speed) or ending frame (for negative speed)")
      .update("rna_Modifier_update");

  srna.add_float("lifetime", PROP_TIME)
      .sdna("lifetime")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Lifetime")
      .description("Lifetime of the wave in frames, zero means infinite")
      .update("rna_Modifier_update");

  srna.add_float("damping_time", PROP_TIME)
      .sdna("damp")
      .range(MINAFRAMEF, MAXFRAMEF)
      .label("Damping Time")
      .description("Number of frames in which the wave damps out after it dies")
      .update("rna_Modifier_update");

  srna.add_float("falloff_radius", PROP_DISTANCE)
      .sdna("falloff")
      .range(0, FLT_MAX)
      .soft_range(0, 100)
      .step(100)
      .precision(2)
      .label("Falloff Radius")
      .description("Distance after which it fades out")
      .update("rna_Modifier_update");

  srna.add_float("start_position_x", PROP_DISTANCE)
      .sdna("startx")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .step(100)
      .precision(2)
      .label("Start Position X")
      .description("X coordinate of the start position")
      .update("rna_Modifier_update");

  srna.add_float("start_position_y", PROP_DISTANCE)
      .sdna("starty")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .step(100)
      .precision(2)
      .label("Start Position Y")
      .description("Y coordinate of the start position")
      .update("rna_Modifier_update");

  srna.add_pointer("start_position_object")
      .sdna("objectcenter")
      .label("Start Position Object")
      .description("Object which defines the wave center")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for modulating the wave")
      .funcs(nullptr, nullptr, "rna_WaveModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_WAVE_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_float("speed")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1, 1)
      .precision(2)
      .label("Speed")
      .description("Speed of the wave, towards the starting point when negative")
      .update("rna_Modifier_update");

  srna.add_float("height", PROP_DISTANCE)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-2, 2)
      .precision(2)
      .label("Height")
      .description("Height of the wave")
      .update("rna_Modifier_update");

  srna.add_float("width", PROP_DISTANCE)
      .range(0, FLT_MAX)
      .soft_range(0, 5)
      .precision(2)
      .label("Width")
      .description("Distance between the waves")
      .update("rna_Modifier_update");

  srna.add_float("narrowness", PROP_DISTANCE)
      .sdna("narrow")
      .range(0, FLT_MAX)
      .soft_range(0, 10)
      .precision(2)
      .label("Narrowness")
      .description(
          "Distance between the top and the base of a wave, the higher the value, "
          "the more narrow the wave")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  rna_def_modifier_generic_map_info(srna);
}

static void rna_def_modifier_armature(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ArmatureModifier", "Modifier");
  srna.label("Armature Modifier")
      .description("Armature deformation modifier")
      .sdna("ArmatureModifierData")
      .icon(ICON_MOD_ARMATURE);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Armature object to deform with")
      .funcs(nullptr, "rna_ArmatureModifier_object_set", nullptr, "rna_Armature_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_bone_envelopes")
      .sdna("deformflag", ARM_DEF_ENVELOPE)
      .animatable(false)
      .label("Use Bone Envelopes")
      .description("Bind Bone envelopes to armature modifier")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_vertex_groups")
      .sdna("deformflag", ARM_DEF_VGROUP)
      .animatable(false)
      .label("Use Vertex Groups")
      .description("Bind vertex groups to armature modifier")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_deform_preserve_volume")
      .sdna("deformflag", ARM_DEF_QUATERNION)
      .label("Preserve Volume")
      .description("Deform rotation interpolation with quaternions")
      .update("rna_Modifier_update");

  srna.add_bool("use_multi_modifier")
      .sdna("multi")
      .label("Multi Modifier")
      .description("Use same input as previous modifier, and mix results using overall vgroup")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_ArmatureModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("deformflag", ARM_DEF_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_hook(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "HookModifier", "Modifier");
  srna.label("Hook Modifier")
      .description("Hook modifier to modify the location of vertices")
      .sdna("HookModifierData")
      .icon(ICON_HOOK);

  RNA_define_lib_overridable(true);

  srna.add_float("strength", PROP_FACTOR)
      .sdna("force")
      .range(0, 1)
      .label("Strength")
      .description("Relative force of the hook")
      .update("rna_Modifier_update");

  srna.add_enum("falloff_type")
      .items(modifier_warp_falloff_items) /* share the enum */
      .label("Falloff Type")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Modifier_update");

  srna.add_float("falloff_radius", PROP_DISTANCE)
      .sdna("falloff")
      .range(0, FLT_MAX)
      .soft_range(0, 100)
      .step(100)
      .precision(2)
      .label("Radius")
      .description("If not zero, the distance from the hook where influence ends")
      .update("rna_Modifier_update");

  srna.add_pointer("falloff_curve")
      .sdna("curfalloff")
      .label("Falloff Curve")
      .description("Custom falloff curve")
      .update("rna_Modifier_update");

  srna.add_float_array("center", 3, PROP_TRANSLATION)
      .sdna("cent")
      .label("Hook Center")
      .description("Center of the hook, used for falloff and display")
      .update("rna_Modifier_update");

  srna.add_float_array("matrix_inverse", {4, 4}, PROP_MATRIX)
      .sdna("parentinv")
      .label("Matrix")
      .description("Reverse the transformation between this object and its target")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Modifier_update");

  srna.add_pointer("object")
      .label("Object")
      .description("Parent Object for hook, also recalculates and clears offset")
      .editable()
      .id_self_check()
      .override_funcs(nullptr, nullptr, "rna_HookModifier_object_override_apply")
      .funcs(nullptr, "rna_HookModifier_object_set")
      .update("rna_Modifier_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .description(
          "Name of Parent Bone for hook (if applicable), also recalculates and clears offset")
      .funcs(nullptr, nullptr, "rna_HookModifier_subtarget_set")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_falloff_uniform")
      .sdna("flag", MOD_HOOK_UNIFORM_SPACE)
      .label("Uniform Falloff")
      .description("Compensate for non-uniform object scale")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_HookModifier_name_set")
      .update("rna_Modifier_update");

  srna.add_int_array("vertex_indices", RNA_MAX_ARRAY_LENGTH, PROP_UNSIGNED)
      .editable(false)
      .dynamic("rna_HookModifier_vertex_indices_get_length")
      .funcs("rna_HookModifier_vertex_indices_get")
      .label("Vertex Indices")
      .description(
          "Indices of vertices bound to the modifier. For Bézier curves, "
          "handles count as additional vertices.");

  rna::FunctionBuilder func = srna.add_function("vertex_indices_set",
                                                "rna_HookModifier_vertex_indices_set");
  func.description("Validates and assigns the array of vertex indices bound to the modifier")
      .use_reports();
  func.add_int_array("indices", RNA_MAX_ARRAY_LENGTH)
      .label("")
      .description("Vertex Indices")
      .range(INT_MIN, INT_MAX)
      .soft_range(0, INT_MAX)
      .dynamic()
      .required();

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_HOOK_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_softbody(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SoftBodyModifier", "Modifier");
  srna.label("Soft Body Modifier")
      .description("Soft body simulation modifier")
      .sdna("SoftbodyModifierData")
      .icon(ICON_MOD_SOFT);

  srna.add_pointer("settings")
      .never_null()
      .struct_type("SoftBodySettings")
      .funcs("rna_SoftBodyModifier_settings_get")
      .label("Soft Body Settings");

  srna.add_pointer("point_cache")
      .never_null()
      .struct_type("PointCache")
      .funcs("rna_SoftBodyModifier_point_cache_get")
      .label("Soft Body Point Cache");
}

static void rna_def_modifier_boolean(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_operand_items[] = {
      {eBooleanModifierFlag_Object,
       "OBJECT",
       0,
       "Object",
       "Use a mesh object as the operand for the Boolean operation"},
      {eBooleanModifierFlag_Collection,
       "COLLECTION",
       0,
       "Collection",
       "Use a collection of mesh objects as the operand for the Boolean operation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_operation_items[] = {
      {eBooleanModifierOp_Intersect,
       "INTERSECT",
       0,
       "Intersect",
       "Keep the part of the mesh that is common between all operands"},
      {eBooleanModifierOp_Union, "UNION", 0, "Union", "Combine meshes in an additive way"},
      {eBooleanModifierOp_Difference,
       "DIFFERENCE",
       0,
       "Difference",
       "Combine meshes in a subtractive way"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_solver_items[] = {
      {eBooleanModifierSolver_Float,
       "FLOAT",
       0,
       "Float",
       "Simple solver with good performance, without support for overlapping geometry"},
      {eBooleanModifierSolver_Mesh_Arr,
       "EXACT",
       0,
       "Exact",
       "Slower solver with the best results for coplanar faces"},
      {eBooleanModifierSolver_Manifold,
       "MANIFOLD",
       0,
       "Manifold",
       "Fastest solver that works only on manifold meshes but gives better results"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem material_mode_items[] = {
      {eBooleanModifierMaterialMode_Index,
       "INDEX",
       0,
       "Index Based",
       "Set the material on new faces based on the order of the material slot lists. If a "
       "material does not exist on the modifier object, the face will use the same material slot "
       "or the first if the object does not have enough slots."},
      {eBooleanModifierMaterialMode_Transfer,
       "TRANSFER",
       0,
       "Transfer",
       "Transfer materials from non-empty slots to the result mesh, adding new materials as "
       "necessary. For empty slots, fall back to using the same material index as the operand "
       "mesh."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BooleanModifier", "Modifier");
  srna.label("Boolean Modifier")
      .description("Boolean operations modifier")
      .sdna("BooleanModifierData")
      .icon(ICON_MOD_BOOLEAN);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Mesh object to use for Boolean operation")
      .funcs(nullptr, "rna_BooleanModifier_object_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("collection")
      .sdna("collection")
      .struct_type("Collection")
      .editable()
      .id_refcount()
      .label("Collection")
      .description("Use mesh objects in this collection for Boolean operation")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("operation")
      .items(prop_operation_items)
      .default_value(eBooleanModifierOp_Difference)
      .label("Operation")
      .update("rna_Modifier_update");

  srna.add_enum("operand_type")
      .sdna_bitflag("flag")
      .items(prop_operand_items)
      .label("Operand Type")
      .update("rna_Modifier_update");

  srna.add_float("double_threshold", PROP_DISTANCE)
      .sdna("double_threshold")
      .range(0, 1.0f)
      .step(1.0)
      .precision(6)
      .scale_type(PROP_SCALE_LOG)
      .label("Overlap Threshold")
      .description("Threshold for checking overlapping geometry")
      .update("rna_Modifier_update");

  srna.add_enum("solver")
      .items(prop_solver_items)
      .default_value(eBooleanModifierSolver_Mesh_Arr)
      .label("Solver")
      .description("Method for calculating booleans")
      .update("rna_Modifier_update");

  srna.add_bool("use_self")
      .sdna("flag", eBooleanModifierFlag_Self)
      .label("Self Intersection")
      .description("Allow self-intersection in operands")
      .update("rna_Modifier_update");

  srna.add_bool("use_hole_tolerant")
      .sdna("flag", eBooleanModifierFlag_HoleTolerant)
      .label("Hole Tolerant")
      .description("Better results when there are holes (slower)")
      .update("rna_Modifier_update");

  srna.add_enum("material_mode")
      .items(material_mode_items)
      .default_value(eBooleanModifierMaterialMode_Index)
      .label("Material Mode")
      .description("Method for setting materials on the new faces")
      .update("rna_Modifier_update");

  /* BMesh debugging options, only used when G_DEBUG is set */

  /* BMesh intersection options */
  static const EnumPropertyItem debug_items[] = {
      {eBooleanModifierBMeshFlag_BMesh_Separate, "SEPARATE", 0, "Separate", ""},
      {eBooleanModifierBMeshFlag_BMesh_NoDissolve, "NO_DISSOLVE", 0, "No Dissolve", ""},
      {eBooleanModifierBMeshFlag_BMesh_NoConnectRegions,
       "NO_CONNECT_REGIONS",
       0,
       "No Connect Regions",
       ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum_flag("debug_options")
      .sdna("bm_flag")
      .items(debug_items)
      .label("Debug")
      .description("Debugging options, only when started with '-d'")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_array(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_fit_type_items[] = {
      {MOD_ARR_FIXEDCOUNT,
       "FIXED_COUNT",
       0,
       "Fixed Count",
       "Duplicate the object a certain number of times"},
      {MOD_ARR_FITLENGTH,
       "FIT_LENGTH",
       0,
       "Fit Length",
       "Duplicate the object as many times as fits in a certain length"},
      {MOD_ARR_FITCURVE, "FIT_CURVE", 0, "Fit Curve", "Fit the duplicated objects to a curve"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ArrayModifier", "Modifier");
  srna.label("Array Modifier")
      .description("Array duplication modifier")
      .sdna("ArrayModifierData")
      .icon(ICON_MOD_ARRAY);

  RNA_define_lib_overridable(true);

  /* Length parameters */
  srna.add_enum("fit_type")
      .items(prop_fit_type_items)
      .label("Fit Type")
      .description("Array length calculation method")
      .update("rna_Modifier_update");

  srna.add_int("count")
      .range(1, INT_MAX)
      .soft_range(1, 1000)
      .label("Count")
      .description("Number of duplicates to make")
      .update("rna_Modifier_update");

  srna.add_float("fit_length", PROP_DISTANCE)
      .sdna("length")
      .range(0, float(INT_MAX))
      .soft_range(0, 10000)
      .precision(2)
      .label("Length")
      .description("Length to fit array within")
      .update("rna_Modifier_update");

  srna.add_pointer("curve")
      .sdna("curve_ob")
      .label("Curve")
      .description("Curve object to fit array length to")
      .funcs(nullptr, "rna_ArrayModifier_curve_ob_set", nullptr, "rna_Curve_object_poll")
      .editable()
      .id_self_check()
      .update("rna_ArrayModifier_dependency_update");

  /* Offset parameters */
  srna.add_bool("use_constant_offset")
      .sdna("offset_type", MOD_ARR_OFF_CONST)
      .label("Constant Offset")
      .description("Add a constant offset")
      .update("rna_Modifier_update");

  srna.add_float_array("constant_offset_displace", 3, PROP_TRANSLATION)
      .sdna("offset")
      .label("Constant Offset Displacement")
      .description("Value for the distance between arrayed items")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_bool("use_relative_offset")
      .sdna("offset_type", MOD_ARR_OFF_RELATIVE)
      .label("Relative Offset")
      .description("Add an offset relative to the object's bounding box")
      .update("rna_Modifier_update");

  /* PROP_TRANSLATION causes units to be used which we don't want */
  srna.add_float_array("relative_offset_displace", 3, PROP_XYZ)
      .sdna("scale")
      .label("Relative Offset Displacement")
      .description("The size of the geometry will determine the distance between arrayed items")
      .update("rna_Modifier_update");

  /* Vertex merging parameters */
  srna.add_bool("use_merge_vertices")
      .sdna("flags", MOD_ARR_MERGE)
      .label("Merge Vertices")
      .description("Merge vertices in adjacent duplicates")
      .update("rna_Modifier_update");

  srna.add_bool("use_merge_vertices_cap")
      .sdna("flags", MOD_ARR_MERGEFINAL)
      .label("Merge End Vertices")
      .description("Merge vertices in first and last duplicates")
      .update("rna_Modifier_update");

  srna.add_float("merge_threshold", PROP_DISTANCE)
      .sdna("merge_dist")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .step(1)
      .precision(4)
      .label("Merge Distance")
      .description("Limit below which to merge vertices")
      .update("rna_Modifier_update");

  /* Offset object */
  srna.add_bool("use_object_offset")
      .sdna("offset_type", MOD_ARR_OFF_OBJ)
      .label("Object Offset")
      .description("Add another object's transformation to the total offset")
      .update("rna_Modifier_update");

  srna.add_pointer("offset_object")
      .sdna("offset_ob")
      .label("Object Offset")
      .description(
          "Use the location and rotation of another object to determine the distance and "
          "rotational change between arrayed items")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  /* Caps */
  srna.add_pointer("start_cap")
      .label("Start Cap")
      .description("Mesh object to use as a start cap")
      .funcs(nullptr, "rna_ArrayModifier_start_cap_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("end_cap")
      .label("End Cap")
      .description("Mesh object to use as an end cap")
      .funcs(nullptr, "rna_ArrayModifier_end_cap_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("offset_u", PROP_FACTOR)
      .sdna("uv_offset[0]")
      .range(-1, 1)
      .step(2)
      .precision(4)
      .label("U Offset")
      .description("Amount to offset array UVs on the U axis")
      .update("rna_Modifier_update");

  srna.add_float("offset_v", PROP_FACTOR)
      .sdna("uv_offset[1]")
      .range(-1, 1)
      .step(2)
      .precision(4)
      .label("V Offset")
      .description("Amount to offset array UVs on the V axis")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_edgesplit(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "EdgeSplitModifier", "Modifier");
  srna.label("EdgeSplit Modifier")
      .description("Edge splitting modifier to create sharp edges")
      .sdna("EdgeSplitModifierData")
      .icon(ICON_MOD_EDGESPLIT);

  RNA_define_lib_overridable(true);

  srna.add_float("split_angle", PROP_ANGLE)
      .range(0.0f, DEG2RADF(180.0f))
      .precision(2)
      .label("Split Angle")
      .description("Angle above which to split edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_edge_angle")
      .sdna("flags", MOD_EDGESPLIT_FROMANGLE)
      .label("Use Edge Angle")
      .description("Split edges with high angle between faces")
      .update("rna_Modifier_update");

  srna.add_bool("use_edge_sharp")
      .sdna("flags", MOD_EDGESPLIT_FROMFLAG)
      .label("Use Sharp Edges")
      .description("Split edges that are marked as sharp")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_displace(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_direction_items[] = {
      {MOD_DISP_DIR_X,
       "X",
       0,
       "X",
       "Use the texture's intensity value to displace in the X direction"},
      {MOD_DISP_DIR_Y,
       "Y",
       0,
       "Y",
       "Use the texture's intensity value to displace in the Y direction"},
      {MOD_DISP_DIR_Z,
       "Z",
       0,
       "Z",
       "Use the texture's intensity value to displace in the Z direction"},
      {MOD_DISP_DIR_NOR,
       "NORMAL",
       0,
       "Normal",
       "Use the texture's intensity value to displace along the vertex normal"},
      {MOD_DISP_DIR_CLNOR,
       "CUSTOM_NORMAL",
       0,
       "Custom Normal",
       "Use the texture's intensity value to displace along the (averaged) custom normal (falls "
       "back to vertex)"},
      {MOD_DISP_DIR_RGB_XYZ,
       "RGB_TO_XYZ",
       0,
       "RGB to XYZ",
       "Use the texture's RGB values to displace the mesh in the XYZ direction"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_space_items[] = {
      {MOD_DISP_SPACE_LOCAL, "LOCAL", 0, "Local", "Direction is defined in local coordinates"},
      {MOD_DISP_SPACE_GLOBAL, "GLOBAL", 0, "Global", "Direction is defined in global coordinates"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "DisplaceModifier", "Modifier");
  srna.label("Displace Modifier")
      .description("Displacement modifier")
      .sdna("DisplaceModifierData")
      .icon(ICON_MOD_DISPLACE);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_DisplaceModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_float("mid_level", PROP_FACTOR)
      .sdna("midlevel")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0, 1)
      .label("Midlevel")
      .description("Material value that gives no displacement")
      .update("rna_Modifier_update");

  srna.add_float("strength")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .label("Strength")
      .description("Amount to displace geometry")
      .translation_context(BLT_I18NCONTEXT_AMOUNT)
      .update("rna_Modifier_update");

  srna.add_enum("direction")
      .items(prop_direction_items)
      .label("Direction")
      .update("rna_Modifier_update");

  srna.add_enum("space")
      .items(prop_space_items)
      .label("Space")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_DISP_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  rna_def_modifier_generic_map_info(srna);
}

static void rna_def_modifier_uvproject(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UVProjectModifier", "Modifier");
  srna.label("UV Project Modifier")
      .description("UV projection modifier to set UVs from a projector")
      .sdna("UVProjectModifierData")
      .icon(ICON_MOD_UVPROJECT);

  RNA_define_lib_overridable(true);

  srna.add_string("uv_layer")
      .sdna("uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, "rna_UVProjectModifier_uvlayer_name_set")
      .update("rna_Modifier_update");

  srna.add_int("projector_count")
      .sdna("projectors_num")
      .label("Number of Projectors")
      .description("Number of projectors to use")
      .funcs(nullptr, "rna_UVProjectModifier_num_projectors_set")
      .range(1, MOD_UVPROJECT_MAXPROJECTORS)
      .update("rna_Modifier_update");

  srna.add_collection("projectors")
      .struct_type("UVProjector")
      .funcs("rna_UVProject_projectors_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .label("Projectors");

  srna.add_float("aspect_x")
      .sdna("aspectx")
      .proportional()
      .range(1, FLT_MAX)
      .soft_range(1, 1000)
      .step(1)
      .label("Aspect X")
      .description("Horizontal aspect ratio (only used for camera projectors)")
      .update("rna_Modifier_update");

  srna.add_float("aspect_y")
      .sdna("aspecty")
      .proportional()
      .range(1, FLT_MAX)
      .soft_range(1, 1000)
      .step(1)
      .label("Aspect Y")
      .description("Vertical aspect ratio (only used for camera projectors)")
      .update("rna_Modifier_update");

  srna.add_float("scale_x")
      .sdna("scalex")
      .proportional()
      .range(0, FLT_MAX)
      .soft_range(0, 1000)
      .step(1)
      .label("Scale X")
      .description("Horizontal scale (only used for camera projectors)")
      .update("rna_Modifier_update");

  srna.add_float("scale_y")
      .sdna("scaley")
      .proportional()
      .range(0, FLT_MAX)
      .soft_range(0, 1000)
      .step(1)
      .label("Scale Y")
      .description("Vertical scale (only used for camera projectors)")
      .update("rna_Modifier_update");

  srna = rna::add_struct(brna, "UVProjector");
  srna.label("UVProjector").description("UV projector used by the UV project modifier");

  srna.add_pointer("object")
      .struct_type("Object")
      .funcs("rna_UVProjector_object_get", "rna_UVProjector_object_set")
      .editable()
      .id_self_check()
      .label("Object")
      .description("Object to use as projector transform")
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_smooth(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SmoothModifier", "Modifier");
  srna.label("Smooth Modifier")
      .description("Smoothing effect modifier")
      .sdna("SmoothModifierData")
      .icon(ICON_MOD_SMOOTH);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", MOD_SMOOTH_X)
      .label("X")
      .description("Smooth object along X axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_y")
      .sdna("flag", MOD_SMOOTH_Y)
      .label("Y")
      .description("Smooth object along Y axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_z")
      .sdna("flag", MOD_SMOOTH_Z)
      .label("Z")
      .description("Smooth object along Z axis")
      .update("rna_Modifier_update");

  srna.add_float("factor", PROP_FACTOR)
      .sdna("fac")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10, 10)
      .step(1)
      .label("Factor")
      .description("Strength of modifier effect")
      .update("rna_Modifier_update");

  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("repeat")
      .soft_range(0, 30)
      .label("Repeat")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_SmoothModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_SMOOTH_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_correctivesmooth(BlenderRNA *brna)
{
  static const EnumPropertyItem modifier_smooth_type_items[] = {
      {MOD_CORRECTIVESMOOTH_SMOOTH_SIMPLE,
       "SIMPLE",
       0,
       "Simple",
       "Use the average of adjacent edge-vertices"},
      {MOD_CORRECTIVESMOOTH_SMOOTH_LENGTH_WEIGHT,
       "LENGTH_WEIGHTED",
       0,
       "Length Weight",
       "Use the average of adjacent edge-vertices weighted by their length"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem modifier_rest_source_items[] = {
      {MOD_CORRECTIVESMOOTH_RESTSOURCE_ORCO,
       "ORCO",
       0,
       "Original Coords",
       "Use base mesh vertex coordinates as the rest position"},
      {MOD_CORRECTIVESMOOTH_RESTSOURCE_BIND,
       "BIND",
       0,
       "Bind Coords",
       "Use bind vertex coordinates for rest position"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CorrectiveSmoothModifier", "Modifier");
  srna.label("Corrective Smooth Modifier")
      .description("Correct distortion caused by deformation")
      .sdna("CorrectiveSmoothModifierData")
      .icon(ICON_MOD_SMOOTH);

  RNA_define_lib_overridable(true);

  srna.add_float("factor", PROP_FACTOR)
      .sdna("lambda")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(5)
      .label("Lambda Factor")
      .description("Smooth effect factor")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("repeat")
      .soft_range(0, 200)
      .label("Repeat")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_float("scale", PROP_FACTOR)
      .sdna("scale")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0, 10.0)
      .step(5)
      .label("Scale")
      .description("Compensate for scale applied by other modifiers")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_enum("rest_source")
      .sdna("rest_source")
      .items(modifier_rest_source_items)
      .label("Rest Source")
      .description("Select the source of rest positions")
      .update("rna_CorrectiveSmoothModifier_rest_source_update");

  srna.add_enum("smooth_type")
      .sdna("smooth_type")
      .items(modifier_smooth_type_items)
      .label("Smooth Type")
      .description("Method used for smoothing")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_CORRECTIVESMOOTH_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_CorrectiveSmoothModifier_defgrp_name_set")
      .update("rna_CorrectiveSmoothModifier_update");

  srna.add_bool("is_bind")
      .label("Bind current shape")
      .funcs("rna_CorrectiveSmoothModifier_is_bind_get")
      .editable(false)
      .update("rna_Modifier_update");

  srna.add_bool("use_only_smooth")
      .sdna("flag", MOD_CORRECTIVESMOOTH_ONLY_SMOOTH)
      .label("Only Smooth")
      .description("Apply smoothing without reconstructing the surface")
      .update("rna_Modifier_update");

  srna.add_bool("use_pin_boundary")
      .sdna("flag", MOD_CORRECTIVESMOOTH_PIN_BOUNDARY)
      .label("Pin Boundaries")
      .description("Excludes boundary vertices from being smoothed")
      .update("rna_CorrectiveSmoothModifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_laplaciansmooth(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LaplacianSmoothModifier", "Modifier");
  srna.label("Laplacian Smooth Modifier")
      .description("Smoothing effect modifier")
      .sdna("LaplacianSmoothModifierData")
      .icon(ICON_MOD_SMOOTH);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_x")
      .sdna("flag", MOD_LAPLACIANSMOOTH_X)
      .label("X")
      .description("Smooth object along X axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_y")
      .sdna("flag", MOD_LAPLACIANSMOOTH_Y)
      .label("Y")
      .description("Smooth object along Y axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_z")
      .sdna("flag", MOD_LAPLACIANSMOOTH_Z)
      .label("Z")
      .description("Smooth object along Z axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_volume_preserve")
      .sdna("flag", MOD_LAPLACIANSMOOTH_PRESERVE_VOLUME)
      .label("Preserve Volume")
      .description("Apply volume preservation after smooth")
      .update("rna_Modifier_update");

  srna.add_bool("use_normalized")
      .sdna("flag", MOD_LAPLACIANSMOOTH_NORMALIZED)
      .label("Normalized")
      .description("Improve and stabilize the enhanced shape")
      .update("rna_Modifier_update");

  srna.add_float("lambda_factor")
      .sdna("lambda")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1000.0, 1000.0)
      .step(5)
      .label("Lambda Factor")
      .description("Smooth effect factor")
      .update("rna_Modifier_update");

  srna.add_float("lambda_border")
      .sdna("lambda_border")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1000.0, 1000.0)
      .step(5)
      .label("Lambda Border")
      .description("Lambda factor in border")
      .update("rna_Modifier_update");

  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("repeat")
      .soft_range(0, 200)
      .label("Repeat")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Name of Vertex Group which determines influence of modifier per point")
      .funcs(nullptr, nullptr, "rna_LaplacianSmoothModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_LAPLACIANSMOOTH_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_cast(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_cast_type_items[] = {
      {MOD_CAST_TYPE_SPHERE, "SPHERE", 0, "Sphere", ""},
      {MOD_CAST_TYPE_CYLINDER, "CYLINDER", 0, "Cylinder", ""},
      {MOD_CAST_TYPE_CUBOID, "CUBOID", 0, "Cuboid", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "CastModifier", "Modifier");
  srna.label("Cast Modifier")
      .description("Modifier to cast to other shapes")
      .sdna("CastModifierData")
      .icon(ICON_MOD_CAST);

  RNA_define_lib_overridable(true);

  srna.add_enum("cast_type")
      .sdna("type")
      .items(prop_cast_type_items)
      .label("Shape")
      .description("Target object shape")
      .update("rna_Modifier_update");

  srna.add_pointer("object")
      .label("Object")
      .description(
          "Control object: if available, its location determines the center of the effect")
      .funcs(nullptr, "rna_CastModifier_object_set")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_CAST_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_x").sdna("flag", MOD_CAST_X).label("X").update("rna_Modifier_update");

  srna.add_bool("use_y").sdna("flag", MOD_CAST_Y).label("Y").update("rna_Modifier_update");

  srna.add_bool("use_z").sdna("flag", MOD_CAST_Z).label("Z").update("rna_Modifier_update");

  srna.add_bool("use_radius_as_size")
      .sdna("flag", MOD_CAST_SIZE_FROM_RADIUS)
      .label("Size from Radius")
      .description("Use radius as size of projection shape (0 = auto)")
      .update("rna_Modifier_update");

  srna.add_bool("use_transform")
      .sdna("flag", MOD_CAST_USE_OB_TRANSFORM)
      .label("Use Transform")
      .description("Use object transform to control projection shape")
      .update("rna_Modifier_update");

  srna.add_float("factor", PROP_FACTOR)
      .sdna("fac")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10, 10)
      .step(5)
      .precision(2)
      .label("Factor")
      .update("rna_Modifier_update");

  srna.add_float("radius", PROP_DISTANCE)
      .range(0, FLT_MAX)
      .soft_range(0, 100)
      .step(5)
      .precision(2)
      .label("Radius")
      .description(
          "Only deform vertices within this distance from the center of the effect "
          "(leave as 0 for infinite.)")
      .update("rna_Modifier_update");

  srna.add_float("size")
      .range(0, FLT_MAX)
      .soft_range(0, 100)
      .step(5)
      .precision(2)
      .label("Size")
      .description("Size of projection shape (leave as 0 for auto)")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_CastModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_meshdeform(BlenderRNA *brna)
{
  rna::StructBuilder srna;
#  if 0
  static const EnumPropertyItem prop_mode_items[] = {
      {0, "VOLUME", 0, "Volume", "Bind to volume inside cage mesh"},
      {1, "SURFACE", 0, "Surface", "Bind to surface of cage mesh"},
      {0, nullptr, 0, nullptr, nullptr},
  };
#  endif

  srna = rna::add_struct(brna, "MeshDeformModifier", "Modifier");
  srna.label("MeshDeform Modifier")
      .description("Mesh deformation modifier to deform with other meshes")
      .sdna("MeshDeformModifierData")
      .icon(ICON_MOD_MESHDEFORM);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Mesh object to deform with")
      .funcs(nullptr, "rna_MeshDeformModifier_object_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("is_bound")
      .funcs("rna_MeshDeformModifier_is_bound_get")
      .label("Bound")
      .description("Whether geometry has been bound to control cage")
      .editable(false);

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_MDEF_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_MeshDeformModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_int("precision")
      .sdna("gridsize")
      .range(2, 10)
      .label("Precision")
      .description("The grid size for binding")
      .update("rna_Modifier_update");

  srna.add_bool("use_dynamic_bind")
      .sdna("flag", MOD_MDEF_DYNAMIC_BIND)
      .label("Dynamic")
      .description(
          "Recompute binding dynamically on top of other deformers "
          "(slower and more memory consuming)")
      .update("rna_Modifier_update");

#  if 0
  srna.add_enum("mode")
      .items(prop_mode_items)
      .label("Mode")
      .description("Method of binding vertices are bound to cage mesh")
      .update("rna_Modifier_update");
#  endif

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_particlesystem(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ParticleSystemModifier", "Modifier");
  srna.label("ParticleSystem Modifier")
      .description("Particle system simulation modifier")
      .sdna("ParticleSystemModifierData")
      .icon(ICON_MOD_PARTICLES);

  RNA_define_lib_overridable(true);

  srna.add_pointer("particle_system")
      .never_null()
      .sdna("psys")
      .label("Particle System")
      .description("Particle System that this modifier controls");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_particleinstance(BlenderRNA *brna)
{
  static EnumPropertyItem particleinstance_space[] = {
      {eParticleInstanceSpace_Local,
       "LOCAL",
       0,
       "Local",
       "Use offset from the particle object in the instance object"},
      {eParticleInstanceSpace_World,
       "WORLD",
       0,
       "World",
       "Use world space offset in the instance object"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "ParticleInstanceModifier", "Modifier");
  srna.label("ParticleInstance Modifier")
      .description("Particle system instancing modifier")
      .sdna("ParticleInstanceModifierData")
      .icon(ICON_MOD_PARTICLES);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .sdna("ob")
      .funcs(nullptr, nullptr, nullptr, "rna_Mesh_object_poll")
      .label("Object")
      .description("Object that has the particle system")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_int("particle_system_index")
      .sdna("psys")
      .range(1, SHRT_MAX)
      .label("Particle System Number")
      .update("rna_Modifier_update");

  srna.add_pointer("particle_system")
      .struct_type("ParticleSystem")
      .funcs("rna_ParticleInstanceModifier_particle_system_get",
             "rna_ParticleInstanceModifier_particle_system_set",
             nullptr,
             "rna_ParticleInstanceModifier_particle_system_poll")
      .editable()
      .label("Particle System")
      .update("rna_Modifier_update");

  srna.add_enum("axis")
      .sdna("axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Pole axis for rotation")
      .update("rna_Modifier_update");

  srna.add_enum("space")
      .sdna("space")
      .items(particleinstance_space)
      .label("Space")
      .description("Space to use for copying mesh data")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal")
      .sdna("flag", eParticleInstanceFlag_Parents)
      .label("Regular")
      .description("Create instances from normal particles")
      .update("rna_Modifier_update");

  srna.add_bool("use_children")
      .sdna("flag", eParticleInstanceFlag_Children)
      .label("Children")
      .description("Create instances from child particles")
      .translation_context(BLT_I18NCONTEXT_ID_PARTICLESETTINGS)
      .update("rna_Modifier_update");

  srna.add_bool("use_path")
      .sdna("flag", eParticleInstanceFlag_Path)
      .label("Path")
      .description("Create instances along particle paths")
      .update("rna_Modifier_update");

  srna.add_bool("show_unborn")
      .sdna("flag", eParticleInstanceFlag_Unborn)
      .label("Unborn")
      .description("Show instances when particles are unborn")
      .update("rna_Modifier_update");

  srna.add_bool("show_alive")
      .sdna("flag", eParticleInstanceFlag_Alive)
      .label("Alive")
      .description("Show instances when particles are alive")
      .update("rna_Modifier_update");

  srna.add_bool("show_dead")
      .sdna("flag", eParticleInstanceFlag_Dead)
      .label("Dead")
      .description("Show instances when particles are dead")
      .update("rna_Modifier_update");

  srna.add_bool("use_preserve_shape")
      .sdna("flag", eParticleInstanceFlag_KeepShape)
      .label("Keep Shape")
      .description("Don't stretch the object")
      .update("rna_Modifier_update");

  srna.add_bool("use_size")
      .sdna("flag", eParticleInstanceFlag_UseSize)
      .label("Size")
      .description("Use particle size to scale the instances")
      .update("rna_Modifier_update");

  srna.add_float("position")
      .sdna("position")
      .range(0.0, 1.0)
      .label("Position")
      .description("Position along path")
      .update("rna_Modifier_update");

  srna.add_float("random_position")
      .sdna("random_position")
      .range(0.0, 1.0)
      .label("Random Position")
      .description("Randomize position along path")
      .update("rna_Modifier_update");

  srna.add_float("rotation", PROP_FACTOR)
      .sdna("rotation")
      .range(0.0, 1.0)
      .label("Rotation")
      .description("Rotation around path")
      .update("rna_Modifier_update");

  srna.add_float("random_rotation", PROP_FACTOR)
      .sdna("random_rotation")
      .range(0.0, 1.0)
      .label("Random Rotation")
      .description("Randomize rotation around path")
      .update("rna_Modifier_update");

  srna.add_float("particle_amount", PROP_FACTOR)
      .range(0.0, 1.0)
      .label("Particle Amount")
      .description("Amount of particles to use for instancing")
      .update("rna_Modifier_update");

  srna.add_float("particle_offset", PROP_FACTOR)
      .range(0.0, 1.0)
      .label("Particle Offset")
      .description(
          "Relative offset of particles to use for instancing, to avoid overlap "
          "of multiple instances")
      .update("rna_Modifier_update");

  srna.add_string("index_layer_name")
      .sdna("index_layer_name")
      .label("Index Layer Name")
      .description("Custom data layer name for the index")
      .update("rna_Modifier_update");

  srna.add_string("value_layer_name")
      .sdna("value_layer_name")
      .label("Value Layer Name")
      .description("Custom data layer name for the randomized value")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_explode(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ExplodeModifier", "Modifier");
  srna.label("Explode Modifier")
      .description("Explosion effect modifier based on a particle system")
      .sdna("ExplodeModifierData")
      .icon(ICON_MOD_EXPLODE);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group")
      .funcs("rna_ExplodeModifier_vgroup_get",
             "rna_ExplodeModifier_vgroup_length",
             "rna_ExplodeModifier_vgroup_set")
      .label("Vertex Group");

  srna.add_float("protect")
      .range(0, 1)
      .label("Protect")
      .description("Clean vertex group edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_edge_cut")
      .sdna("flag", eExplodeFlag_EdgeCut)
      .label("Cut Edges")
      .description("Cut face edges for nicer shrapnel")
      .update("rna_Modifier_update");

  srna.add_bool("show_unborn")
      .sdna("flag", eExplodeFlag_Unborn)
      .label("Unborn")
      .description("Show mesh when particles are unborn")
      .update("rna_Modifier_update");

  srna.add_bool("show_alive")
      .sdna("flag", eExplodeFlag_Alive)
      .label("Alive")
      .description("Show mesh when particles are alive")
      .update("rna_Modifier_update");

  srna.add_bool("show_dead")
      .sdna("flag", eExplodeFlag_Dead)
      .label("Dead")
      .description("Show mesh when particles are dead")
      .update("rna_Modifier_update");

  srna.add_bool("use_size")
      .sdna("flag", eExplodeFlag_PaSize)
      .label("Size")
      .description("Use particle size for the shrapnel")
      .update("rna_Modifier_update");

  srna.add_string("particle_uv")
      .sdna("uvname")
      .maxlength(MAX_CUSTOMDATA_LAYER_NAME_NO_PREFIX)
      .label("Particle UV")
      .description("UV map to change with particle age")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", eExplodeFlag_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_cloth(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ClothModifier", "Modifier");
  srna.label("Cloth Modifier")
      .description("Cloth simulation modifier")
      .sdna("ClothModifierData")
      .icon(ICON_MOD_CLOTH);

  RNA_define_lib_overridable(true);

  srna.add_pointer("settings").never_null().sdna("sim_parms").label("Cloth Settings");

  srna.add_pointer("collision_settings")
      .never_null()
      .sdna("coll_parms")
      .label("Cloth Collision Settings");

  srna.add_pointer("solver_result")
      .struct_type("ClothSolverResult")
      .sdna("solver_result")
      .label("Solver Result");

  srna.add_pointer("point_cache").never_null().label("Point Cache");

  srna.add_float_array("hair_grid_min", 3)
      .sdna("hair_grid_min")
      .editable(false)
      .label("Hair Grid Minimum");

  srna.add_float_array("hair_grid_max", 3)
      .sdna("hair_grid_max")
      .editable(false)
      .label("Hair Grid Maximum");

  srna.add_int_array("hair_grid_resolution", 3)
      .sdna("hair_grid_res")
      .editable(false)
      .label("Hair Grid Resolution");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_fluid(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_fluid_type_items[] = {
      {0, "NONE", 0, "None", ""},
      {MOD_FLUID_TYPE_DOMAIN, "DOMAIN", 0, "Domain", "Container of the fluid simulation"},
      {MOD_FLUID_TYPE_FLOW, "FLOW", 0, "Flow", "Add or remove fluid to a domain object"},
      {MOD_FLUID_TYPE_EFFEC,
       "EFFECTOR",
       0,
       "Effector",
       "Deflect fluids and influence the fluid flow"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "FluidModifier", "Modifier");
  srna.label("Fluid Modifier")
      .description("Fluid simulation modifier")
      .sdna("FluidModifierData")
      .icon(ICON_MOD_FLUIDSIM);

  RNA_define_lib_overridable(true);

  srna.add_pointer("domain_settings").sdna("domain").label("Domain Settings");

  srna.add_pointer("flow_settings").sdna("flow").label("Flow Settings");

  srna.add_pointer("effector_settings").sdna("effector").label("Effector Settings");

  srna.add_enum("fluid_type")
      .sdna("type")
      .items(prop_fluid_type_items)
      .label("Type")
      .animatable(false)
      .update("rna_fluid_set_type");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_dynamic_paint(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "DynamicPaintModifier", "Modifier");
  srna.label("Dynamic Paint Modifier")
      .description("Dynamic Paint modifier")
      .sdna("DynamicPaintModifierData")
      .icon(ICON_MOD_DYNAMICPAINT);

  RNA_define_lib_overridable(true);

  srna.add_pointer("canvas_settings").sdna("canvas").label("Canvas Settings");

  srna.add_pointer("brush_settings").sdna("brush").label("Brush Settings");

  srna.add_enum("ui_type")
      .animatable(false)
      .sdna("type")
      .items(rna_enum_prop_dynamicpaint_type_items)
      .translation_context(BLT_I18NCONTEXT_ID_SIMULATION)
      .label("Type");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_collision(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "CollisionModifier", "Modifier");
  srna.label("Collision Modifier")
      .description("Collision modifier defining modifier stack position used for collision")
      .sdna("CollisionModifierData")
      .icon(ICON_MOD_PHYSICS);

  RNA_define_lib_overridable(true);

  srna.add_pointer("settings")
      .never_null()
      .struct_type("CollisionSettings")
      .funcs("rna_CollisionModifier_settings_get")
      .label("Settings");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_bevel(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_limit_method_items[] = {
      {0, "NONE", 0, "None", "Bevel the entire mesh by a constant amount"},
      {MOD_BEVEL_ANGLE,
       "ANGLE",
       0,
       "Angle",
       "Only bevel edges with sharp enough angles between faces"},
      {MOD_BEVEL_WEIGHT,
       "WEIGHT",
       0,
       "Weight",
       "Use bevel weights to determine how much bevel is applied in edge mode"},
      {MOD_BEVEL_VGROUP,
       "VGROUP",
       0,
       "Vertex Group",
       "Use vertex group weights to select whether vertex or edge is beveled"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_val_type_items[] = {
      {MOD_BEVEL_AMT_OFFSET, "OFFSET", 0, "Offset", "Amount is offset of new edges from original"},
      {MOD_BEVEL_AMT_WIDTH, "WIDTH", 0, "Width", "Amount is width of new face"},
      {MOD_BEVEL_AMT_DEPTH,
       "DEPTH",
       0,
       "Depth",
       "Amount is perpendicular distance from original edge to bevel face"},
      {MOD_BEVEL_AMT_PERCENT,
       "PERCENT",
       0,
       "Percent",
       "Amount is percent of adjacent edge length"},
      {MOD_BEVEL_AMT_ABSOLUTE,
       "ABSOLUTE",
       0,
       "Absolute",
       "Amount is absolute distance along adjacent edge"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_profile_type_items[] = {
      {MOD_BEVEL_PROFILE_SUPERELLIPSE,
       "SUPERELLIPSE",
       0,
       "Superellipse",
       "The profile can be a concave or convex curve"},
      {MOD_BEVEL_PROFILE_CUSTOM,
       "CUSTOM",
       0,
       "Custom",
       "The profile can be any arbitrary path between its endpoints"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static EnumPropertyItem prop_harden_normals_items[] = {
      {MOD_BEVEL_FACE_STRENGTH_NONE, "FSTR_NONE", 0, "None", "Do not set face strength"},
      {MOD_BEVEL_FACE_STRENGTH_NEW, "FSTR_NEW", 0, "New", "Set face strength on new faces only"},
      {MOD_BEVEL_FACE_STRENGTH_AFFECTED,
       "FSTR_AFFECTED",
       0,
       "Affected",
       "Set face strength on new and affected faces only"},
      {MOD_BEVEL_FACE_STRENGTH_ALL, "FSTR_ALL", 0, "All", "Set face strength on all faces"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_miter_outer_items[] = {
      {MOD_BEVEL_MITER_SHARP, "MITER_SHARP", 0, "Sharp", "Outside of miter is sharp"},
      {MOD_BEVEL_MITER_PATCH, "MITER_PATCH", 0, "Patch", "Outside of miter is squared-off patch"},
      {MOD_BEVEL_MITER_ARC, "MITER_ARC", 0, "Arc", "Outside of miter is arc"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_miter_inner_items[] = {
      {MOD_BEVEL_MITER_SHARP, "MITER_SHARP", 0, "Sharp", "Inside of miter is sharp"},
      {MOD_BEVEL_MITER_ARC, "MITER_ARC", 0, "Arc", "Inside of miter is arc"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static EnumPropertyItem prop_vmesh_method_items[] = {
      {MOD_BEVEL_VMESH_ADJ, "ADJ", 0, "Grid Fill", "Default patterned fill"},
      {MOD_BEVEL_VMESH_CUTOFF,
       "CUTOFF",
       0,
       "Cutoff",
       "A cut-off at the end of each profile before the intersection"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_affect_items[] = {
      {MOD_BEVEL_AFFECT_VERTICES, "VERTICES", 0, "Vertices", "Affect only vertices"},
      {MOD_BEVEL_AFFECT_EDGES, "EDGES", 0, "Edges", "Affect only edges"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "BevelModifier", "Modifier");
  srna.label("Bevel Modifier")
      .description("Bevel modifier to make edges and vertices more rounded")
      .sdna("BevelModifierData")
      .icon(ICON_MOD_BEVEL);

  RNA_define_lib_overridable(true);

  srna.add_float("width", PROP_DISTANCE)
      .sdna("value")
      .range(0, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(0.1)
      .precision(4)
      .label("Width")
      .description("Bevel amount")
      .update("rna_Modifier_update");

  srna.add_float("width_pct", PROP_PERCENTAGE)
      .sdna("value")
      .range(0, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(5.0)
      .precision(2)
      .label("Width Percent")
      .description("Bevel amount for percentage method")
      .update("rna_Modifier_update");

  srna.add_int("segments")
      .sdna("res")
      .range(1, 1000)
      .soft_range(1, 100)
      .label("Segments")
      .description("Number of segments for round edges/verts")
      .update("rna_BevelModifier_update_segments");

  srna.add_enum("affect") /* as an enum */
      .sdna("affect_type")
      .items(prop_affect_items)
      .label("Affect")
      .description("Affect edges or vertices")
      .update("rna_Modifier_update");

  srna.add_enum("limit_method")
      .sdna("lim_flags")
      .items(prop_limit_method_items)
      .label("Limit Method")
      .update("rna_Modifier_update");

  srna.add_string("edge_weight")
      .sdna("edge_weight_name")
      .label("Edge Weight")
      .description("Attribute name for edge weight")
      .search_func("rna_BevelModifier_weight_attribute_visit_for_search",
                   PROP_STRING_SEARCH_SUGGESTION)
      .update("rna_Modifier_update");

  srna.add_string("vertex_weight")
      .sdna("vertex_weight_name")
      .label("Vertex Weight")
      .description("Attribute name for vertex weight")
      .search_func("rna_BevelModifier_weight_attribute_visit_for_search",
                   PROP_STRING_SEARCH_SUGGESTION)
      .update("rna_Modifier_update");

  srna.add_float("angle_limit", PROP_ANGLE)
      .sdna("bevel_angle")
      .range(0.0f, DEG2RADF(180.0f))
      .precision(4)
      .label("Angle")
      .description("Angle above which to bevel edges")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_BevelModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flags", MOD_BEVEL_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_clamp_overlap")
      .sdna_negative("flags", MOD_BEVEL_OVERLAP_OK)
      .label("Clamp Overlap")
      .description("Clamp the width to avoid overlap")
      .update("rna_Modifier_update");

  srna.add_enum("offset_type")
      .sdna("val_flags")
      .items(prop_val_type_items)
      .label("Width Type")
      .description("What distance Width measures")
      .update("rna_Modifier_update");

  srna.add_enum("profile_type")
      .sdna("profile_type")
      .items(prop_profile_type_items)
      .label("Profile Type")
      .description("The type of shape used to rebuild a beveled section")
      .update("rna_Modifier_update");

  srna.add_float("profile", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .step(0.05)
      .precision(2)
      .label("Profile")
      .description("The profile shape (0.5 = round)")
      .update("rna_Modifier_update");

  srna.add_int("material")
      .sdna("mat")
      .range(-1, SHRT_MAX)
      .label("Material Index")
      .description("Material index of generated faces, -1 for automatic")
      .update("rna_Modifier_update");

  srna.add_bool("loop_slide")
      .sdna_negative("flags", MOD_BEVEL_EVEN_WIDTHS)
      .label("Loop Slide")
      .description("Prefer sliding along edges to having even widths")
      .update("rna_Modifier_update");

  srna.add_bool("mark_seam")
      .sdna("edge_flags", MOD_BEVEL_MARK_SEAM)
      .label("Mark Seams")
      .description("Mark Seams along beveled edges")
      .update("rna_Modifier_update");

  srna.add_bool("mark_sharp")
      .sdna("edge_flags", MOD_BEVEL_MARK_SHARP)
      .label("Mark Sharp")
      .description("Mark beveled edges as sharp")
      .update("rna_Modifier_update");

  srna.add_bool("harden_normals")
      .sdna("flags", MOD_BEVEL_HARDEN_NORMALS)
      .label("Harden Normals")
      .description("Match normals of new faces to adjacent faces")
      .update("rna_Modifier_update");

  srna.add_enum("face_strength_mode")
      .sdna("face_str_mode")
      .items(prop_harden_normals_items)
      .label("Face Strength")
      .description("Whether to set face strength, and which faces to set it on")
      .update("rna_Modifier_update");

  srna.add_enum("miter_outer")
      .sdna("miter_outer")
      .items(prop_miter_outer_items)
      .label("Outer Miter")
      .description("Pattern to use for outside of miters")
      .update("rna_Modifier_update");

  srna.add_enum("miter_inner")
      .sdna("miter_inner")
      .items(prop_miter_inner_items)
      .label("Inner Miter")
      .description("Pattern to use for inside of miters")
      .update("rna_Modifier_update");

  srna.add_float("spread", PROP_DISTANCE)
      .sdna("spread")
      .range(0, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(0.1)
      .precision(4)
      .label("Spread")
      .description("Spread distance for inner miter arcs")
      .update("rna_Modifier_update");

  srna.add_pointer("custom_profile")
      .struct_type("CurveProfile")
      .sdna("custom_profile")
      .label("Custom Profile Path")
      .description("The path for the custom profile")
      .update("rna_Modifier_update");

  srna.add_enum("vmesh_method")
      .sdna("vmesh_method")
      .items(prop_vmesh_method_items)
      .label("Vertex Mesh Method")
      .description("The method to use to create the mesh at intersections")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_shrinkwrap(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ShrinkwrapModifier", "Modifier");
  srna.label("Shrinkwrap Modifier")
      .description("Shrink wrapping modifier to shrink wrap and object to a target")
      .sdna("ShrinkwrapModifierData")
      .icon(ICON_MOD_SHRINKWRAP);

  RNA_define_lib_overridable(true);

  srna.add_enum("wrap_method")
      .sdna("shrinkType")
      .items(rna_enum_shrinkwrap_type_items)
      .label("Wrap Method")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("wrap_mode")
      .sdna("shrinkMode")
      .items(rna_enum_modifier_shrinkwrap_mode_items)
      .label("Snap Mode")
      .description("Select how vertices are constrained to the target surface")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("cull_face")
      .sdna("shrinkOpts")
      .items(rna_enum_shrinkwrap_face_cull_items)
      .funcs("rna_ShrinkwrapModifier_face_cull_get", "rna_ShrinkwrapModifier_face_cull_set")
      .label("Face Cull")
      .description(
          "Stop vertices from projecting to a face on the target when facing towards/away")
      .update("rna_Modifier_update");

  srna.add_pointer("target")
      .label("Target")
      .description("Mesh target to shrink to")
      .funcs(nullptr, "rna_ShrinkwrapModifier_target_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("auxiliary_target")
      .sdna("auxTarget")
      .label("Auxiliary Target")
      .description("Additional mesh target to shrink to")
      .funcs(nullptr, "rna_ShrinkwrapModifier_auxTarget_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("vgroup_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_ShrinkwrapModifier_vgroup_name_set")
      .update("rna_Modifier_update");

  srna.add_float("offset", PROP_DISTANCE)
      .sdna("keepDist")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .step(1)
      .precision(2)
      .label("Offset")
      .description("Distance to keep from the target")
      .update("rna_Modifier_update");

  srna.add_float("project_limit", PROP_DISTANCE)
      .sdna("projLimit")
      .range(0.0, FLT_MAX)
      .soft_range(0, 100)
      .step(1)
      .precision(2)
      .label("Project Limit")
      .description("Limit the distance used for projection (zero disables)")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_x")
      .sdna("projAxis", MOD_SHRINKWRAP_PROJECT_OVER_X_AXIS)
      .label("X")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_y")
      .sdna("projAxis", MOD_SHRINKWRAP_PROJECT_OVER_Y_AXIS)
      .label("Y")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_z")
      .sdna("projAxis", MOD_SHRINKWRAP_PROJECT_OVER_Z_AXIS)
      .label("Z")
      .update("rna_Modifier_update");

  srna.add_int("subsurf_levels")
      .sdna("subsurfLevels")
      .range(0, 6)
      .label("Subdivision Levels")
      .description(
          "Number of subdivisions that must be performed before extracting vertices' "
          "positions and normals")
      .update("rna_Modifier_update");

  srna.add_bool("use_negative_direction")
      .sdna("shrinkOpts", MOD_SHRINKWRAP_PROJECT_ALLOW_NEG_DIR)
      .label("Negative")
      .description("Allow vertices to move in the negative direction of axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_positive_direction")
      .sdna("shrinkOpts", MOD_SHRINKWRAP_PROJECT_ALLOW_POS_DIR)
      .label("Positive")
      .description("Allow vertices to move in the positive direction of axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_invert_cull")
      .sdna("shrinkOpts", MOD_SHRINKWRAP_INVERT_CULL_TARGET)
      .label("Invert Cull")
      .description("When projecting in the negative direction invert the face cull mode")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("shrinkOpts", MOD_SHRINKWRAP_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_mask(BlenderRNA *brna)
{
  static const EnumPropertyItem modifier_mask_mode_items[] = {
      {MOD_MASK_MODE_VGROUP, "VERTEX_GROUP", 0, "Vertex Group", ""},
      {MOD_MASK_MODE_ARM, "ARMATURE", 0, "Armature", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MaskModifier", "Modifier");
  srna.label("Mask Modifier")
      .description("Mask modifier to hide parts of the mesh")
      .sdna("MaskModifierData")
      .icon(ICON_MOD_MASK);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .items(modifier_mask_mode_items)
      .label("Mode")
      .update("rna_Modifier_update");

  srna.add_pointer("armature")
      .sdna("ob_arm")
      .label("Armature")
      .description("Armature to use as source of bones to mask")
      .funcs(nullptr, "rna_MaskModifier_ob_arm_set", nullptr, "rna_Armature_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("vgroup")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_MaskModifier_vgroup_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_MASK_INV)
      .label("Invert")
      .description("Use vertices that are not part of region defined")
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth")
      .sdna("flag", MOD_MASK_SMOOTH)
      .label("Smooth")
      .description("Use vertex group weights to cut faces at the weight contour")
      .update("rna_Modifier_update");

  srna.add_float("threshold", PROP_FACTOR)
      .sdna("threshold")
      .range(0.0, 1.0)
      .step(0.1)
      .label("Threshold")
      .description("Weights over this threshold remain")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_simpledeform(BlenderRNA *brna)
{
  static const EnumPropertyItem simple_deform_mode_items[] = {
      {MOD_SIMPLEDEFORM_MODE_TWIST,
       "TWIST",
       0,
       "Twist",
       "Rotate around the Z axis of the modifier space"},
      {MOD_SIMPLEDEFORM_MODE_BEND,
       "BEND",
       0,
       "Bend",
       "Bend the mesh over the Z axis of the modifier space"},
      {MOD_SIMPLEDEFORM_MODE_TAPER,
       "TAPER",
       0,
       "Taper",
       "Linearly scale along Z axis of the modifier space"},
      {MOD_SIMPLEDEFORM_MODE_STRETCH,
       "STRETCH",
       0,
       "Stretch",
       "Stretch the object along the Z axis of the modifier space"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SimpleDeformModifier", "Modifier");
  srna.label("SimpleDeform Modifier")
      .description("Simple deformation modifier to apply effects such as twisting and bending")
      .sdna("SimpleDeformModifierData")
      .icon(ICON_MOD_SIMPLEDEFORM);

  RNA_define_lib_overridable(true);

  srna.add_enum("deform_method")
      .sdna("mode")
      .items(simple_deform_mode_items)
      .label("Mode")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("vgroup_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_SimpleDeformModifier_vgroup_name_set")
      .update("rna_Modifier_update");

  srna.add_enum("deform_axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Deform around local axis")
      .update("rna_Modifier_update");

  srna.add_pointer("origin")
      .label("Origin")
      .description("Offset the origin and orientation of the deformation")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("factor")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10.0, 10.0)
      .step(1.0)
      .label("Factor")
      .description("Amount to deform object")
      .update("rna_Modifier_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("factor")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(DEG2RAD(-360.0), DEG2RAD(360.0))
      .label("Angle")
      .description("Angle of deformation")
      .update("rna_Modifier_update");

  srna.add_float_array("limits", 2)
      .sdna("limit")
      .range(0, 1)
      .step(5)
      .precision(2)
      .label("Limits")
      .description("Lower/Upper limits for deform")
      .update("rna_Modifier_update");

  srna.add_bool("lock_x")
      .sdna("axis", MOD_SIMPLEDEFORM_LOCK_AXIS_X)
      .label("X")
      .description("Do not allow deformation along the X axis")
      .update("rna_Modifier_update");

  srna.add_bool("lock_y")
      .sdna("axis", MOD_SIMPLEDEFORM_LOCK_AXIS_Y)
      .label("Y")
      .description("Do not allow deformation along the Y axis")
      .update("rna_Modifier_update");

  srna.add_bool("lock_z")
      .sdna("axis", MOD_SIMPLEDEFORM_LOCK_AXIS_Z)
      .label("Z")
      .description("Do not allow deformation along the Z axis")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_SIMPLEDEFORM_FLAG_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_surface(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SurfaceModifier", "Modifier");
  srna.label("Surface Modifier")
      .description("Surface modifier defining modifier stack position used for surface fields")
      .sdna("SurfaceModifierData")
      .icon(ICON_MOD_PHYSICS);
}

static void rna_def_modifier_solidify(BlenderRNA *brna)
{
  static const EnumPropertyItem mode_items[] = {
      {MOD_SOLIDIFY_MODE_EXTRUDE,
       "EXTRUDE",
       0,
       "Simple",
       "Output a solidified version of a mesh by simple extrusion"},
      {MOD_SOLIDIFY_MODE_NONMANIFOLD,
       "NON_MANIFOLD",
       0,
       "Complex",
       "Output a manifold mesh even if the base mesh is non-manifold, "
       "where edges have 3 or more connecting faces. "
       "This method is slower."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem nonmanifold_thickness_mode_items[] = {
      {MOD_SOLIDIFY_NONMANIFOLD_OFFSET_MODE_FIXED,
       "FIXED",
       0,
       "Fixed",
       "Most basic thickness calculation"},
      {MOD_SOLIDIFY_NONMANIFOLD_OFFSET_MODE_EVEN,
       "EVEN",
       0,
       "Even",
       "Even thickness calculation which takes the angle between faces into account"},
      {MOD_SOLIDIFY_NONMANIFOLD_OFFSET_MODE_CONSTRAINTS,
       "CONSTRAINTS",
       0,
       "Constraints",
       "Thickness calculation using constraints, most advanced"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem nonmanifold_boundary_mode_items[] = {
      {MOD_SOLIDIFY_NONMANIFOLD_BOUNDARY_MODE_NONE, "NONE", 0, "None", "No shape correction"},
      {MOD_SOLIDIFY_NONMANIFOLD_BOUNDARY_MODE_ROUND,
       "ROUND",
       0,
       "Round",
       "Round open perimeter shape"},
      {MOD_SOLIDIFY_NONMANIFOLD_BOUNDARY_MODE_FLAT,
       "FLAT",
       0,
       "Flat",
       "Flat open perimeter shape"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "SolidifyModifier", "Modifier");
  srna.label("Solidify Modifier")
      .description("Create a solid skin, compensating for sharp angles")
      .sdna("SolidifyModifierData")
      .icon(ICON_MOD_SOLIDIFY);

  RNA_define_lib_overridable(true);

  srna.add_enum("solidify_mode")
      .sdna("mode")
      .items(mode_items)
      .label("Mode")
      .description("Selects the used algorithm")
      .update("rna_Modifier_update");

  srna.add_float("thickness", PROP_DISTANCE)
      .sdna("offset")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-10, 10)
      .step(0.1)
      .precision(4)
      .label("Thickness")
      .description("Thickness of the shell")
      .update("rna_Modifier_update");

  srna.add_float("thickness_clamp", PROP_FACTOR)
      .sdna("offset_clamp")
      .range(0, 100.0)
      .soft_range(0, 2.0)
      .step(0.1)
      .precision(4)
      .label("Clamp")
      .description("Offset clamp based on geometry scale")
      .update("rna_Modifier_update");

  srna.add_bool("use_thickness_angle_clamp")
      .sdna("flag", MOD_SOLIDIFY_OFFSET_ANGLE_CLAMP)
      .label("Angle Clamp")
      .description("Clamp thickness based on angles")
      .update("rna_Modifier_update");

  srna.add_float("thickness_vertex_group", PROP_FACTOR)
      .sdna("offset_fac_vg")
      .range(0.0, 1.0)
      .step(0.1)
      .label("Vertex Group Factor")
      .description("Thickness factor to use for zero vertex group influence")
      .update("rna_Modifier_update");

  srna.add_float("offset", PROP_FACTOR)
      .sdna("offset_fac")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1, 1)
      .step(0.1)
      .precision(4)
      .label("Offset")
      .description("Offset the thickness from the center")
      .update("rna_Modifier_update");

  srna.add_float("edge_crease_inner", PROP_FACTOR)
      .sdna("crease_inner")
      .range(0, 1)
      .step(0.1)
      .label("Inner Crease")
      .description("Assign a crease to inner edges")
      .update("rna_Modifier_update");

  srna.add_float("edge_crease_outer", PROP_FACTOR)
      .sdna("crease_outer")
      .range(0, 1)
      .step(0.1)
      .label("Outer Crease")
      .description("Assign a crease to outer edges")
      .update("rna_Modifier_update");

  srna.add_float("edge_crease_rim", PROP_FACTOR)
      .sdna("crease_rim")
      .range(0, 1)
      .step(0.1)
      .label("Rim Crease")
      .description("Assign a crease to the edges making up the rim")
      .update("rna_Modifier_update");

  srna.add_int("material_offset")
      .sdna("mat_ofs")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Material Offset")
      .description("Offset material index of generated faces")
      .update("rna_Modifier_update");

  srna.add_int("material_offset_rim")
      .sdna("mat_ofs_rim")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Rim Material Offset")
      .description("Offset material index of generated rim faces")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_SolidifyModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_string("shell_vertex_group")
      .sdna("shell_defgrp_name")
      .label("Shell Vertex Group")
      .description("Vertex group that the generated shell geometry will be weighted to")
      .funcs(nullptr, nullptr, "rna_SolidifyModifier_shell_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_string("rim_vertex_group")
      .sdna("rim_defgrp_name")
      .label("Rim Vertex Group")
      .description("Vertex group that the generated rim geometry will be weighted to")
      .funcs(nullptr, nullptr, "rna_SolidifyModifier_rim_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("use_rim")
      .sdna("flag", MOD_SOLIDIFY_RIM)
      .label("Fill Rim")
      .description(
          "Create edge loops between the inner and outer surfaces on face edges "
          "(slow, disable when not needed)")
      .update("rna_Modifier_update");

  srna.add_bool("use_even_offset")
      .sdna("flag", MOD_SOLIDIFY_EVEN)
      .label("Even Thickness")
      .description(
          "Maintain thickness by adjusting for sharp corners (slow, disable when not needed)")
      .update("rna_Modifier_update");

  srna.add_bool("use_quality_normals")
      .sdna("flag", MOD_SOLIDIFY_NORMAL_CALC)
      .label("High Quality Normals")
      .description(
          "Calculate normals which result in more even thickness (slow, disable when not needed)")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_SOLIDIFY_VGROUP_INV)
      .label("Vertex Group Invert")
      .description("Invert the vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_flat_faces")
      .sdna("flag", MOD_SOLIDIFY_NONMANIFOLD_FLAT_FACES)
      .label("Flat Faces")
      .description(
          "Make faces use the minimal vertex weight assigned to their vertices "
          "(ensures new faces remain parallel to their original ones, slow, "
          "disable when not needed)")
      .update("rna_Modifier_update");

  srna.add_bool("use_flip_normals")
      .sdna("flag", MOD_SOLIDIFY_FLIP)
      .label("Flip Normals")
      .description("Invert the face direction")
      .update("rna_Modifier_update");

  srna.add_bool("use_rim_only")
      .sdna("flag", MOD_SOLIDIFY_NOSHELL)
      .label("Only Rim")
      .description("Only add the rim to the original data")
      .update("rna_Modifier_update");

  /* Settings for #MOD_SOLIDIFY_MODE_NONMANIFOLD */
  srna.add_enum("nonmanifold_thickness_mode")
      .sdna("nonmanifold_offset_mode")
      .items(nonmanifold_thickness_mode_items)
      .label("Thickness Mode")
      .description("Selects the used thickness algorithm")
      .update("rna_Modifier_update");

  srna.add_enum("nonmanifold_boundary_mode")
      .items(nonmanifold_boundary_mode_items)
      .label("Boundary Shape")
      .description("Selects the boundary adjustment algorithm")
      .translation_context(BLT_I18NCONTEXT_ID_MESH)
      .update("rna_Modifier_update");

  srna.add_float("nonmanifold_merge_threshold", PROP_DISTANCE)
      .sdna("merge_tolerance")
      .range(0.0, 1.0)
      .step(0.01)
      .precision(4)
      .label("Merge Threshold")
      .description("Distance within which degenerated geometry is merged")
      .update("rna_Modifier_update");

  srna.add_float("bevel_convex")
      .sdna("bevel_convex")
      .range(-1.0, 1.0)
      .step(0.1)
      .label("Bevel Convex")
      .description("Edge bevel weight to be added to outside edges")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_screw(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ScrewModifier", "Modifier");
  srna.label("Screw Modifier")
      .description("Revolve edges")
      .sdna("ScrewModifierData")
      .icon(ICON_MOD_SCREW);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .sdna("ob_axis")
      .label("Object")
      .description("Object to define the screw axis")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_int("steps", PROP_UNSIGNED)
      .range(1, 10000)
      .soft_range(1, 512)
      .label("Steps")
      .description("Number of steps in the revolution")
      .update("rna_Modifier_update");

  srna.add_int("render_steps", PROP_UNSIGNED)
      .range(1, 10000)
      .soft_range(1, 512)
      .label("Render Steps")
      .description("Number of steps in the revolution")
      .update("rna_Modifier_update");

  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("iter")
      .range(1, 10000)
      .soft_range(1, 100)
      .label("Iterations")
      .description("Number of times to apply the screw operation")
      .update("rna_Modifier_update");

  srna.add_enum("axis")
      .items(rna_enum_axis_xyz_items)
      .label("Axis")
      .description("Screw axis")
      .update("rna_Modifier_update");

  srna.add_float("angle", PROP_ANGLE)
      .soft_range(-M_PI * 2, M_PI * 2)
      .precision(-1)
      .range(-FLT_MAX, FLT_MAX)
      .label("Angle")
      .description("Angle of revolution")
      .update("rna_Modifier_update");

  srna.add_float("screw_offset", PROP_DISTANCE)
      .sdna("screw_ofs")
      .label("Screw")
      .description("Offset the revolution along its axis")
      .update("rna_Modifier_update");

  srna.add_float("merge_threshold", PROP_DISTANCE)
      .sdna("merge_dist")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .step(1)
      .precision(4)
      .label("Merge Distance")
      .description("Limit below which to merge vertices")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal_flip")
      .sdna("flag", MOD_SCREW_NORMAL_FLIP)
      .label("Flip")
      .description("Flip normals of lathed faces")
      .update("rna_Modifier_update");

  srna.add_bool("use_normal_calculate")
      .sdna("flag", MOD_SCREW_NORMAL_CALC)
      .label("Calculate Order")
      .description("Calculate the order of edges (needed for meshes, but not curves)")
      .update("rna_Modifier_update");

  srna.add_bool("use_object_screw_offset")
      .sdna("flag", MOD_SCREW_OBJECT_OFFSET)
      .label("Object Screw")
      .description("Use the distance between the objects to make a screw")
      .update("rna_Modifier_update");

  /* Vertex merging parameters */
  srna.add_bool("use_merge_vertices")
      .sdna("flag", MOD_SCREW_MERGE)
      .label("Merge Vertices")
      .description("Merge adjacent vertices (screw offset must be zero)")
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth_shade")
      .sdna("flag", MOD_SCREW_SMOOTH_SHADING)
      .label("Smooth Shading")
      .description("Output faces with smooth shading rather than flat shaded")
      .update("rna_Modifier_update");

  srna.add_bool("use_stretch_u")
      .sdna("flag", MOD_SCREW_UV_STRETCH_U)
      .label("Stretch U")
      .description("Stretch the U coordinates between 0 and 1 when UVs are present")
      .update("rna_Modifier_update");

  srna.add_bool("use_stretch_v")
      .sdna("flag", MOD_SCREW_UV_STRETCH_V)
      .label("Stretch V")
      .description("Stretch the V coordinates between 0 and 1 when UVs are present")
      .update("rna_Modifier_update");

#  if 0
  srna.add_bool("use_angle_object")
      .sdna("flag", MOD_SCREW_OBJECT_ANGLE)
      .label("Object Angle")
      .description("Use the angle between the objects rather than the fixed angle")
      .update("rna_Modifier_update");
#  endif

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_uvwarp(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UVWarpModifier", "Modifier");
  srna.label("UVWarp Modifier")
      .description("Add target position to UV coordinates")
      .sdna("UVWarpModifierData")
      .icon(ICON_MOD_UVPROJECT);

  RNA_define_lib_overridable(true);

  srna.add_enum("axis_u")
      .sdna("axis_u")
      .items(rna_enum_axis_xyz_items)
      .label("U-Axis")
      .description("Pole axis for rotation")
      .update("rna_Modifier_update");

  srna.add_enum("axis_v")
      .sdna("axis_v")
      .items(rna_enum_axis_xyz_items)
      .label("V-Axis")
      .description("Pole axis for rotation")
      .update("rna_Modifier_update");

  srna.add_float_array("center", 2)
      .sdna("center")
      .label("UV Center")
      .description("Center point for rotate/scale")
      .update("rna_Modifier_update");

  srna.add_float_array("offset", 2)
      .sdna("offset")
      .label("Offset")
      .description("2D Offset for the warp")
      .update("rna_Modifier_update");

  srna.add_float_array("scale", 2)
      .sdna("scale")
      .label("Scale")
      .description("2D Scale for the warp")
      .update("rna_Modifier_update");

  srna.add_float("rotation", PROP_ANGLE)
      .sdna("rotation")
      .label("Rotation")
      .description("2D Rotation for the warp")
      .update("rna_Modifier_update");

  srna.add_pointer("object_from")
      .sdna("object_src")
      .label("Object From")
      .description("Object defining offset")
      .editable()
      .update("rna_Modifier_dependency_update");

  srna.add_string("bone_from")
      .sdna("bone_src")
      .label("Bone From")
      .description("Bone defining offset")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("object_to")
      .sdna("object_dst")
      .label("Object To")
      .description("Object defining offset")
      .editable()
      .update("rna_Modifier_dependency_update");

  srna.add_string("bone_to")
      .sdna("bone_dst")
      .label("Bone To")
      .description("Bone defining offset")
      .update("rna_Modifier_dependency_update");

  srna.add_string("vertex_group")
      .sdna("vgroup_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_UVWarpModifier_vgroup_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_UVWARP_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_string("uv_layer")
      .sdna("uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, "rna_UVWarpModifier_uvlayer_name_set")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_weightvg_mask(BlenderRNA * /*brna*/,
                                           rna::StructBuilder srna,
                                           const char *mask_flags,
                                           const int invert_vgroup_mask_flag,
                                           const char *mask_vgroup_setter,
                                           const char *mask_uvlayer_setter)
{
  static const EnumPropertyItem weightvg_mask_tex_map_items[] = {
      {MOD_DISP_MAP_LOCAL, "LOCAL", 0, "Local", "Use local generated coordinates"},
      {MOD_DISP_MAP_GLOBAL, "GLOBAL", 0, "Global", "Use global coordinates"},
      {MOD_DISP_MAP_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use local generated coordinates of another object"},
      {MOD_DISP_MAP_UV, "UV", 0, "UV", "Use coordinates from a UV layer"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem weightvg_mask_tex_used_items[] = {
      {MOD_WVG_MASK_TEX_USE_INT, "INT", 0, "Intensity", ""},
      {MOD_WVG_MASK_TEX_USE_RED, "RED", 0, "Red", ""},
      {MOD_WVG_MASK_TEX_USE_GREEN, "GREEN", 0, "Green", ""},
      {MOD_WVG_MASK_TEX_USE_BLUE, "BLUE", 0, "Blue", ""},
      {MOD_WVG_MASK_TEX_USE_HUE, "HUE", 0, "Hue", ""},
      {MOD_WVG_MASK_TEX_USE_SAT, "SAT", 0, "Saturation", ""},
      {MOD_WVG_MASK_TEX_USE_VAL, "VAL", 0, "Value", ""},
      {MOD_WVG_MASK_TEX_USE_ALPHA, "ALPHA", 0, "Alpha", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_define_lib_overridable(true);

  srna.add_float("mask_constant", PROP_FACTOR)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(-1)
      .label("Influence")
      .description("Global influence of current modifications on vgroup")
      .update("rna_Modifier_update");

  srna.add_string("mask_vertex_group")
      .sdna("mask_defgrp_name")
      .label("Mask Vertex Group")
      .description("Masking vertex group name")
      .funcs(nullptr, nullptr, mask_vgroup_setter)
      .update("rna_Modifier_update");

  srna.add_bool("invert_mask_vertex_group")
      .sdna(mask_flags, invert_vgroup_mask_flag)
      .label("Invert")
      .description("Invert vertex group mask influence")
      .update("rna_Modifier_update");

  srna.add_pointer("mask_texture")
      .label("Masking Tex")
      .description("Masking texture")
      .editable()
      .update("rna_Modifier_dependency_update");

  srna.add_enum("mask_tex_use_channel")
      .items(weightvg_mask_tex_used_items)
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .label("Use Channel")
      .description("Which texture channel to use for masking")
      .update("rna_Modifier_update");

  srna.add_enum("mask_tex_mapping")
      .items(weightvg_mask_tex_map_items)
      .label("Texture Coordinates")
      .description(
          "Which texture coordinates "
          "to use for mapping")
      .update("rna_Modifier_dependency_update");

  srna.add_string("mask_tex_uv_layer")
      .sdna("mask_tex_uvlayer_name")
      .label("UV Map")
      .description("UV map name")
      .funcs(nullptr, nullptr, mask_uvlayer_setter)
      .update("rna_Modifier_update");

  srna.add_pointer("mask_tex_map_object")
      .sdna("mask_tex_map_obj")
      .label("Texture Coordinate Object")
      .description(
          "Which object to take texture "
          "coordinates from")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("mask_tex_map_bone")
      .sdna("mask_tex_map_bone")
      .label("Texture Coordinate Bone")
      .description("Which bone to take texture coordinates from")
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_weightvgedit(BlenderRNA *brna)
{
  static const EnumPropertyItem weightvg_edit_falloff_type_items[] = {
      {MOD_WVG_MAPPING_NONE, "LINEAR", ICON_LINCURVE, "Linear", "Null action"},
      {MOD_WVG_MAPPING_CURVE, "CURVE", ICON_RNDCURVE, "Custom Curve", ""},
      {MOD_WVG_MAPPING_SHARP, "SHARP", ICON_SHARPCURVE, "Sharp", ""},
      {MOD_WVG_MAPPING_SMOOTH, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", ""},
      {MOD_WVG_MAPPING_ROOT, "ROOT", ICON_ROOTCURVE, "Root", ""},
      {MOD_WVG_MAPPING_SPHERE, "ICON_SPHERECURVE", ICON_SPHERECURVE, "Sphere", ""},
      {MOD_WVG_MAPPING_RANDOM, "RANDOM", ICON_RNDCURVE, "Random", ""},
      {MOD_WVG_MAPPING_STEP,
       "STEP",
       ICON_IPO_CONSTANT,
       "Median Step",
       "Map all values below 0.5 to 0.0, and all others to 1.0"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VertexWeightEditModifier", "Modifier");
  srna.label("WeightVG Edit Modifier")
      .description("Edit the weights of vertices in a group")
      .sdna("WeightVGEditModifierData")
      .icon(ICON_MOD_VERTEX_WEIGHT);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_WeightVGEditModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_enum("falloff_type")
      .items(weightvg_edit_falloff_type_items)
      .label("Falloff Type")
      .description("How weights are mapped to their new values")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Modifier_update");

  srna.add_bool("invert_falloff")
      .sdna("edit_flags", MOD_WVG_INVERT_FALLOFF)
      .label("Invert Falloff")
      .description("Invert the resulting falloff weight")
      .update("rna_Modifier_update");

  srna.add_bool("normalize")
      .sdna("edit_flags", MOD_WVG_EDIT_WEIGHTS_NORMALIZE)
      .label("Normalize Weights")
      .description(
          "Normalize the resulting weights (otherwise they are only clamped within 0.0 to 1.0 "
          "range)")
      .update("rna_Modifier_update");

  srna.add_pointer("map_curve")
      .sdna("cmap_curve")
      .label("Mapping Curve")
      .description("Custom mapping curve")
      .update("rna_Modifier_update");

  srna.add_bool("use_add")
      .sdna("edit_flags", MOD_WVG_EDIT_ADD2VG)
      .label("Group Add")
      .description(
          "Add vertices with weight over threshold "
          "to vgroup")
      .update("rna_Modifier_update");

  srna.add_bool("use_remove")
      .sdna("edit_flags", MOD_WVG_EDIT_REMFVG)
      .label("Group Remove")
      .description(
          "Remove vertices with weight below threshold "
          "from vgroup")
      .update("rna_Modifier_update");

  srna.add_float("default_weight", PROP_FACTOR)
      .range(0.0, 1.0f)
      .step(1)
      .precision(-1)
      .label("Default Weight")
      .description(
          "Default weight a vertex will have if "
          "it is not in the vgroup")
      .update("rna_Modifier_update");

  srna.add_float("add_threshold")
      .sdna("add_threshold")
      .range(-1000.0, 1000.0)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(-1)
      .label("Add Threshold")
      .description(
          "Lower (inclusive) bound for a vertex's weight "
          "to be added to the vgroup")
      .update("rna_Modifier_update");

  srna.add_float("remove_threshold")
      .sdna("rem_threshold")
      .range(-1000.0, 1000.0)
      .soft_range(0.0, 1.0)
      .step(1)
      .precision(-1)
      .label("Remove Threshold")
      .description(
          "Upper (inclusive) bound for a vertex's weight "
          "to be removed from the vgroup")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  /* Common masking properties. */
  rna_def_modifier_weightvg_mask(brna,
                                 srna,
                                 "edit_flags",
                                 MOD_WVG_EDIT_INVERT_VGROUP_MASK,
                                 "rna_WeightVGEditModifier_mask_defgrp_name_set",
                                 "rna_WeightVGEditModifier_mask_tex_uvlayer_name_set");
}

static void rna_def_modifier_weightvgmix(BlenderRNA *brna)
{
  static const EnumPropertyItem weightvg_mix_modes_items[] = {
      {MOD_WVG_MIX_SET, "SET", 0, "Replace", "Replace VGroup A's weights by VGroup B's ones"},
      {MOD_WVG_MIX_ADD, "ADD", 0, "Add", "Add VGroup B's weights to VGroup A's ones"},
      {MOD_WVG_MIX_SUB, "SUB", 0, "Subtract", "Subtract VGroup B's weights from VGroup A's ones"},
      {MOD_WVG_MIX_MUL, "MUL", 0, "Multiply", "Multiply VGroup A's weights by VGroup B's ones"},
      {MOD_WVG_MIX_DIV, "DIV", 0, "Divide", "Divide VGroup A's weights by VGroup B's ones"},
      {MOD_WVG_MIX_DIF,
       "DIF",
       0,
       "Difference",
       "Difference between VGroup A's and VGroup B's weights"},
      {MOD_WVG_MIX_AVG, "AVG", 0, "Average", "Average value of VGroup A's and VGroup B's weights"},
      {MOD_WVG_MIX_MIN, "MIN", 0, "Minimum", "Minimum of VGroup A's and VGroup B's weights"},
      {MOD_WVG_MIX_MAX, "MAX", 0, "Maximum", "Maximum of VGroup A's and VGroup B's weights"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem weightvg_mix_set_items[] = {
      {MOD_WVG_SET_ALL, "ALL", 0, "All", "Affect all vertices (might add some to VGroup A)"},
      {MOD_WVG_SET_A, "A", 0, "VGroup A", "Affect vertices in VGroup A"},
      {MOD_WVG_SET_B,
       "B",
       0,
       "VGroup B",
       "Affect vertices in VGroup B (might add some to VGroup A)"},
      {MOD_WVG_SET_OR,
       "OR",
       0,
       "VGroup A or B",
       "Affect vertices in at least one of both VGroups (might add some to VGroup A)"},
      {MOD_WVG_SET_AND, "AND", 0, "VGroup A and B", "Affect vertices in both groups"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VertexWeightMixModifier", "Modifier");
  srna.label("WeightVG Mix Modifier")
      .description("Mix the weights of two vertex groups")
      .sdna("WeightVGMixModifierData")
      .icon(ICON_MOD_VERTEX_WEIGHT);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group_a")
      .sdna("defgrp_name_a")
      .label("Vertex Group A")
      .description("First vertex group name")
      .funcs(nullptr, nullptr, "rna_WeightVGMixModifier_defgrp_name_a_set")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group_b")
      .sdna("defgrp_name_b")
      .label("Vertex Group B")
      .description("Second vertex group name")
      .funcs(nullptr, nullptr, "rna_WeightVGMixModifier_defgrp_name_b_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group_a")
      .sdna("flag", MOD_WVG_MIX_INVERT_VGROUP_A)
      .label("Invert Weights A")
      .description("Invert the influence of vertex group A")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group_b")
      .sdna("flag", MOD_WVG_MIX_INVERT_VGROUP_B)
      .label("Invert Weights B")
      .description("Invert the influence of vertex group B")
      .update("rna_Modifier_update");

  srna.add_float("default_weight_a", PROP_FACTOR)
      .range(0.0, 1.0f)
      .step(1)
      .precision(-1)
      .label("Default Weight A")
      .description(
          "Default weight a vertex will have if "
          "it is not in the first A vgroup")
      .update("rna_Modifier_update");

  srna.add_float("default_weight_b", PROP_FACTOR)
      .range(0.0, 1.0f)
      .step(1)
      .precision(-1)
      .label("Default Weight B")
      .description(
          "Default weight a vertex will have if "
          "it is not in the second B vgroup")
      .update("rna_Modifier_update");

  srna.add_enum("mix_mode")
      .items(weightvg_mix_modes_items)
      .label("Mix Mode")
      .description(
          "How weights from vgroup B affect weights "
          "of vgroup A")
      .update("rna_Modifier_update");

  srna.add_enum("mix_set")
      .items(weightvg_mix_set_items)
      .label("Vertex Set")
      .description("Which vertices should be affected")
      .update("rna_Modifier_update");

  srna.add_bool("normalize")
      .sdna("flag", MOD_WVG_MIX_WEIGHTS_NORMALIZE)
      .label("Normalize Weights")
      .description(
          "Normalize the resulting weights (otherwise they are only clamped within 0.0 to 1.0 "
          "range)")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  /* Common masking properties. */
  rna_def_modifier_weightvg_mask(brna,
                                 srna,
                                 "flag",
                                 MOD_WVG_MIX_INVERT_VGROUP_MASK,
                                 "rna_WeightVGMixModifier_mask_defgrp_name_set",
                                 "rna_WeightVGMixModifier_mask_tex_uvlayer_name_set");
}

static void rna_def_modifier_weightvgproximity(BlenderRNA *brna)
{
  static const EnumPropertyItem weightvg_proximity_modes_items[] = {
      {MOD_WVG_PROXIMITY_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use distance between affected and target objects"},
      {MOD_WVG_PROXIMITY_GEOMETRY,
       "GEOMETRY",
       0,
       "Geometry",
       "Use distance between affected object's vertices and target "
       "object, or target object's geometry"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem proximity_geometry_items[] = {
      {MOD_WVG_PROXIMITY_GEOM_VERTS, "VERTEX", 0, "Vertex", "Compute distance to nearest vertex"},
      {MOD_WVG_PROXIMITY_GEOM_EDGES, "EDGE", 0, "Edge", "Compute distance to nearest edge"},
      {MOD_WVG_PROXIMITY_GEOM_FACES, "FACE", 0, "Face", "Compute distance to nearest face"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem weightvg_proximity_falloff_type_items[] = {
      {MOD_WVG_MAPPING_NONE, "LINEAR", ICON_LINCURVE, "Linear", "Null action"},
      {MOD_WVG_MAPPING_CURVE, "CURVE", ICON_RNDCURVE, "Custom Curve", ""},
      {MOD_WVG_MAPPING_SHARP, "SHARP", ICON_SHARPCURVE, "Sharp", ""},
      {MOD_WVG_MAPPING_SMOOTH, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", ""},
      {MOD_WVG_MAPPING_ROOT, "ROOT", ICON_ROOTCURVE, "Root", ""},
      {MOD_WVG_MAPPING_SPHERE, "ICON_SPHERECURVE", ICON_SPHERECURVE, "Sphere", ""},
      {MOD_WVG_MAPPING_RANDOM, "RANDOM", ICON_RNDCURVE, "Random", ""},
      {MOD_WVG_MAPPING_STEP,
       "STEP",
       ICON_IPO_CONSTANT,
       "Median Step",
       "Map all values below 0.5 to 0.0, and all others to 1.0"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VertexWeightProximityModifier", "Modifier");
  srna.label("WeightVG Proximity Modifier")
      .description(
          "Set the weights of vertices in a group from a target object's "
          "distance")
      .sdna("WeightVGProximityModifierData")
      .icon(ICON_MOD_VERTEX_WEIGHT);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name")
      .funcs(nullptr, nullptr, "rna_WeightVGProximityModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_enum("proximity_mode")
      .items(weightvg_proximity_modes_items)
      .default_value(MOD_WVG_PROXIMITY_GEOMETRY)
      .label("Proximity Mode")
      .description("Which distances to target object to use")
      .update("rna_Modifier_update");

  srna.add_enum_flag("proximity_geometry")
      .sdna_bitflag("proximity_flags")
      .items(proximity_geometry_items)
      .default_value(MOD_WVG_PROXIMITY_GEOM_FACES)
      .label("Proximity Geometry")
      .description(
          "Use the shortest computed distance to target object's geometry "
          "as weight")
      .update("rna_Modifier_update");

  srna.add_pointer("target")
      .sdna("proximity_ob_target")
      .label("Target Object")
      .description("Object to calculate vertices distances from")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("min_dist", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1000.0)
      .precision(-1)
      .label("Lowest")
      .description("Distance mapping to weight 0.0")
      .update("rna_Modifier_update");

  srna.add_float("max_dist", PROP_DISTANCE)
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1000.0)
      .precision(-1)
      .label("Highest")
      .description("Distance mapping to weight 1.0")
      .update("rna_Modifier_update");

  srna.add_enum("falloff_type")
      .items(weightvg_proximity_falloff_type_items)
      .label("Falloff Type")
      .description("How weights are mapped to their new values")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Modifier_update");

  srna.add_bool("invert_falloff")
      .sdna("proximity_flags", MOD_WVG_PROXIMITY_INVERT_FALLOFF)
      .label("Invert Falloff")
      .description("Invert the resulting falloff weight")
      .update("rna_Modifier_update");

  srna.add_bool("normalize")
      .sdna("proximity_flags", MOD_WVG_PROXIMITY_WEIGHTS_NORMALIZE)
      .label("Normalize Weights")
      .description(
          "Normalize the resulting weights (otherwise they are only clamped within 0.0 to 1.0 "
          "range)")
      .update("rna_Modifier_update");

  srna.add_pointer("map_curve")
      .sdna("cmap_curve")
      .label("Mapping Curve")
      .description("Custom mapping curve")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  /* Common masking properties. */
  rna_def_modifier_weightvg_mask(brna,
                                 srna,
                                 "proximity_flags",
                                 MOD_WVG_PROXIMITY_INVERT_VGROUP_MASK,
                                 "rna_WeightVGProximityModifier_mask_defgrp_name_set",
                                 "rna_WeightVGProximityModifier_mask_tex_uvlayer_name_set");
}

static void rna_def_modifier_remesh(BlenderRNA *brna)
{
  static const EnumPropertyItem mode_items[] = {
      {MOD_REMESH_CENTROID, "BLOCKS", 0, "Blocks", "Output a blocky surface with no smoothing"},
      {MOD_REMESH_MASS_POINT,
       "SMOOTH",
       0,
       "Smooth",
       "Output a smooth surface with no sharp-features detection"},
      {MOD_REMESH_SHARP_FEATURES,
       "SHARP",
       0,
       "Sharp",
       "Output a surface that reproduces sharp edges and corners from the input mesh"},
      {MOD_REMESH_VOXEL,
       "VOXEL",
       0,
       "Voxel",
       "Output a mesh corresponding to the volume of the original mesh"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "RemeshModifier", "Modifier");
  srna.label("Remesh Modifier")
      .description(
          "Generate a new surface with regular topology that follows the shape of the input mesh")
      .sdna("RemeshModifierData")
      .icon(ICON_MOD_REMESH);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .items(mode_items)
      .label("Mode")
      .translation_context(BLT_I18NCONTEXT_MODIFIER)
      .update("rna_Modifier_update");

  srna.add_float("scale")
      .soft_range(0, 0.99)
      .step(0.01)
      .precision(4)
      .range(0, 0.99)
      .label("Scale")
      .description("The ratio of the largest dimension of the model over the size of the grid")
      .update("rna_Modifier_update");

  srna.add_float("threshold")
      .soft_range(0, 1)
      .step(0.1)
      .range(0, 1)
      .label("Threshold")
      .description(
          "If removing disconnected pieces, minimum size of components to preserve as a ratio "
          "of the number of polygons in the largest component")
      .update("rna_Modifier_update");

  srna.add_int("octree_depth")
      .sdna("depth")
      .range(1, 24)
      .soft_range(1, 12)
      .label("Octree Depth")
      .description("Resolution of the octree; higher values give finer details")
      .update("rna_Modifier_update");

  srna.add_float("sharpness")
      .sdna("hermite_num")
      .soft_range(0, 2)
      .step(0.1)
      .label("Sharpness")
      .description(
          "Tolerance for outliers; lower values filter noise while higher values will reproduce "
          "edges closer to the input")
      .update("rna_Modifier_update");

  /* NOTE: allow zero (which skips computation), to avoid zero clamping
   * to a small value which is likely to run out of memory, see: #130526. */
  srna.add_float("voxel_size", PROP_DISTANCE)
      .sdna("voxel_size")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0001, 2)
      .step(0.1)
      .scale_type(PROP_SCALE_LOG)
      .label("Voxel Size")
      .description(
          "Size of the voxel in object space used for volume evaluation. Lower "
          "values preserve finer details.")
      .update("rna_Modifier_update");

  srna.add_float("adaptivity")
      .sdna("adaptivity")
      .soft_range(0, 1)
      .step(0.1)
      .label("Adaptivity")
      .description(
          "Reduces the final face count by simplifying geometry where detail is not needed, "
          "generating triangles. A value greater than 0 disables Fix Poles.")
      .update("rna_Modifier_update");

  srna.add_bool("use_remove_disconnected")
      .sdna("flag", MOD_REMESH_FLOOD_FILL)
      .label("Remove Disconnected")
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth_shade")
      .sdna("flag", MOD_REMESH_SMOOTH_SHADING)
      .label("Smooth Shading")
      .description("Output faces with smooth shading rather than flat shaded")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_ocean(BlenderRNA *brna)
{
  rna::StructBuilder srna;

  static const EnumPropertyItem geometry_items[] = {
      {MOD_OCEAN_GEOM_GENERATE,
       "GENERATE",
       0,
       "Generate",
       "Generate ocean surface geometry at the specified resolution"},
      {MOD_OCEAN_GEOM_DISPLACE,
       "DISPLACE",
       0,
       "Displace",
       "Displace existing geometry according to simulation"},
#  if 0
    {MOD_OCEAN_GEOM_SIM_ONLY,
     "SIM_ONLY",
     0,
     "Sim Only",
     "Leaves geometry unchanged, but still runs simulation (to be used from texture)"},
#  endif
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem spectrum_items[] = {
      {MOD_OCEAN_SPECTRUM_PHILLIPS,
       "PHILLIPS",
       0,
       "Turbulent Ocean",
       "Use for turbulent seas with foam"},
      {MOD_OCEAN_SPECTRUM_PIERSON_MOSKOWITZ,
       "PIERSON_MOSKOWITZ",
       0,
       "Established Ocean",
       "Use for a large area, established ocean (Pierson-Moskowitz method)"},
      {MOD_OCEAN_SPECTRUM_JONSWAP,
       "JONSWAP",
       0,
       "Established Ocean (Sharp Peaks)",
       "Use for established oceans ('JONSWAP', Pierson-Moskowitz method) with peak sharpening"},
      {MOD_OCEAN_SPECTRUM_TEXEL_MARSEN_ARSLOE,
       "TEXEL_MARSEN_ARSLOE",
       0,
       "Shallow Water",
       "Use for shallow water ('JONSWAP', 'TMA' - Texel-Marsen-Arsloe method)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna = rna::add_struct(brna, "OceanModifier", "Modifier");
  srna.label("Ocean Modifier")
      .description("Simulate an ocean surface")
      .sdna("OceanModifierData")
      .icon(ICON_MOD_OCEAN);

  RNA_define_lib_overridable(true);

  srna.add_enum("geometry_mode")
      .sdna("geometry_mode")
      .items(geometry_items)
      .label("Geometry")
      .description("Method of modifying geometry")
      .update("rna_Modifier_update");

  srna.add_float("size", PROP_UNSIGNED)
      .sdna("size")
      .label("Size")
      .description("Surface scale factor (does not affect the height of the waves)")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_int("repeat_x", PROP_UNSIGNED)
      .sdna("repeat_x")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 100)
      .label("Repeat X")
      .description("Repetitions of the generated surface in X")
      .update("rna_Modifier_update");

  srna.add_int("repeat_y", PROP_UNSIGNED)
      .sdna("repeat_y")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 100)
      .label("Repeat Y")
      .description("Repetitions of the generated surface in Y")
      .update("rna_Modifier_update");

  srna.add_bool("use_normals")
      .sdna("flag", MOD_OCEAN_GENERATE_NORMALS)
      .animatable(false)
      .label("Generate Normals")
      .description(
          "Output normals for bump mapping - disabling can speed up performance if it's not "
          "needed")
      .update("rna_OceanModifier_init_update");

  srna.add_bool("use_foam")
      .sdna("flag", MOD_OCEAN_GENERATE_FOAM)
      .animatable(false)
      .label("Generate Foam")
      .description("Generate foam mask as a vertex color channel")
      .update("rna_OceanModifier_init_update");

  srna.add_bool("use_spray")
      .sdna("flag", MOD_OCEAN_GENERATE_SPRAY)
      .animatable(false)
      .label("Generate Spray Map")
      .description("Generate map of spray direction as a vertex color channel")
      .update("rna_OceanModifier_init_update");

  srna.add_bool("invert_spray")
      .sdna("flag", MOD_OCEAN_INVERT_SPRAY)
      .animatable(false)
      .label("Invert Spray")
      .description("Invert the spray direction map")
      .update("rna_OceanModifier_init_update");

  srna.add_string("spray_layer_name")
      .sdna("spraylayername")
      .animatable(false)
      .label("Spray Map")
      .description("Name of the vertex color layer used for the spray direction map")
      .update("rna_OceanModifier_init_update");

  srna.add_int("resolution", PROP_UNSIGNED)
      .sdna("resolution")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 32)
      .label("Render Resolution")
      .description("Resolution of the generated surface for rendering and baking")
      .update("rna_OceanModifier_init_update");

  srna.add_int("viewport_resolution", PROP_UNSIGNED)
      .sdna("viewport_resolution")
      .animatable(false)
      .range(1, 1024)
      .soft_range(1, 32)
      .label("Viewport Resolution")
      .description("Viewport resolution of the generated surface")
      .update("rna_OceanModifier_init_update");

  srna.add_int("spatial_size")
      .sdna("spatial_size")
      .soft_range(1, 512)
      .step(2)
      .animatable(false)
      .label("Spatial Size")
      .description(
          "Size of the simulation domain (in meters), and of the generated geometry (in BU)")
      .update("rna_OceanModifier_init_update");

  srna.add_float("wind_velocity", PROP_VELOCITY)
      .sdna("wind_velocity")
      .animatable(false)
      .label("Wind Velocity")
      .description("Wind speed")
      .update("rna_OceanModifier_init_update");

  srna.add_float("damping", PROP_FACTOR)
      .sdna("damp")
      .animatable(false)
      .label("Damping")
      .description("Damp reflected waves going in opposite direction to the wind")
      .update("rna_OceanModifier_init_update");

  srna.add_float("wave_scale_min", PROP_DISTANCE)
      .sdna("smallest_wave")
      .animatable(false)
      .range(0.0, FLT_MAX)
      .label("Smallest Wave")
      .description("Shortest allowed wavelength")
      .update("rna_OceanModifier_init_update");

  srna.add_float("wave_alignment", PROP_UNSIGNED)
      .sdna("wave_alignment")
      .animatable(false)
      .range(0.0, 1.0)
      .label("Wave Alignment")
      .description("How much the waves are aligned to each other")
      .update("rna_OceanModifier_init_update");

  srna.add_float("wave_direction", PROP_ANGLE)
      .sdna("wave_direction")
      .animatable(false)
      .label("Wave Direction")
      .description("Main direction of the waves when they are (partially) aligned")
      .update("rna_OceanModifier_init_update");

  srna.add_float("wave_scale", PROP_UNSIGNED)
      .sdna("wave_scale")
      .label("Wave Scale")
      .description("Scale of the displacement effect")
      .update("rna_Modifier_update");

  srna.add_float("depth", PROP_DISTANCE)
      .sdna("depth")
      .animatable(false)
      .label("Depth")
      .description("Depth of the solid ground below the water surface")
      .soft_range(0, 250)
      .step(1)
      .precision(-1)
      .update("rna_OceanModifier_init_update");

  srna.add_float("foam_coverage")
      .sdna("foam_coverage")
      .label("Foam Coverage")
      .description("Amount of generated foam")
      .update("rna_Modifier_update");

  srna.add_float("bake_foam_fade", PROP_UNSIGNED)
      .sdna("foam_fade")
      .animatable(false)
      .label("Foam Fade")
      .description("How much foam accumulates over time (baked ocean only)")
      .soft_range(0.0, 10.0)
      .step(1)
      .precision(-1)
      .update(0);

  srna.add_string("foam_layer_name")
      .sdna("foamlayername")
      .label("Foam Layer Name")
      .description("Name of the vertex color layer used for foam")
      .update("rna_Modifier_update");

  srna.add_float("choppiness", PROP_UNSIGNED)
      .sdna("chop_amount")
      .label("Choppiness")
      .description(
          "Choppiness of the wave's crest (adds some horizontal component to the displacement)")
      .soft_range(0.0, 4.0)
      .step(3)
      .precision(-1)
      .funcs(nullptr, "rna_OceanModifier_ocean_chop_set")
      .update("rna_Modifier_update");

  srna.add_float("time", PROP_UNSIGNED)
      .sdna("time")
      .label("Time")
      .description("Current time of the simulation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_enum("spectrum")
      .sdna("spectrum")
      .animatable(false)
      .items(spectrum_items)
      .label("Spectrum")
      .description("Spectrum to use")
      .update("rna_OceanModifier_init_update");

  srna.add_float("fetch_jonswap", PROP_UNSIGNED)
      .sdna("fetch_jonswap")
      .animatable(false)
      .range(0.0, FLT_MAX)
      .label("Fetch")
      .description(
          "This is the distance from a lee shore, "
          "called the fetch, or the distance over which the wind blows with constant velocity. "
          "Used by 'JONSWAP' and 'TMA' models.")
      .update("rna_OceanModifier_init_update");

  srna.add_float("sharpen_peak_jonswap", PROP_UNSIGNED)
      .sdna("sharpen_peak_jonswap")
      .animatable(false)
      .range(0.0, 1.0)
      .label("Sharpen Peak")
      .description("Peak sharpening for 'JONSWAP' and 'TMA' models")
      .update("rna_OceanModifier_init_update");

  srna.add_int("random_seed", PROP_UNSIGNED)
      .sdna("seed")
      .animatable(false)
      .label("Random Seed")
      .description("Seed of the random generator")
      .update("rna_OceanModifier_init_update");

  srna.add_int("frame_start", PROP_TIME)
      .sdna("bakestart")
      .animatable(false)
      .range(MINAFRAME, MAXFRAME)
      .funcs(nullptr, "rna_OceanModifier_start_frame_set")
      .label("Bake Start")
      .description("Start frame of the ocean baking")
      .update("rna_OceanModifier_init_update");

  srna.add_int("frame_end", PROP_TIME)
      .sdna("bakeend")
      .animatable(false)
      .range(MINAFRAME, MAXFRAME)
      .funcs(nullptr, "rna_OceanModifier_end_frame_set")
      .label("Bake End")
      .description("End frame of the ocean baking")
      .update("rna_OceanModifier_init_update");

  srna.add_bool("is_cached")
      .sdna("cached", 1)
      .editable(false)
      .label("Ocean is Cached")
      .description("Whether the ocean is using cached data or simulating");

  /* TODO: rename to `dirpath`. */
  srna.add_string("filepath", PROP_DIRPATH)
      .sdna("cachepath")
      .path_supports_blend_relative()
      .label("Cache Path")
      .description("Path to a folder to store external baked images");
  // .update("rna_Modifier_update")
  /* XXX how to update? */

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_skin(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SkinModifier", "Modifier");
  srna.label("Skin Modifier")
      .description("Generate Skin")
      .sdna("SkinModifierData")
      .icon(ICON_MOD_SKIN);

  RNA_define_lib_overridable(true);

  srna.add_float("branch_smoothing", PROP_FACTOR)
      .label("Branch Smoothing")
      .description("Smooth complex geometry around branches")
      .soft_range(0, 1)
      .step(1)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth_shade")
      .sdna("flag", MOD_SKIN_SMOOTH_SHADING)
      .label("Smooth Shading")
      .description("Output faces with smooth shading rather than flat shaded")
      .update("rna_Modifier_update");

  srna.add_bool("use_x_symmetry")
      .sdna("symmetry_axes", MOD_SKIN_SYMM_X)
      .label("X")
      .description("Avoid making unsymmetrical quads across the X axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_y_symmetry")
      .sdna("symmetry_axes", MOD_SKIN_SYMM_Y)
      .label("Y")
      .description("Avoid making unsymmetrical quads across the Y axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_z_symmetry")
      .sdna("symmetry_axes", MOD_SKIN_SYMM_Z)
      .label("Z")
      .description("Avoid making unsymmetrical quads across the Z axis")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_triangulate(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TriangulateModifier", "Modifier");
  srna.label("Triangulate Modifier")
      .description("Triangulate Mesh")
      .sdna("TriangulateModifierData")
      .icon(ICON_MOD_TRIANGULATE);

  RNA_define_lib_overridable(true);

  srna.add_enum("quad_method")
      .sdna("quad_method")
      .items(rna_enum_modifier_triangulate_quad_method_items)
      .label("Quad Method")
      .description("Method for splitting the quads into triangles")
      .update("rna_Modifier_update");

  srna.add_enum("ngon_method")
      .sdna("ngon_method")
      .items(rna_enum_modifier_triangulate_ngon_method_items)
      .label("N-gon Method")
      .description("Method for splitting the n-gons into triangles")
      .update("rna_Modifier_update");

  srna.add_int("min_vertices", PROP_UNSIGNED)
      .sdna("min_vertices")
      .range(4, INT_MAX)
      .label("Minimum Vertices")
      .description(
          "Triangulate only polygons with vertex count greater than or equal to this number")
      .update("rna_Modifier_update");

  srna.add_bool("keep_custom_normals")
      .sdna("flag", MOD_TRIANGULATE_KEEP_CUSTOMLOOP_NORMALS)
      .label("Keep Normals")
      .description(
          "Try to preserve custom normals.\n"
          "Warning: Depending on chosen triangulation method, "
          "shading may not be fully preserved, \"Fixed\" method usually gives the best result "
          "here")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_meshcache(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_format_type_items[] = {
      {MOD_MESHCACHE_TYPE_MDD, "MDD", 0, "MDD", ""},
      {MOD_MESHCACHE_TYPE_PC2, "PC2", 0, "PC2", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_deform_mode_items[] = {
      {MOD_MESHCACHE_DEFORM_OVERWRITE,
       "OVERWRITE",
       0,
       "Overwrite",
       "Replace vertex coordinates with cached values"},
      {MOD_MESHCACHE_DEFORM_INTEGRATE,
       "INTEGRATE",
       0,
       "Integrate",
       "Integrate deformation from this modifier's input with the mesh-cache coordinates "
       "(useful for shape keys)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_interpolation_type_items[] = {
      {MOD_MESHCACHE_INTERP_NONE, "NONE", 0, "None", ""},
      {MOD_MESHCACHE_INTERP_LINEAR, "LINEAR", 0, "Linear", ""},
      /* for cardinal we'd need to read 4x cache's */
      // {MOD_MESHCACHE_INTERP_CARDINAL, "CARDINAL", 0, "Cardinal", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_time_type_items[] = {
      /* use 'eval_frame' */
      {MOD_MESHCACHE_TIME_FRAME,
       "FRAME",
       0,
       "Frame",
       "Control playback using a frame-number "
       "(ignoring time FPS and start frame from the file)"},
      /* use 'eval_time' */
      {MOD_MESHCACHE_TIME_SECONDS, "TIME", 0, "Time", "Control playback using time in seconds"},
      /* use 'eval_factor' */
      {MOD_MESHCACHE_TIME_FACTOR,
       "FACTOR",
       0,
       "Factor",
       "Control playback using a value between 0 and 1"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_time_play_items[] = {
      {MOD_MESHCACHE_PLAY_CFEA, "SCENE", 0, "Scene", "Use the time from the scene"},
      {MOD_MESHCACHE_PLAY_EVAL, "CUSTOM", 0, "Custom", "Use the modifier's own time evaluation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MeshCacheModifier", "Modifier");
  srna.label("Cache Modifier")
      .description("Cache Mesh")
      .sdna("MeshCacheModifierData")
      .icon(ICON_MOD_MESHDEFORM); /* XXX, needs own icon */

  RNA_define_lib_overridable(true);

  srna.add_enum("cache_format")
      .sdna("type")
      .items(prop_format_type_items)
      .label("Format")
      .update("rna_Modifier_update");

  srna.add_enum("interpolation")
      .sdna("interp")
      .items(prop_interpolation_type_items)
      .label("Interpolation")
      .update("rna_Modifier_update");

  srna.add_enum("time_mode")
      .sdna("time_mode")
      .items(prop_time_type_items)
      .label("Time Mode")
      .description("Method to control playback time")
      .update("rna_Modifier_update");

  srna.add_enum("play_mode")
      .sdna("play_mode")
      .items(prop_time_play_items)
      .label("Play Mode")
      .update("rna_Modifier_update");

  srna.add_enum("deform_mode")
      .sdna("deform_mode")
      .items(prop_deform_mode_items)
      .label("Deform Mode")
      .update("rna_Modifier_update");

  srna.add_string("filepath", PROP_FILEPATH)
      .label("File Path")
      .description("Path to external displacements file")
      .path_supports_blend_relative()
      .update("rna_Modifier_update");

  srna.add_float("factor")
      .sdna("factor")
      .range(0.0f, 1.0f)
      .label("Influence")
      .description("Influence of the deformation")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description(
          "Name of the Vertex Group which determines the influence of the modifier per point")
      .funcs(nullptr, nullptr, "rna_MeshCacheModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_MESHCACHE_INVERT_VERTEX_GROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  /* -------------------------------------------------------------------- */
  /* Axis Conversion */
  srna.add_enum("forward_axis")
      .sdna("forward_axis")
      .items(rna_enum_object_axis_items)
      .label("Forward")
      .update("rna_Modifier_update");

  srna.add_enum("up_axis")
      .sdna("up_axis")
      .items(rna_enum_object_axis_items)
      .label("Up")
      .update("rna_Modifier_update");

  srna.add_bool_array("flip_axis", 3)
      .sdna_bitset("flip_axis", MOD_MESHCACHE_FLIP_AXIS_X)
      .label("Flip Axis")
      .update("rna_Modifier_update");

  /* -------------------------------------------------------------------- */
  /* For Scene time */
  srna.add_float("frame_start", PROP_TIME)
      .sdna("frame_start")
      .range(-MAXFRAME, MAXFRAME)
      .label("Frame Start")
      .description("Add this to the start frame")
      .update("rna_Modifier_update");

  srna.add_float("frame_scale")
      .sdna("frame_scale")
      .range(0.0f, 100.0f)
      .label("Frame Scale")
      .description("Evaluation time in seconds")
      .update("rna_Modifier_update");

  /* -------------------------------------------------------------------- */
  /* eval values depend on 'time_mode' */
  srna.add_float("eval_frame")
      .sdna("eval_frame")
      .range(MINFRAME, MAXFRAME)
      .label("Evaluation Frame")
      .description("The frame to evaluate (starting at 0)")
      .update("rna_Modifier_update");

  srna.add_float("eval_time")
      .sdna("eval_time")
      .range(0.0f, FLT_MAX)
      .label("Evaluation Time")
      .description("Evaluation time in seconds")
      .update("rna_Modifier_update");

  srna.add_float("eval_factor", PROP_FACTOR)
      .sdna("eval_factor")
      .range(0.0f, 1.0f)
      .label("Evaluation Factor")
      .description("Evaluation time in seconds")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_meshseqcache(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "MeshSequenceCacheModifier", "Modifier");
  srna.label("Cache Modifier")
      .description("Cache Mesh")
      .sdna("MeshSeqCacheModifierData")
      .icon(ICON_MOD_MESHDEFORM); /* XXX, needs own icon */

  RNA_define_lib_overridable(true);

  srna.add_pointer("cache_file")
      .sdna("cache_file")
      .struct_type("CacheFile")
      .label("Cache File")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_string("object_path")
      .label("Object Path")
      .description("Path to the object in the Alembic archive used to lookup geometric data")
      .update("rna_Modifier_update");

  static const EnumPropertyItem read_flag_items[] = {
      {MOD_MESHSEQ_READ_VERT, "VERT", 0, "Vertex", ""},
      {MOD_MESHSEQ_READ_POLY, "POLY", 0, "Faces", ""},
      {MOD_MESHSEQ_READ_UV, "UV", 0, "UV", ""},
      {MOD_MESHSEQ_READ_COLOR, "COLOR", 0, "Color", ""},
      {MOD_MESHSEQ_READ_ATTRIBUTES, "ATTRIBUTES", 0, "Attributes", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum_flag("read_data")
      .sdna("read_flag")
      .items(read_flag_items)
      .label("Read Data")
      .description("Data to read from the cache")
      .update("rna_Modifier_update");

  srna.add_bool("use_vertex_interpolation")
      .sdna("read_flag", MOD_MESHSEQ_INTERPOLATE_VERTICES)
      .label("Vertex Interpolation")
      .description("Allow interpolation of vertex positions")
      .update("rna_Modifier_update");

  srna.add_float("velocity_scale")
      .sdna("velocity_scale")
      .range(0.0f, FLT_MAX)
      .label("Velocity Scale")
      .description(
          "Multiplier used to control the magnitude of the velocity vectors for time effects")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_laplaciandeform(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "LaplacianDeformModifier", "Modifier");
  srna.label("Laplacian Deform Modifier")
      .description("Mesh deform modifier")
      .sdna("LaplacianDeformModifierData")
      .icon(ICON_MOD_MESHDEFORM);

  RNA_define_lib_overridable(true);

  srna.add_string("vertex_group")
      .sdna("anchor_grp_name")
      .label("Anchor Weights")
      .description("Name of Vertex Group which determines Anchors")
      .funcs(nullptr, nullptr, "rna_LaplacianDeformModifier_anchor_grp_name_set");

  srna.add_int("iterations", PROP_UNSIGNED)
      .sdna("repeat")
      .soft_range(1, 50)
      .label("Repeat")
      .update("rna_Modifier_update");

  srna.add_bool("is_bind")
      .funcs("rna_LaplacianDeformModifier_is_bind_get")
      .label("Bound")
      .description("Whether geometry has been bound to anchors")
      .editable(false);

  rna::BoolPropertyBuilder prop = srna.add_bool("invert_vertex_group")
                                      .sdna("flag", MOD_LAPLACIANDEFORM_INVERT_VGROUP)
                                      .label("Invert")
                                      .description("Invert vertex group influence")
                                      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  prop.update("rna_Modifier_update");
}

static void rna_def_modifier_weld(BlenderRNA *brna)
{
  static const EnumPropertyItem mode_items[] = {
      {MOD_WELD_MODE_ALL, "ALL", 0, "All", "Full merge by distance"},
      {MOD_WELD_MODE_CONNECTED, "CONNECTED", 0, "Connected", "Only merge along the edges"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "WeldModifier", "Modifier");
  srna.label("Weld Modifier")
      .description("Weld modifier")
      .sdna("WeldModifierData")
      .icon(ICON_AUTOMERGE_OFF);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .items(mode_items)
      .label("Mode")
      .description("Mode defines the merge rule")
      .update("rna_Modifier_update");

  srna.add_float("merge_threshold", PROP_DISTANCE)
      .sdna("merge_dist")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .step(0.001)
      .precision(6)
      .label("Merge Distance")
      .description("Limit below which to merge vertices")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for selecting the affected areas")
      .funcs(nullptr, nullptr, "rna_WeldModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_WELD_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("loose_edges")
      .sdna("flag", MOD_WELD_LOOSE_EDGES)
      .label("Only Loose Edges")
      .description("Collapse edges without faces, cloth sewing edges")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_wireframe(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WireframeModifier", "Modifier");
  srna.label("Wireframe Modifier")
      .description("Wireframe effect modifier")
      .sdna("WireframeModifierData")
      .icon(ICON_MOD_WIREFRAME);

  RNA_define_lib_overridable(true);

  srna.add_float("thickness", PROP_DISTANCE)
      .sdna("offset")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.01)
      .precision(4)
      .label("Thickness")
      .description("Thickness factor")
      .update("rna_Modifier_update");

  srna.add_float("thickness_vertex_group", PROP_FACTOR)
      .sdna("offset_fac_vg")
      .range(0.0, 1.0)
      .step(0.1)
      .label("Vertex Group Factor")
      .description("Thickness factor to use for zero vertex group influence")
      .update("rna_Modifier_update");

  srna.add_float("offset", PROP_FACTOR)
      .sdna("offset_fac")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1, 1)
      .step(0.1)
      .precision(4)
      .label("Offset")
      .description("Offset the thickness from the center")
      .update("rna_Modifier_update");

  srna.add_bool("use_replace")
      .sdna("flag", MOD_WIREFRAME_REPLACE)
      .label("Replace")
      .description("Remove original geometry")
      .update("rna_Modifier_update");

  srna.add_bool("use_boundary")
      .sdna("flag", MOD_WIREFRAME_BOUNDARY)
      .label("Boundary")
      .description("Support face boundaries")
      .update("rna_Modifier_update");

  srna.add_bool("use_even_offset")
      .sdna("flag", MOD_WIREFRAME_OFS_EVEN)
      .label("Offset Even")
      .description("Scale the offset to give more even thickness")
      .update("rna_Modifier_update");

  srna.add_bool("use_relative_offset")
      .sdna("flag", MOD_WIREFRAME_OFS_RELATIVE)
      .label("Offset Relative")
      .description("Scale the offset by surrounding geometry")
      .update("rna_Modifier_update");

  srna.add_bool("use_crease")
      .sdna("flag", MOD_WIREFRAME_CREASE)
      .label("Offset Relative")
      .description("Crease hub edges for improved subdivision surface")
      .update("rna_Modifier_update");

  srna.add_float("crease_weight")
      .sdna("crease_weight")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1)
      .precision(1)
      .label("Weight")
      .description("Crease weight (if active)")
      .update("rna_Modifier_update");

  srna.add_int("material_offset")
      .sdna("mat_ofs")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Material Offset")
      .description("Offset material index of generated faces")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for selecting the affected areas")
      .funcs(nullptr, nullptr, "rna_WireframeModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_WIREFRAME_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_datatransfer(BlenderRNA *brna)
{
  static const EnumPropertyItem DT_layer_vert_items[] = {
      {DT_TYPE_MDEFORMVERT,
       "VGROUP_WEIGHTS",
       0,
       "Vertex Groups",
       "Transfer active or all vertex groups"},
      {DT_TYPE_BWEIGHT_VERT, "BEVEL_WEIGHT_VERT", 0, "Bevel Weight", "Transfer bevel weights"},
      {DT_TYPE_MPROPCOL_VERT | DT_TYPE_MLOOPCOL_VERT,
       "COLOR_VERTEX",
       0,
       "Colors",
       "Transfer color attributes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem DT_layer_edge_items[] = {
      {DT_TYPE_SHARP_EDGE, "SHARP_EDGE", 0, "Sharp", "Transfer sharp mark"},
      {DT_TYPE_SEAM, "SEAM", 0, "UV Seam", "Transfer UV seam mark"},
      {DT_TYPE_CREASE, "CREASE", 0, "Crease", "Transfer subdivision crease values"},
      {DT_TYPE_BWEIGHT_EDGE, "BEVEL_WEIGHT_EDGE", 0, "Bevel Weight", "Transfer bevel weights"},
      {DT_TYPE_FREESTYLE_EDGE, "FREESTYLE_EDGE", 0, "Freestyle", "Transfer Freestyle edge mark"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem DT_layer_loop_items[] = {
      {DT_TYPE_LNOR, "CUSTOM_NORMAL", 0, "Custom Normals", "Transfer custom normals"},
      {DT_TYPE_MPROPCOL_LOOP | DT_TYPE_MLOOPCOL_LOOP,
       "COLOR_CORNER",
       0,
       "Colors",
       "Transfer color attributes"},
      {DT_TYPE_UV, "UV", 0, "UVs", "Transfer UV layers"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem DT_layer_poly_items[] = {
      {DT_TYPE_SHARP_FACE, "SMOOTH", 0, "Smooth", "Transfer flat/smooth mark"},
      {DT_TYPE_FREESTYLE_FACE,
       "FREESTYLE_FACE",
       0,
       "Freestyle Mark",
       "Transfer Freestyle face mark"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "DataTransferModifier", "Modifier");
  srna.label("Data Transfer Modifier")
      .description("Modifier transferring some data from a source mesh")
      .sdna("DataTransferModifierData")
      .icon(ICON_MOD_DATA_TRANSFER);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .sdna("ob_source")
      .label("Source Object")
      .description("Object to transfer data from")
      .editable()
      .id_self_check()
      .funcs(nullptr, "rna_DataTransferModifier_ob_source_set", nullptr, "rna_Mesh_object_poll")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_object_transform")
      .label("Object Transform")
      .description("Evaluate source and destination meshes in global space")
      .default_value(true)
      .sdna("flags", MOD_DATATRANSFER_OBSRC_TRANSFORM)
      .update("rna_Modifier_update");

  /* Generic, UI-only data types toggles. */
  srna.add_bool("use_vert_data")
      .label("Vertex Data")
      .description("Enable vertex data transfer")
      .sdna("flags", MOD_DATATRANSFER_USE_VERT)
      .update("rna_DataTransferModifier_use_data_update");

  srna.add_bool("use_edge_data")
      .label("Edge Data")
      .description("Enable edge data transfer")
      .sdna("flags", MOD_DATATRANSFER_USE_EDGE)
      .update("rna_DataTransferModifier_use_data_update");

  srna.add_bool("use_loop_data")
      .label("Face Corner Data")
      .description("Enable face corner data transfer")
      .sdna("flags", MOD_DATATRANSFER_USE_LOOP)
      .update("rna_DataTransferModifier_use_data_update");

  srna.add_bool("use_poly_data")
      .label("Face Data")
      .description("Enable face data transfer")
      .sdna("flags", MOD_DATATRANSFER_USE_POLY)
      .update("rna_DataTransferModifier_use_data_update");

  /* Actual data types selection. */
  srna.add_enum_flag("data_types_verts")
      .label("Vertex Data Types")
      .description("Which vertex data layers to transfer")
      .items(DT_layer_vert_items)
      .sdna_bitflag("data_types")
      .update("rna_DataTransferModifier_data_types_update");

  srna.add_enum_flag("data_types_edges")
      .label("Edge Data Types")
      .description("Which edge data layers to transfer")
      .items(DT_layer_edge_items)
      .sdna_bitflag("data_types")
      .update("rna_DataTransferModifier_data_types_update");

  srna.add_enum_flag("data_types_loops")
      .label("Face Corner Data Types")
      .description("Which face corner data layers to transfer")
      .items(DT_layer_loop_items)
      .sdna_bitflag("data_types")
      .update("rna_DataTransferModifier_data_types_update");

  srna.add_enum_flag("data_types_polys")
      .label("Poly Data Types")
      .description("Which face data layers to transfer")
      .items(DT_layer_poly_items)
      .sdna_bitflag("data_types")
      .update("rna_DataTransferModifier_data_types_update");

  /* Mapping methods. */
  srna.add_enum("vert_mapping")
      .label("Vertex Mapping")
      .description("Method used to map source vertices to destination ones")
      .items(rna_enum_dt_method_vertex_items)
      .default_value(MREMAP_MODE_VERT_NEAREST)
      .sdna("vmap_mode")
      .update("rna_Modifier_update");

  srna.add_enum("edge_mapping")
      .label("Edge Mapping")
      .description("Method used to map source edges to destination ones")
      .items(rna_enum_dt_method_edge_items)
      .default_value(MREMAP_MODE_EDGE_NEAREST)
      .sdna("emap_mode")
      .update("rna_Modifier_update");

  srna.add_enum("loop_mapping")
      .label("Face Corner Mapping")
      .description("Method used to map source faces' corners to destination ones")
      .items(rna_enum_dt_method_loop_items)
      .default_value(MREMAP_MODE_LOOP_NEAREST_POLYNOR)
      .sdna("lmap_mode")
      .update("rna_Modifier_update");

  srna.add_enum("poly_mapping")
      .label("Face Mapping")
      .description("Method used to map source faces to destination ones")
      .items(rna_enum_dt_method_poly_items)
      .default_value(MREMAP_MODE_POLY_NEAREST)
      .sdna("pmap_mode")
      .update("rna_Modifier_update");

  /* Mapping options and filtering. */
  srna.add_bool("use_max_distance")
      .label("Only Neighbor Geometry")
      .description("Source elements must be closer than given distance from destination one")
      .sdna("flags", MOD_DATATRANSFER_MAP_MAXDIST)
      .update("rna_Modifier_update");

  srna.add_float("max_distance")
      .label("Max Distance")
      .description(
          "Maximum allowed distance between source and destination element, for non-topology "
          "mappings")
      .default_value(1.0f)
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 100.0f)
      .step(1)
      .sdna("map_max_distance")
      .subtype(PROP_DISTANCE)
      .update("rna_Modifier_update");

  srna.add_float("ray_radius")
      .label("Ray Radius")
      .description("'Width' of rays (especially useful when raycasting against vertices or edges)")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 10.0f)
      .step(1)
      .sdna("map_ray_radius")
      .subtype(PROP_DISTANCE)
      .update("rna_Modifier_update");

  srna.add_float("islands_precision")
      .label("Islands Precision")
      .description(
          "Factor controlling precision of islands handling "
          "(typically, 0.1 should be enough, higher values can make things really slow)")
      .range(0.0f, 1.0f)
      .step(1)
      .subtype(PROP_DISTANCE)
      .update("rna_Modifier_update");

  /* How to handle multi-layers types of data. */
  srna.add_enum("layers_vgroup_select_src")
      .label("Source Layers Selection")
      .description("Which layers to transfer, in case of multi-layers types")
      .items(rna_enum_dt_layers_select_src_items)
      .default_value(DT_LAYERS_ALL_SRC)
      .sdna("layers_select_src[DT_MULTILAYER_INDEX_MDEFORMVERT]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_src_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_vcol_vert_select_src")
      .label("Source Layers Selection")
      .description("Which layers to transfer, in case of multi-layers types")
      .items(rna_enum_dt_layers_select_src_items)
      .default_value(DT_LAYERS_ALL_SRC)
      .sdna("layers_select_src[DT_MULTILAYER_INDEX_VCOL_VERT]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_src_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_vcol_loop_select_src")
      .label("Source Layers Selection")
      .description("Which layers to transfer, in case of multi-layers types")
      .items(rna_enum_dt_layers_select_src_items)
      .default_value(DT_LAYERS_ALL_SRC)
      .sdna("layers_select_src[DT_MULTILAYER_INDEX_VCOL_LOOP]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_src_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_uv_select_src")
      .label("Source Layers Selection")
      .description("Which layers to transfer, in case of multi-layers types")
      .items(rna_enum_dt_layers_select_src_items)
      .default_value(DT_LAYERS_ALL_SRC)
      .sdna("layers_select_src[DT_MULTILAYER_INDEX_UV]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_src_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_vgroup_select_dst")
      .label("Destination Layers Matching")
      .description("How to match source and destination layers")
      .items(rna_enum_dt_layers_select_dst_items)
      .default_value(DT_LAYERS_NAME_DST)
      .sdna("layers_select_dst[DT_MULTILAYER_INDEX_MDEFORMVERT]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_dst_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_vcol_vert_select_dst")
      .label("Destination Layers Matching")
      .description("How to match source and destination layers")
      .items(rna_enum_dt_layers_select_dst_items)
      .default_value(DT_LAYERS_NAME_DST)
      .sdna("layers_select_dst[DT_MULTILAYER_INDEX_VCOL_VERT]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_dst_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_vcol_loop_select_dst")
      .label("Destination Layers Matching")
      .description("How to match source and destination layers")
      .items(rna_enum_dt_layers_select_dst_items)
      .default_value(DT_LAYERS_NAME_DST)
      .sdna("layers_select_dst[DT_MULTILAYER_INDEX_VCOL_LOOP]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_dst_itemf")
      .update("rna_Modifier_update");

  srna.add_enum("layers_uv_select_dst")
      .label("Destination Layers Matching")
      .description("How to match source and destination layers")
      .items(rna_enum_dt_layers_select_dst_items)
      .default_value(DT_LAYERS_NAME_DST)
      .sdna("layers_select_dst[DT_MULTILAYER_INDEX_UV]")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_layers_select_dst_itemf")
      .update("rna_Modifier_update");

  /* Mix stuff */
  srna.add_enum("mix_mode")
      .label("Mix Mode")
      .description("How to affect destination elements with source values")
      .items(rna_enum_dt_mix_mode_items)
      .default_value(CDT_MIX_TRANSFER)
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_mix_mode_itemf")
      .update("rna_Modifier_update");

  srna.add_float("mix_factor", PROP_FACTOR)
      .label("Mix Factor")
      .description(
          "Factor to use when applying data to destination (exact behavior depends on mix mode, "
          "multiplied with weights from vertex group when defined)")
      .range(0.0f, 1.0f)
      .step(1)
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .label("Vertex Group")
      .description("Vertex group name for selecting the affected areas")
      .maxlength(MAX_VGROUP_NAME)
      .sdna("defgrp_name")
      .funcs(nullptr, nullptr, "rna_DataTransferModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .label("Invert")
      .description("Invert vertex group influence")
      .sdna("flags", MOD_DATATRANSFER_INVERT_VGROUP)
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_normaledit(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_mode_items[] = {
      {MOD_NORMALEDIT_MODE_RADIAL,
       "RADIAL",
       0,
       "Radial",
       "From an ellipsoid (shape defined by the boundbox's dimensions, target is optional)"},
      {MOD_NORMALEDIT_MODE_DIRECTIONAL,
       "DIRECTIONAL",
       0,
       "Directional",
       "Normals 'track' (point to) the target object"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem prop_mix_mode_items[] = {
      {MOD_NORMALEDIT_MIX_COPY, "COPY", 0, "Copy", "Copy new normals (overwrite existing)"},
      {MOD_NORMALEDIT_MIX_ADD, "ADD", 0, "Add", "Copy sum of new and old normals"},
      {MOD_NORMALEDIT_MIX_SUB, "SUB", 0, "Subtract", "Copy new normals minus old normals"},
      {MOD_NORMALEDIT_MIX_MUL,
       "MUL",
       0,
       "Multiply",
       "Copy product of old and new normals (not cross product)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "NormalEditModifier", "Modifier");
  srna.label("Normal Edit Modifier")
      .description("Modifier affecting/generating custom normals")
      .sdna("NormalEditModifierData")
      .icon(ICON_MOD_NORMALEDIT);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .items(prop_mode_items)
      .label("Mode")
      .description("How to affect (generate) normals")
      .update("rna_Modifier_update");

  srna.add_float_array("offset", 3)
      .label("Offset")
      .description("Offset from object's center")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100.0f, 100.0f)
      .step(1)
      .subtype(PROP_COORDS)
      .update("rna_Modifier_update");

  srna.add_enum("mix_mode")
      .items(prop_mix_mode_items)
      .label("Mix Mode")
      .description("How to mix generated normals with existing ones")
      .update("rna_Modifier_update");

  srna.add_float("mix_factor", PROP_FACTOR)
      .range(0.0, 1.0)
      .label("Mix Factor")
      .description("How much of generated normals to mix with existing ones")
      .update("rna_Modifier_update");

  srna.add_float("mix_limit", PROP_ANGLE)
      .range(0.0, DEG2RADF(180.0f))
      .label("Max Angle")
      .description("Maximum angle between old and new normals")
      .update("rna_Modifier_update");

  srna.add_bool("no_polynors_fix")
      .sdna("flag", MOD_NORMALEDIT_NO_POLYNORS_FIX)
      .default_value(false)
      .label("Lock Polygon Normals")
      .description(
          "Do not flip polygons when their normals are not consistent "
          "with their newly computed custom vertex normals")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for selecting/weighting the affected areas")
      .funcs(nullptr, nullptr, "rna_NormalEditModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_NORMALEDIT_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_pointer("target")
      .label("Target")
      .description("Target object used to affect normals")
      .funcs(nullptr, "rna_NormalEditModifier_target_set")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_direction_parallel")
      .sdna("flag", MOD_NORMALEDIT_USE_DIRECTION_PARALLEL)
      .default_value(true)
      .label("Parallel Normals")
      .description(
          "Use same direction for all normals, from origin to target's center "
          "(Directional mode only)")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_surfacedeform(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "SurfaceDeformModifier", "Modifier");
  srna.label("SurfaceDeform Modifier").sdna("SurfaceDeformModifierData").icon(ICON_MOD_MESHDEFORM);

  RNA_define_lib_overridable(true);

  srna.add_pointer("target")
      .label("Target")
      .description("Mesh object to deform with")
      .funcs(nullptr, "rna_SurfaceDeformModifier_target_set", nullptr, "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("falloff")
      .range(2.0f, 16.0f)
      .label("Interpolation Falloff")
      .description("Controls how much nearby polygons influence deformation")
      .update("rna_Modifier_update");

  srna.add_bool("is_bound")
      .funcs("rna_SurfaceDeformModifier_is_bound_get")
      .label("Bound")
      .description("Whether geometry has been bound to target mesh")
      .editable(false);

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for selecting/weighting the affected areas")
      .funcs(nullptr, nullptr, "rna_SurfaceDeformModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flags", MOD_SDEF_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_sparse_bind")
      .sdna("flags", MOD_SDEF_SPARSE_BIND)
      .animatable(false)
      .label("Sparse Bind")
      .description(
          "Only record binding data for vertices matching the vertex group at the time of bind")
      .update("rna_Modifier_update");

  srna.add_float("strength")
      .range(-100, 100)
      .precision(2)
      .label("Strength")
      .description("Strength of modifier deformations")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_weightednormal(BlenderRNA *brna)
{
  static EnumPropertyItem prop_weighting_mode_items[] = {
      {MOD_WEIGHTEDNORMAL_MODE_FACE,
       "FACE_AREA",
       0,
       "Face Area",
       "Generate face area weighted normals"},
      {MOD_WEIGHTEDNORMAL_MODE_ANGLE,
       "CORNER_ANGLE",
       0,
       "Corner Angle",
       "Generate corner angle weighted normals"},
      {MOD_WEIGHTEDNORMAL_MODE_FACE_ANGLE,
       "FACE_AREA_WITH_ANGLE",
       0,
       "Face Area & Angle",
       "Generated normals weighted by both face area and angle"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "WeightedNormalModifier", "Modifier");
  srna.label("WeightedNormal Modifier")
      .sdna("WeightedNormalModifierData")
      .icon(ICON_MOD_NORMALEDIT);

  RNA_define_lib_overridable(true);

  srna.add_int("weight")
      .range(1, 100)
      .label("Weight")
      .description(
          "Corrective factor applied to faces' weights, 50 is neutral, "
          "lower values increase weight of weak faces, "
          "higher values increase weight of strong faces")
      .update("rna_Modifier_update");

  srna.add_enum("mode")
      .items(prop_weighting_mode_items)
      .label("Weighting Mode")
      .description("Weighted vertex normal mode to use")
      .update("rna_Modifier_update");

  srna.add_float("thresh")
      .range(0, 10)
      .step(1)
      .precision(2)
      .label("Threshold")
      .description("Threshold value for different weights to be considered equal")
      .update("rna_Modifier_update");

  srna.add_bool("keep_sharp")
      .sdna("flag", MOD_WEIGHTEDNORMAL_KEEP_SHARP)
      .label("Keep Sharp")
      .description(
          "Keep sharp edges as computed for default custom normals, "
          "instead of setting a single weighted normal for each vertex")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("defgrp_name")
      .label("Vertex Group")
      .description("Vertex group name for modifying the selected areas")
      .funcs(nullptr, nullptr, "rna_WeightedNormalModifier_defgrp_name_set")
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("flag", MOD_WEIGHTEDNORMAL_INVERT_VGROUP)
      .label("Invert")
      .description("Invert vertex group influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_face_influence")
      .sdna("flag", MOD_WEIGHTEDNORMAL_FACE_INFLUENCE)
      .label("Face Influence")
      .description("Use influence of face for weighting")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_nodes_data_block(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierDataBlock");
  srna.sdna("NodesModifierDataBlock");

  RNA_define_lib_overridable(true);

  srna.add_string("id_name")
      .editable(false)
      .label("Data-Block Name")
      .description("Name that is mapped to the referenced data-block")
      .update("rna_Modifier_update");

  srna.add_string("lib_name")
      .editable(false)
      .label("Library Name")
      .description(
          "Used when the data block is not local to the current .blend file but "
          "is linked from some library")
      .update("rna_Modifier_update");

  srna.add_pointer("id")
      .struct_type("ID")
      .editable()
      .id_self_check()
      .funcs(nullptr, nullptr, "rna_NodesModifierBake_data_block_typef")
      .label("Data-Block")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("id_type")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .items(rna_enum_id_type_items)
      .animatable(false)
      .editable(false);

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_nodes_bake_data_blocks(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierBakeDataBlocks");
  srna.sdna("NodesModifierBake")
      .label("Data-Blocks")
      .description("Collection of data-blocks that can be referenced by baked data");

  srna.add_int("active_index").sdna("active_data_block");
}

static EnumPropertyItem bake_target_in_node_items[] = {
    {NODES_MODIFIER_BAKE_TARGET_INHERIT,
     "INHERIT",
     0,
     "Inherit from Modifier",
     "Use setting from the modifier"},
    {NODES_MODIFIER_BAKE_TARGET_PACKED,
     "PACKED",
     0,
     "Packed",
     "Pack the baked data into the .blend file"},
    {NODES_MODIFIER_BAKE_TARGET_DISK,
     "DISK",
     0,
     "Disk",
     "Store the baked data in a directory on disk"},
    {0, nullptr, 0, nullptr, nullptr},
};

static EnumPropertyItem bake_target_in_modifier_items[] = {
    {NODES_MODIFIER_BAKE_TARGET_PACKED,
     "PACKED",
     0,
     "Packed",
     "Pack the baked data into the .blend file"},
    {NODES_MODIFIER_BAKE_TARGET_DISK,
     "DISK",
     0,
     "Disk",
     "Store the baked data in a directory on disk"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_modifier_nodes_bake(BlenderRNA *brna)
{
  rna_def_modifier_nodes_bake_data_blocks(brna);

  static EnumPropertyItem bake_mode_items[] = {
      {NODES_MODIFIER_BAKE_MODE_ANIMATION, "ANIMATION", 0, "Animation", "Bake a frame range"},
      {NODES_MODIFIER_BAKE_MODE_STILL, "STILL", 0, "Still", "Bake a single frame"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  RNA_define_lib_overridable(true);

  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierBake");
  srna.label("Nodes Modifier Bake").path_func("rna_NodesModifierBake_path");

  srna.add_string("directory", PROP_DIRPATH)
      .path_supports_blend_relative()
      .path_supports_templates()
      .label("Directory")
      .description("Location on disk where the bake data is stored")
      .update("rna_NodesModifier_bake_update");

  srna.add_int("frame_start", PROP_TIME)
      .label("Start Frame")
      .description("Frame where the baking starts")
      .update("rna_NodesModifier_bake_update");

  srna.add_int("frame_end", PROP_TIME)
      .label("End Frame")
      .description("Frame where the baking ends")
      .update("rna_NodesModifier_bake_update");

  srna.add_bool("use_custom_simulation_frame_range")
      .sdna("flag", NODES_MODIFIER_BAKE_CUSTOM_SIMULATION_FRAME_RANGE)
      .label("Custom Simulation Frame Range")
      .description("Override the simulation frame range from the scene")
      .update("rna_NodesModifier_bake_update");

  srna.add_bool("use_custom_path")
      .sdna("flag", NODES_MODIFIER_BAKE_CUSTOM_PATH)
      .label("Custom Path")
      .description("Specify a path where the baked data should be stored manually")
      .update("rna_NodesModifier_bake_update");

  srna.add_enum("bake_target")
      .items(bake_target_in_node_items)
      .label("Bake Target")
      .description("Where to store the baked data")
      .translation_context(BLT_I18NCONTEXT_ID_CACHEFILE)
      .update("rna_NodesModifier_bake_update");

  srna.add_enum("bake_mode")
      .items(bake_mode_items)
      .label("Bake Mode")
      .update("rna_NodesModifier_bake_update");

  srna.add_int("bake_id")
      .label("Bake ID")
      .description(
          "Identifier for this bake which remains unchanged even when the bake "
          "node is renamed, grouped or ungrouped")
      .sdna("id")
      .editable(false);

  srna.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description(
          "Bake node or simulation output node that corresponds to this bake. "
          "This node may be deeply nested in the modifier node group. It can be "
          "none in some cases like missing linked data blocks.")
      .funcs("rna_NodesModifierBake_node_get");

  srna.add_collection("data_blocks")
      .struct_type("NodesModifierDataBlock")
      .sdna("data_blocks", "data_blocks_num")
      .srna("NodesModifierBakeDataBlocks")
      .overridable_library(false);

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_nodes_bakes(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierBakes");
  srna.sdna("NodesModifierData").label("Bakes").description("Bake data for every bake node");
}

static void rna_def_modifier_nodes_warning(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierWarning");
  srna.label("Nodes Modifier Warning")
      .description("Warning created during evaluation of a geometry nodes modifier");

  srna.add_string("message").label("Message").description(nullptr).editable(false).funcs(
      "rna_NodesModifierWarning_message_get", "rna_NodesModifierWarning_message_length");

  srna.add_enum("type")
      .label("Type")
      .description(nullptr)
      .editable(false)
      .items(rna_enum_node_warning_type_items)
      .funcs("rna_NodesModifierWarning_type_get");
}

static void rna_def_modifier_nodes_properties(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifierProperties");
  srna.label("Geometry Nodes Modifier Properties")
      .refine_func("rna_NodesModifierProperties_refine")
      .system_idprops_func("rna_Modifier_idprops")
      .path_func("rna_NodesModifierProperties_path");

  srna = rna::add_struct(brna, "NodesModifierPropertiesEmpty");
  srna.label("Geometry Nodes Modifier Empty Properties")
      .system_idprops_func("rna_Modifier_idprops")
      .path_func("rna_NodesModifierProperties_path");
}

static void rna_def_modifier_nodes(BlenderRNA *brna)
{
  rna_def_modifier_nodes_data_block(brna);

  rna_def_modifier_nodes_bake(brna);
  rna_def_modifier_nodes_bakes(brna);

  rna_def_modifier_nodes_warning(brna);

  rna_def_modifier_nodes_properties(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "NodesModifier", "Modifier");
  srna.label("Nodes Modifier").sdna("NodesModifierData").icon(ICON_GEOMETRY_NODES);

  RNA_define_lib_overridable(true);

  srna.add_pointer("node_group")
      .label("Node Group")
      .description("Node group that controls what this modifier does")
      .funcs(nullptr, nullptr, nullptr, "rna_NodesModifier_node_group_poll")
      .editable()
      .update("rna_NodesModifier_node_group_update");

  srna.add_string("bake_directory", PROP_DIRPATH)
      .path_supports_blend_relative()
      .path_supports_templates()
      .label("Simulation Bake Directory")
      .description("Location on disk where the bake data is stored")
      .update("rna_NodesModifier_bake_update");

  srna.add_enum("bake_target")
      .items(bake_target_in_modifier_items)
      .label("Bake Target")
      .description("Where to store the baked data")
      .translation_context(BLT_I18NCONTEXT_ID_CACHEFILE)
      .update("rna_NodesModifier_bake_update");

  srna.add_collection("bakes")
      .struct_type("NodesModifierBake")
      .label("Bakes")
      .description("All potential bakes, as defined by the assigned Geometry Nodes")
      .sdna("bakes", "bakes_num")
      .srna("NodesModifierBakes")
      .override_funcs(
          "rna_NodesModifierBake_override_diff", nullptr, "rna_NodesModifierBake_override_apply");

  srna.add_bool("show_group_selector")
      .sdna_negative("flag", NODES_MODIFIER_HIDE_DATABLOCK_SELECTOR)
      .label("Show Node Group")
      .no_deg_update()
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("show_manage_panel")
      .sdna_negative("flag", NODES_MODIFIER_HIDE_MANAGE_PANEL)
      .label("Show Manage Panel")
      .no_deg_update()
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_collection("node_warnings")
      .funcs("rna_NodesModifier_node_warnings_iterator_begin",
             "rna_NodesModifier_node_warnings_iterator_next",
             nullptr,
             "rna_NodesModifier_node_warnings_iterator_get",
             "rna_NodesModifier_node_warnings_length")
      .struct_type("NodesModifierWarning")
      .override_no_comparison()
      .overridable_library(false);

  rna::FunctionBuilder func = srna.add_function("is_input_visible",
                                                "rna_NodesModifier_is_input_visible");
  func.use_reports().self_as_rna().description(
      "Check whether an input is currently visible based on modifier settings.");
  func.add_string("identifier")
      .label("")
      .description("The identifier of the input")
      .default_value("Identifier")
      .required();
  func.add_bool("result").label("Result").function_return();

  func = srna.add_function("is_input_used", "rna_NodesModifier_is_input_used");
  func.use_reports().self_as_rna().description(
      "Check whether an input is currently used based on modifier settings.");
  func.add_string("identifier")
      .label("")
      .description("The identifier of the input")
      .default_value("Identifier")
      .required();
  func.add_bool("result").label("Result").function_return();

  rna_def_modifier_panel_open_prop(
      srna, "open_output_attributes_panel", NODES_MODIFIER_PANEL_OUTPUT_ATTRIBUTES);
  rna_def_modifier_panel_open_prop(srna, "open_manage_panel", NODES_MODIFIER_PANEL_MANAGE);
  rna_def_modifier_panel_open_prop(srna, "open_bake_panel", NODES_MODIFIER_PANEL_BAKE);
  rna_def_modifier_panel_open_prop(
      srna, "open_named_attributes_panel", NODES_MODIFIER_PANEL_NAMED_ATTRIBUTES);
  rna_def_modifier_panel_open_prop(
      srna, "open_bake_data_blocks_panel", NODES_MODIFIER_PANEL_BAKE_DATA_BLOCKS);
  rna_def_modifier_panel_open_prop(srna, "open_warnings_panel", NODES_MODIFIER_PANEL_WARNINGS);

  srna.add_pointer("properties")
      .struct_type("NodesModifierProperties")
      .label("Properties")
      .funcs("rna_NodesModifierProperties_get");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_mesh_to_volume(BlenderRNA *brna)
{
  static EnumPropertyItem resolution_mode_items[] = {
      {MESH_TO_VOLUME_RESOLUTION_MODE_VOXEL_AMOUNT,
       "VOXEL_AMOUNT",
       0,
       "Voxel Amount",
       "Desired number of voxels along one axis"},
      {MESH_TO_VOLUME_RESOLUTION_MODE_VOXEL_SIZE,
       "VOXEL_SIZE",
       0,
       "Voxel Size",
       "Desired voxel side length"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "MeshToVolumeModifier", "Modifier");
  srna.label("Mesh to Volume Modifier")
      .sdna("MeshToVolumeModifierData")
      .icon(ICON_VOLUME_DATA); /* TODO: Use correct icon. */

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Object")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_enum("resolution_mode")
      .items(resolution_mode_items)
      .label("Resolution Mode")
      .description("Mode for how the desired voxel size is specified")
      .update("rna_Modifier_update");

  /* NOTE: allow zero (which skips computation), to avoid zero clamping
   * to a small value which is likely to run out of memory, see: #130526. */
  srna.add_float("voxel_size")
      .label("Voxel Size")
      .description("Smaller values result in a higher resolution output")
      .range(0.0, FLT_MAX)
      .step(0.01)
      .precision(4)
      .update("rna_Modifier_update");

  srna.add_int("voxel_amount")
      .label("Voxel Amount")
      .description("Approximate number of voxels along one axis")
      .range(0, INT_MAX)
      .update("rna_Modifier_update");

  srna.add_float("interior_band_width")
      .label("Interior Band Width")
      .description("Width of the gradient inside of the mesh")
      .range(0.0, FLT_MAX)
      .update("rna_Modifier_update");

  srna.add_float("density")
      .label("Density")
      .description("Density of the new volume")
      .range(0.0, FLT_MAX)
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_volume_displace(BlenderRNA *brna)
{
  static const EnumPropertyItem prop_texture_map_mode_items[] = {
      {MOD_VOLUME_DISPLACE_MAP_LOCAL,
       "LOCAL",
       0,
       "Local",
       "Use the local coordinate system for the texture coordinates"},
      {MOD_VOLUME_DISPLACE_MAP_GLOBAL,
       "GLOBAL",
       0,
       "Global",
       "Use the global coordinate system for the texture coordinates"},
      {MOD_VOLUME_DISPLACE_MAP_OBJECT,
       "OBJECT",
       0,
       "Object",
       "Use the linked object's local coordinate system for the texture coordinates"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VolumeDisplaceModifier", "Modifier");
  srna.label("Volume Displace Modifier")
      .sdna("VolumeDisplaceModifierData")
      .icon(ICON_VOLUME_DATA); /* TODO: Use correct icon. */

  RNA_define_lib_overridable(true);

  srna.add_float("strength")
      .label("Strength")
      .description("Strength of the displacement")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(0.1)
      .precision(4)
      .update("rna_Modifier_update");

  srna.add_pointer("texture").label("Texture").editable().update("rna_Modifier_dependency_update");

  srna.add_enum("texture_map_mode")
      .items(prop_texture_map_mode_items)
      .label("Texture Mapping Mode")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("texture_map_object")
      .label("Object")
      .description("Object to use for texture mapping")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float_array("texture_mid_level", 3, PROP_XYZ)
      .label("Texture Mid Level")
      .description("Subtracted from the texture color to get a displacement vector")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .precision(5)
      .update("rna_Modifier_update");

  srna.add_float("texture_sample_radius", PROP_FACTOR)
      .label("Texture Sample Radius")
      .description("Smaller values result in better performance but might cut off the volume")
      .range(0.0f, FLT_MAX)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .precision(5)
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_volume_to_mesh(BlenderRNA *brna)
{
  static EnumPropertyItem resolution_mode_items[] = {
      {VOLUME_TO_MESH_RESOLUTION_MODE_GRID,
       "GRID",
       0,
       "Grid",
       "Use resolution of the volume grid"},
      {VOLUME_TO_MESH_RESOLUTION_MODE_VOXEL_AMOUNT,
       "VOXEL_AMOUNT",
       0,
       "Voxel Amount",
       "Desired number of voxels along one axis"},
      {VOLUME_TO_MESH_RESOLUTION_MODE_VOXEL_SIZE,
       "VOXEL_SIZE",
       0,
       "Voxel Size",
       "Desired voxel side length"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "VolumeToMeshModifier", "Modifier");
  srna.label("Volume to Mesh Modifier")
      .sdna("VolumeToMeshModifierData")
      .icon(ICON_VOLUME_DATA); /* TODO: Use correct icon. */

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Object")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("threshold")
      .label("Threshold")
      .description("Voxels with a larger value are inside the generated mesh")
      .range(0.0f, FLT_MAX)
      .soft_range(0.001f, 1.0f)
      .step(0.1f)
      .precision(5)
      .update("rna_Modifier_update");

  srna.add_float("adaptivity")
      .label("Adaptivity")
      .description(
          "Reduces the final face count by simplifying geometry where detail is not needed")
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth_shade")
      .sdna("flag", VOLUME_TO_MESH_USE_SMOOTH_SHADE)
      .label("Smooth Shading")
      .description("Output faces with smooth shading rather than flat shaded")
      .update("rna_Modifier_update");

  srna.add_string("grid_name")
      .label("Grid Name")
      .description("Grid in the volume object that is converted to a mesh")
      .update("rna_Modifier_update");

  srna.add_enum("resolution_mode")
      .items(resolution_mode_items)
      .label("Resolution Mode")
      .description("Mode for how the desired voxel size is specified")
      .update("rna_Modifier_update");

  /* NOTE: allow zero (which skips computation), to avoid zero clamping
   * to a small value which is likely to run out of memory, see: #130526. */
  srna.add_float("voxel_size")
      .label("Voxel Size")
      .description("Smaller values result in a higher resolution output")
      .range(0.0, FLT_MAX)
      .step(0.01)
      .precision(4)
      .update("rna_Modifier_update");

  srna.add_int("voxel_amount")
      .label("Voxel Amount")
      .description("Approximate number of voxels along one axis")
      .range(0, INT_MAX)
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_layer_filter(rna::StructBuilder srna)
{
  srna.add_string("tree_node_filter")
      .sdna("influence.layer_name")
      .label("Layer")
      .description("Layer name")
      .update("rna_Modifier_update");

  srna.add_bool("use_layer_pass_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_USE_LAYER_PASS_FILTER)
      .label("Use Layer Pass")
      .description("Use layer pass filter")
      .update("rna_Modifier_update");

  srna.add_int("layer_pass_filter")
      .sdna("influence.layer_pass")
      .range(0, 100)
      .label("Layer Pass")
      .description("Layer pass filter")
      .update("rna_Modifier_update");

  srna.add_bool("invert_layer_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_INVERT_LAYER_FILTER)
      .label("Invert Layer")
      .description("Invert layer filter")
      .update("rna_Modifier_update");

  srna.add_bool("invert_layer_pass_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_INVERT_LAYER_PASS_FILTER)
      .label("Invert Layer Pass")
      .description("Invert layer pass filter")
      .update("rna_Modifier_update");

  srna.add_bool("use_layer_group_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_USE_LAYER_GROUP_FILTER)
      .label("Layer Group")
      .description("Filter by layer group name")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_material_filter(rna::StructBuilder srna,
                                                           const char *material_set_fn)
{
  srna.add_pointer("material_filter")
      .sdna("influence.material")
      .editable()
      .funcs(nullptr, material_set_fn, nullptr, "rna_GreasePencilModifier_material_poll")
      .label("Material")
      .description("Material used for filtering")
      .update("rna_Modifier_update");

  srna.add_bool("use_material_pass_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_USE_MATERIAL_PASS_FILTER)
      .label("Use Material Pass")
      .description("Use material pass filter")
      .update("rna_Modifier_update");

  srna.add_int("material_pass_filter")
      .sdna("influence.material_pass")
      .range(0, 100)
      .label("Material Pass")
      .description("Material pass")
      .update("rna_Modifier_update");

  srna.add_bool("invert_material_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_INVERT_MATERIAL_FILTER)
      .label("Invert Material")
      .description("Invert material filter")
      .update("rna_Modifier_update");

  srna.add_bool("invert_material_pass_filter")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_INVERT_MATERIAL_PASS_FILTER)
      .label("Invert Material Pass")
      .description("Invert material pass filter")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_vertex_group(rna::StructBuilder srna,
                                                        const char *vertex_group_name_set_fn)
{
  srna.add_string("vertex_group_name")
      .sdna("influence.vertex_group_name")
      .label("Vertex Group")
      .description("Vertex group name for modulating the deform")
      .funcs(nullptr, nullptr, vertex_group_name_set_fn)
      .update("rna_Modifier_update");

  srna.add_bool("invert_vertex_group")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_INVERT_VERTEX_GROUP)
      .label("Invert Vertex Group")
      .description("Invert vertex group weights")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_custom_curve(rna::StructBuilder srna)
{
  srna.add_bool("use_custom_curve")
      .sdna("influence.flag", GREASE_PENCIL_INFLUENCE_USE_CUSTOM_CURVE)
      .label("Use Custom Curve")
      .description("Use a custom curve to define a factor along the strokes")
      .update("rna_Modifier_update");

  srna.add_pointer("custom_curve")
      .sdna("influence.custom_curve")
      .label("Curve")
      .description("Custom curve to apply effect")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_opacity(BlenderRNA *brna)
{
  static const EnumPropertyItem color_mode_items[] = {
      {MOD_GREASE_PENCIL_COLOR_BOTH, "BOTH", 0, "Stroke & Fill", "Modify fill and stroke colors"},
      {MOD_GREASE_PENCIL_COLOR_STROKE, "STROKE", 0, "Stroke", "Modify stroke color only"},
      {MOD_GREASE_PENCIL_COLOR_FILL, "FILL", 0, "Fill", "Modify fill color only"},
      {MOD_GREASE_PENCIL_COLOR_HARDNESS, "HARDNESS", 0, "Hardness", "Modify stroke hardness"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilOpacityModifier", "Modifier");
  srna.label("Grease Pencil Opacity Modifier")
      .sdna("GreasePencilOpacityModifierData")
      .icon(ICON_MOD_OPACITY);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilOpacityModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilOpacityModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_enum("color_mode")
      .items(color_mode_items)
      .label("Mode")
      .description("Attributes to modify")
      .update("rna_Modifier_update");

  srna.add_float("color_factor")
      .sdna("color_factor")
      .soft_range(0, 2.0)
      .step(0.1)
      .precision(2)
      .funcs(nullptr,
             "rna_GreasePencilOpacityModifier_opacity_factor_max_set",
             "rna_GreasePencilOpacityModifier_opacity_factor_range")
      .label("Opacity Factor")
      .description("Factor of opacity")
      .update("rna_Modifier_update");

  srna.add_float("hardness_factor")
      .sdna("hardness_factor")
      .range(0.0, FLT_MAX)
      .step(0.1)
      .precision(2)
      .label("Hardness Factor")
      .description("Factor of stroke hardness")
      .update("rna_Modifier_update");

  srna.add_bool("use_weight_as_factor")
      .sdna("flag", MOD_GREASE_PENCIL_OPACITY_USE_WEIGHT_AS_FACTOR)
      .label("Use Weight as Factor")
      .description("Use vertex group weight as factor instead of influence")
      .update("rna_Modifier_update");

  srna.add_bool("use_uniform_opacity")
      .sdna("flag", MOD_GREASE_PENCIL_OPACITY_USE_UNIFORM_OPACITY)
      .label("Uniform Opacity")
      .description("Replace the stroke opacity instead of modulating each point")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_subdiv(BlenderRNA *brna)
{
  static const EnumPropertyItem subdivision_type_items[] = {
      {MOD_GREASE_PENCIL_SUBDIV_CATMULL, "CATMULL_CLARK", 0, "Catmull-Clark", ""},
      {MOD_GREASE_PENCIL_SUBDIV_SIMPLE, "SIMPLE", 0, "Simple", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilSubdivModifier", "Modifier");
  srna.label("Subdivision Modifier")
      .description("Subdivide Stroke modifier")
      .sdna("GreasePencilSubdivModifierData")
      .icon(ICON_MOD_SUBSURF);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilSubdivModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_int("level")
      .sdna("level")
      .range(0, 16)
      .soft_range(0, 6)
      .label("Level")
      .description("Level of subdivision")
      .update("rna_Modifier_update");

  srna.add_enum("subdivision_type")
      .sdna("type")
      .items(subdivision_type_items)
      .label("Subdivision Type")
      .description("Select type of subdivision algorithm")
      .update("rna_Modifier_update")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_color(BlenderRNA *brna)
{
  static const EnumPropertyItem color_mode_items[] = {
      {MOD_GREASE_PENCIL_COLOR_BOTH, "BOTH", 0, "Stroke & Fill", "Modify fill and stroke colors"},
      {MOD_GREASE_PENCIL_COLOR_STROKE, "STROKE", 0, "Stroke", "Modify stroke color only"},
      {MOD_GREASE_PENCIL_COLOR_FILL, "FILL", 0, "Fill", "Modify fill color only"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilColorModifier", "Modifier");
  srna.label("Grease Pencil Color Modifier")
      .sdna("GreasePencilColorModifierData")
      .icon(ICON_MOD_HUE_SATURATION);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilColorModifier_material_filter_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_enum("color_mode")
      .items(color_mode_items)
      .label("Mode")
      .description("Attributes to modify")
      .update("rna_Modifier_update");

  srna.add_float("hue")
      .range(0.0, 1.0)
      .step(0.1)
      .sdna("hsv[0]")
      .label("Hue")
      .description("Color hue offset")
      .update("rna_Modifier_update");

  srna.add_float("saturation")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 2.0)
      .step(0.1)
      .sdna("hsv[1]")
      .label("Saturation")
      .description("Color saturation factor")
      .update("rna_Modifier_update");

  srna.add_float("value")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 2.0)
      .step(0.1)
      .sdna("hsv[2]")
      .label("Value")
      .description("Color value factor")
      .translation_context(BLT_I18NCONTEXT_COLOR)
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_tint(BlenderRNA *brna)
{
  static const EnumPropertyItem color_mode_items[] = {
      {MOD_GREASE_PENCIL_COLOR_BOTH, "BOTH", 0, "Stroke & Fill", "Modify fill and stroke colors"},
      {MOD_GREASE_PENCIL_COLOR_STROKE, "STROKE", 0, "Stroke", "Modify stroke color only"},
      {MOD_GREASE_PENCIL_COLOR_FILL, "FILL", 0, "Fill", "Modify fill color only"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem tint_mode_items[] = {
      {MOD_GREASE_PENCIL_TINT_UNIFORM, "UNIFORM", 0, "Uniform", ""},
      {MOD_GREASE_PENCIL_TINT_GRADIENT, "GRADIENT", 0, "Gradient", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilTintModifier", "Modifier");
  srna.label("Grease Pencil Tint Modifier")
      .sdna("GreasePencilTintModifierData")
      .icon(ICON_MOD_TINT);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilTintModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilTintModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_enum("color_mode")
      .items(color_mode_items)
      .label("Mode")
      .description("Attributes to modify")
      .update("rna_Modifier_update");

  srna.add_float("factor")
      .range(0, 2.0)
      .step(0.1)
      .precision(2)
      .label("Factor")
      .description("Factor for tinting")
      .update("rna_Modifier_update");

  /* Type of Tint. */
  srna.add_enum("tint_mode")
      .items(tint_mode_items)
      .label("Tint Mode")
      .update("rna_Modifier_update");

  /* Simple Color. */
  srna.add_float_array("color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .label("Color")
      .description("Color used for tinting")
      .update("rna_Modifier_update");

  /* Color band. */
  srna.add_pointer("color_ramp")
      .struct_type("ColorRamp")
      .label("Color Ramp")
      .description("Gradient tinting colors")
      .update("rna_Modifier_update");

  srna.add_pointer("object")
      .label("Object")
      .description("Object used for the gradient direction")
      .editable()
      .id_self_check()
      .funcs(nullptr, "rna_GreasePencilTintModifier_object_set")
      .update("rna_Modifier_dependency_update");

  srna.add_float("radius", PROP_DISTANCE)
      .range(1e-6f, FLT_MAX)
      .soft_range(0.001f, FLT_MAX)
      .step(1)
      .label("Radius")
      .description("Influence distance from the object")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);

  srna.add_bool("use_weight_as_factor")
      .sdna("flag", MOD_GREASE_PENCIL_TINT_USE_WEIGHT_AS_FACTOR)
      .label("Use Weight as Factor")
      .description("Use vertex group weight as factor instead of influence")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_lineart(BlenderRNA *brna)
{
  static const EnumPropertyItem modifier_lineart_source_type[] = {
      {LINEART_SOURCE_COLLECTION, "COLLECTION", 0, "Collection", ""},
      {LINEART_SOURCE_OBJECT, "OBJECT", 0, "Object", ""},
      {LINEART_SOURCE_SCENE, "SCENE", 0, "Scene", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem modifier_lineart_shadow_region_filtering[] = {
      {LINEART_SHADOW_FILTER_NONE,
       "NONE",
       0,
       "None",
       "Not filtering any lines based on illumination region"},
      {LINEART_SHADOW_FILTER_ILLUMINATED,
       "ILLUMINATED",
       0,
       "Illuminated",
       "Only selecting lines from illuminated regions"},
      {LINEART_SHADOW_FILTER_SHADED,
       "SHADED",
       0,
       "Shaded",
       "Only selecting lines from shaded regions"},
      {LINEART_SHADOW_FILTER_ILLUMINATED_ENCLOSED_SHAPES,
       "ILLUMINATED_ENCLOSED",
       0,
       "Illuminated (Enclosed Shapes)",
       "Selecting lines from lit regions, and make the combination of contour, light contour and "
       "shadow lines into enclosed shapes"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem modifier_lineart_silhouette_filtering[] = {
      {LINEART_SILHOUETTE_FILTER_NONE, "NONE", 0, "Contour", ""},
      {LINEART_SILHOUETTE_FILTER_GROUP, "GROUP", 0, "Silhouette", ""},
      {LINEART_SILHOUETTE_FILTER_INDIVIDUAL, "INDIVIDUAL", 0, "Individual Silhouette", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLineartModifier", "Modifier");
  srna.label("Line Art Modifier")
      .description("Generate Line Art strokes from selected source")
      .sdna("GreasePencilLineartModifierData")
      .icon(ICON_MOD_LINEART);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_custom_camera")
      .sdna("calculation_flags", MOD_LINEART_USE_CUSTOM_CAMERA)
      .label("Use Custom Camera")
      .description("Use custom camera instead of the active camera")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_fuzzy_intersections")
      .sdna("calculation_flags", MOD_LINEART_INTERSECTION_AS_CONTOUR)
      .label("Intersection With Contour")
      .description(
          "Treat intersection and contour lines as if they were the same type so "
          "they can be chained together")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_fuzzy_all")
      .sdna("calculation_flags", MOD_LINEART_EVERYTHING_AS_CONTOUR)
      .label("All Lines")
      .description("Treat all lines as the same line type so they can be chained together")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_object_instances")
      .sdna("calculation_flags", MOD_LINEART_ALLOW_DUPLI_OBJECTS)
      .label("Instanced Objects")
      .description("Allow particle objects and face/vertex instances to show in Line Art")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_edge_overlap")
      .sdna("calculation_flags", MOD_LINEART_ALLOW_OVERLAPPING_EDGES)
      .label("Handle Overlapping Edges")
      .description(
          "Allow edges in the same location (i.e. from edge split) to show properly. May run "
          "slower.")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_clip_plane_boundaries")
      .sdna("calculation_flags", MOD_LINEART_ALLOW_CLIPPING_BOUNDARIES)
      .label("Clipping Boundaries")
      .description("Allow lines generated by the near/far clipping plane to be shown")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_float("crease_threshold", PROP_ANGLE)
      .range(0, DEG2RAD(180.0f))
      .step(0.01f)
      .precision(1)
      .label("Crease Threshold")
      .description(
          "Angles smaller than this will be treated as creases. Crease angle "
          "priority: object Line Art crease override > mesh auto smooth angle > "
          "Line Art default crease.")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_float("split_angle", PROP_ANGLE)
      .sdna("angle_splitting_threshold")
      .label("Angle Splitting")
      .description("Angle in screen space below which a stroke is split in two")
      /* Don't allow value very close to PI, or we get a lot of small segments. */
      .soft_range(0.0f, DEG2RAD(179.5f))
      .step(0.01f)
      .precision(1)
      .range(0.0f, DEG2RAD(180.0f))
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_float("smooth_tolerance")
      .sdna("chain_smooth_tolerance")
      .label("Smooth Tolerance")
      .description("Strength of smoothing applied on jagged chains")
      .soft_range(0.0f, 1.0f)
      .step(0.05f)
      .precision(4)
      .range(0.0f, 30.0f)
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_loose_as_contour")
      .sdna("calculation_flags", MOD_LINEART_LOOSE_AS_CONTOUR)
      .label("Loose As Contour")
      .description("Loose edges will have contour type")
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("invert_source_vertex_group")
      .sdna("calculation_flags", MOD_LINEART_INVERT_SOURCE_VGROUP)
      .label("Invert Vertex Group")
      .description("Invert source vertex group values")
      .update("rna_Modifier_update");

  srna.add_bool("use_output_vertex_group_match_by_name")
      .sdna("calculation_flags", MOD_LINEART_MATCH_OUTPUT_VGROUP)
      .label("Match Output")
      .description("Match output vertex group based on name")
      .update("rna_Modifier_update");

  srna.add_bool("use_face_mark")
      .sdna("calculation_flags", MOD_LINEART_FILTER_FACE_MARK)
      .label("Filter Face Marks")
      .description("Filter feature lines using Freestyle face marks")
      .update("rna_Modifier_update");

  srna.add_bool("use_face_mark_invert")
      .sdna("calculation_flags", MOD_LINEART_FILTER_FACE_MARK_INVERT)
      .label("Invert")
      .description("Invert face mark filtering")
      .update("rna_Modifier_update");

  srna.add_bool("use_face_mark_boundaries")
      .sdna("calculation_flags", MOD_LINEART_FILTER_FACE_MARK_BOUNDARIES)
      .label("Boundaries")
      .description("Filter feature lines based on face mark boundaries")
      .update("rna_Modifier_update");

  srna.add_bool("use_face_mark_keep_contour")
      .sdna("calculation_flags", MOD_LINEART_FILTER_FACE_MARK_KEEP_CONTOUR)
      .label("Keep Contour")
      .description("Preserve contour lines while filtering")
      .update("rna_Modifier_update");

  srna.add_float("chaining_image_threshold", PROP_DISTANCE)
      .label("Image Threshold")
      .description("Segments with an image distance smaller than this will be chained together")
      .soft_range(0.0f, 0.3f)
      .step(0.001f)
      .precision(4)
      .range(0.0f, 0.3f)
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_loose_edge_chain")
      .sdna("calculation_flags", MOD_LINEART_CHAIN_LOOSE_EDGES)
      .label("Chain Loose Edges")
      .description("Allow loose edges to be chained together")
      .update("rna_Modifier_update");

  srna.add_bool("use_geometry_space_chain")
      .sdna("calculation_flags", MOD_LINEART_CHAIN_GEOMETRY_SPACE)
      .label("Use Geometry Space")
      .description("Use geometry distance for chaining instead of image space")
      .update("rna_Modifier_update");

  srna.add_bool("use_detail_preserve")
      .sdna("calculation_flags", MOD_LINEART_CHAIN_PRESERVE_DETAILS)
      .label("Preserve Details")
      .description("Keep the zig-zag \"noise\" in initial chaining")
      .update("rna_Modifier_update");

  srna.add_bool("use_overlap_edge_type_support")
      .sdna("calculation_flags", MOD_LINEART_ALLOW_OVERLAP_EDGE_TYPES)
      .label("Overlapping Edge Types")
      .description(
          "Allow an edge to have multiple overlapping types. This will create a "
          "separate stroke for each overlapping type.")
      .update("rna_Modifier_update");

  srna.add_float("stroke_depth_offset", PROP_DISTANCE)
      .label("Stroke Depth Offset")
      .description(
          "Move strokes slightly towards the camera to avoid clipping while "
          "preserve depth for the viewport")
      .soft_range(0.0, 0.5)
      .step(0.001)
      .precision(4)
      .range(-0.1, FLT_MAX)
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_bool("use_offset_towards_custom_camera")
      .sdna("flags", LINEART_GPENCIL_OFFSET_TOWARDS_CUSTOM_CAMERA)
      .label("Offset Towards Custom Camera")
      .description("Offset strokes towards selected camera instead of the active camera")
      .update("rna_Modifier_update");

  srna.add_pointer("source_camera")
      .funcs(nullptr,
             "rna_GreasePencilLineartModifier_source_camera_set",
             nullptr,
             "rna_Camera_object_poll")
      .editable()
      .id_self_check()
      .struct_type("Object")
      .overridable_library()
      .label("Camera Object")
      .description("Use specified camera object for generating Line Art strokes")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("light_contour_object")
      .editable()
      .id_self_check()
      .struct_type("Object")
      .overridable_library()
      .label("Light Object")
      .description("Use this light object to generate light contour")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("source_type")
      .items(modifier_lineart_source_type)
      .label("Source Type")
      .description("Line Art stroke source type")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("source_object")
      .editable()
      .id_self_check()
      .struct_type("Object")
      .label("Object")
      .description("Generate strokes from this object")
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("source_collection")
      .editable()
      .id_self_check()
      .struct_type("Collection")
      .label("Collection")
      .description("Generate strokes from the objects in this collection")
      .update("rna_Modifier_dependency_update");

  /* types */
  srna.add_bool("use_contour")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_CONTOUR)
      .label("Use Contour")
      .description("Generate strokes from contours lines")
      .update("rna_Modifier_update");

  srna.add_bool("use_loose")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_LOOSE)
      .label("Use Loose")
      .description("Generate strokes from loose edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_crease")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_CREASE)
      .label("Use Crease")
      .description("Generate strokes from creased edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_material")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_MATERIAL)
      .label("Use Material")
      .description("Generate strokes from borders between materials")
      .update("rna_Modifier_update");

  srna.add_bool("use_edge_mark")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_EDGE_MARK)
      .label("Use Edge Mark")
      .description("Generate strokes from Freestyle marked edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_intersection")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_INTERSECTION)
      .label("Use Intersection")
      .description("Generate strokes from intersections")
      .update("rna_Modifier_update");

  srna.add_bool("use_light_contour")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_LIGHT_CONTOUR)
      .label("Use Light Contour")
      .description("Generate light/shadow separation lines from a reference light object")
      .update("rna_Modifier_update");

  srna.add_bool("use_shadow")
      .sdna("edge_types", MOD_LINEART_EDGE_FLAG_PROJECTED_SHADOW)
      .label("Use Shadow")
      .description("Project contour lines using a light source object")
      .update("rna_Modifier_update");

  srna.add_enum("shadow_region_filtering")
      .sdna("shadow_selection")
      .items(modifier_lineart_shadow_region_filtering)
      .label("Shadow Region Filtering")
      .description(
          "Select feature lines that comes from lit or shaded regions. Will not "
          "affect cast shadow and light contour since they are at the border.")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update("rna_Modifier_dependency_update");

  srna.add_enum("silhouette_filtering")
      .sdna("silhouette_selection")
      .items(modifier_lineart_silhouette_filtering)
      .label("Silhouette Filtering")
      .description("Select contour or silhouette")
      .update("rna_Modifier_dependency_update");

  srna.add_bool("fill_strokes")
      .sdna("fill_strokes")
      .label("Fill Strokes")
      .description("Generate filled strokes instead of only outline")
      .update("rna_Modifier_update");

  srna.add_bool("use_multiple_levels")
      .sdna("use_multiple_levels")
      .label("Use Occlusion Range")
      .description("Generate strokes from a range of occlusion levels")
      .update("rna_Modifier_update");

  srna.add_int("level_start")
      .label("Level Start")
      .description("Minimum number of occlusions for the generated strokes")
      .range(0, 128)
      .funcs(nullptr, "rna_Lineart_start_level_set")
      .update("rna_Modifier_update");

  srna.add_int("level_end")
      .label("Level End")
      .description("Maximum number of occlusions for the generated strokes")
      .range(0, 128)
      .funcs(nullptr, "rna_Lineart_end_level_set")
      .update("rna_Modifier_update");

  srna.add_string("target_layer")
      .label("Layer")
      .description("Grease Pencil layer to which assign the generated strokes")
      .update("rna_Modifier_update");

  srna.add_pointer("target_material")
      .editable()
      .struct_type("Material")
      .funcs(nullptr,
             "rna_GreasePencilLineartModifier_material_set",
             nullptr,
             "rna_GreasePencilModifier_material_poll")
      .label("Material")
      .description("Grease Pencil material assigned to the generated strokes")
      .update("rna_Modifier_update");

  srna.add_string("source_vertex_group")
      .label("Source Vertex Group")
      .description(
          "Match the beginning of vertex group names from mesh objects, match all when left empty")
      .update("rna_Modifier_update");

  srna.add_string("vertex_group")
      .sdna("vgname")
      .funcs(nullptr, nullptr, "rna_GreasePencilLineartModifier_vgname_set")
      .label("Vertex Group")
      .description("Vertex group name for selected strokes")
      .update("rna_Modifier_update");

  srna.add_bool("is_baked")
      .sdna("flags", LINEART_GPENCIL_IS_BAKED)
      .label("Is Baked")
      .description("This modifier has baked data")
      .update("rna_Modifier_update");

  srna.add_bool("use_cache")
      .sdna("flags", LINEART_GPENCIL_USE_CACHE)
      .label("Use Cache")
      .description(
          "Use cached scene data from the first Line Art modifier in the stack. "
          "Certain settings will be unavailable.")
      .update("rna_Modifier_update");

  srna.add_float("overscan")
      .label("Overscan")
      .description("A margin to prevent strokes from ending abruptly at the edge of the image")
      .soft_range(0.0f, 0.5f)
      .step(0.01f)
      .range(0.0f, 0.5f)
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_float("radius", PROP_FACTOR)
      .label("Radius")
      .description("The radius for the generated strokes")
      .soft_range(0.0f, 0.25f)
      .step(0.01f)
      .precision(2)
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_float("opacity", PROP_FACTOR)
      .label("Opacity")
      .description("The strength value for the generate strokes")
      .soft_range(0.0f, 1.0f)
      .step(0.01f)
      .precision(2)
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_bool("use_material_mask")
      .sdna("mask_switches", LINEART_GPENCIL_MATERIAL_MASK_ENABLE)
      .label("Use Material Mask")
      .description("Use material masks to filter out occluded strokes")
      .update("rna_Modifier_update");

  srna.add_bool("use_material_mask_match")
      .sdna("mask_switches", LINEART_GPENCIL_MATERIAL_MASK_MATCH)
      .label("Match Masks")
      .description("Require matching all material masks instead of just one")
      .update("rna_Modifier_update");

  srna.add_bool_array("use_material_mask_bits", 8)
      .sdna_bitset("material_mask_bits", 1 << 0)
      .label("Masks")
      .description("Mask bits to match from Material Line Art settings")
      .update("rna_Modifier_update");

  srna.add_bool("use_intersection_match")
      .sdna("mask_switches", LINEART_GPENCIL_INTERSECTION_MATCH)
      .label("Match Intersection")
      .description("Require matching all intersection masks instead of just one")
      .update("rna_Modifier_update");

  srna.add_bool_array("use_intersection_mask", 8)
      .sdna_bitset("intersection_mask", 1 << 0)
      .label("Masks")
      .description("Mask bits to match from Collection Line Art settings")
      .update("rna_Modifier_update");

  srna.add_bool("use_crease_on_smooth")
      .sdna("calculation_flags", MOD_LINEART_USE_CREASE_ON_SMOOTH_SURFACES)
      .label("Crease On Smooth Surfaces")
      .description("Allow crease edges to show inside smooth surfaces")
      .update("rna_Modifier_update");

  srna.add_bool("use_crease_on_sharp")
      .sdna("calculation_flags", MOD_LINEART_USE_CREASE_ON_SHARP_EDGES)
      .label("Crease On Sharp Edges")
      .description("Allow crease to show on sharp edges")
      .update("rna_Modifier_update");

  srna.add_bool("use_image_boundary_trimming")
      .sdna("calculation_flags", MOD_LINEART_USE_IMAGE_BOUNDARY_TRIMMING)
      .label("Image Boundary Trimming")
      .description("Trim all edges right at the boundary of image (including overscan region)");

  srna.add_bool("use_back_face_culling")
      .sdna("calculation_flags", MOD_LINEART_USE_BACK_FACE_CULLING)
      .label("Back Face Culling")
      .description(
          "Remove all back faces to speed up calculation, this will create edges in "
          "different occlusion levels than when disabled")
      .update("rna_Modifier_update");

  srna.add_float("shadow_camera_near")
      .label("Shadow Camera Near")
      .description("Near clipping distance of shadow camera")
      .soft_range(0.0f, 500.0f)
      .step(0.1f)
      .precision(2)
      .range(0.0f, 10000.0f)
      .update("rna_Modifier_update");

  srna.add_float("shadow_camera_far")
      .label("Shadow Camera Far")
      .description("Far clipping distance of shadow camera")
      .soft_range(0.0f, 500.0f)
      .step(0.1f)
      .precision(2)
      .range(0.0f, 10000.0f)
      .update("rna_Modifier_update");

  srna.add_float("shadow_camera_size")
      .label("Shadow Camera Size")
      .description(
          "Represents the \"Orthographic Scale\" of an orthographic camera. "
          "If the camera is positioned at the light's location with this scale, it will "
          "represent the coverage of the shadow \"camera\".")
      .soft_range(0.0f, 500.0f)
      .step(0.1f)
      .precision(2)
      .range(0.0f, 10000.0f);

  srna.add_bool("use_invert_collection")
      .sdna("flags", LINEART_GPENCIL_INVERT_COLLECTION)
      .label("Invert Collection Filtering")
      .description("Select everything except lines from specified collection")
      .update("rna_Modifier_update");

  srna.add_bool("use_invert_silhouette")
      .sdna("flags", LINEART_GPENCIL_INVERT_SILHOUETTE_FILTER)
      .label("Invert Silhouette Filtering")
      .description("Select anti-silhouette lines")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_smooth(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilSmoothModifier", "Modifier");
  srna.label("Smooth Modifier")
      .description("Smooth effect modifier")
      .sdna("GreasePencilSmoothModifierData")
      .icon(ICON_MOD_SMOOTH);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilSmoothModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilSmoothModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_float("factor", PROP_FACTOR)
      .sdna("factor")
      .range(0, 1)
      .label("Factor")
      .description("Amount of smooth to apply")
      .update("rna_Modifier_update");

  srna.add_bool("use_edit_position")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_MOD_LOCATION)
      .label("Affect Position")
      .description("The modifier affects the position of the point")
      .update("rna_Modifier_update");

  srna.add_bool("use_edit_strength")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_MOD_STRENGTH)
      .label("Affect Strength")
      .description("The modifier affects the color strength of the point")
      .update("rna_Modifier_update");

  srna.add_bool("use_edit_thickness")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_MOD_THICKNESS)
      .label("Affect Thickness")
      .description("The modifier affects the thickness of the point")
      .update("rna_Modifier_update");

  srna.add_bool("use_edit_uv")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_MOD_UV)
      .label("Affect UV")
      .description("The modifier affects the UV rotation factor of the point")
      .update("rna_Modifier_update");

  srna.add_int("step")
      .sdna("step")
      .range(1, 1000)
      .label("Steps")
      .description("Number of times to apply smooth (high numbers can reduce fps)")
      .update("rna_Modifier_update");

  srna.add_bool("use_keep_shape")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_KEEP_SHAPE)
      .label("Keep Shape")
      .description("Smooth the details, but keep the overall shape")
      .update("rna_Modifier_update");

  srna.add_bool("use_smooth_ends")
      .sdna("flag", MOD_GREASE_PENCIL_SMOOTH_SMOOTH_ENDS)
      .label("Smooth Ends")
      .description("Smooth ends of strokes")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_offset(BlenderRNA *brna)
{
  RNA_define_lib_overridable(true);
  static EnumPropertyItem offset_mode_items[] = {
      {MOD_GREASE_PENCIL_OFFSET_RANDOM, "RANDOM", 0, "Random", "Randomize stroke offset"},
      {MOD_GREASE_PENCIL_OFFSET_LAYER, "LAYER", 0, "Layer", "Offset layers by the same factor"},
      {MOD_GREASE_PENCIL_OFFSET_STROKE,
       "STROKE",
       0,
       "Stroke",
       "Offset strokes by the same factor based on stroke draw order"},
      {MOD_GREASE_PENCIL_OFFSET_MATERIAL,
       "MATERIAL",
       0,
       "Material",
       "Offset materials by the same factor"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilOffsetModifier", "Modifier");
  srna.label("Grease Pencil Offset Modifier")
      .sdna("GreasePencilOffsetModifierData")
      .icon(ICON_MOD_OFFSET);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilOffsetModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilOffsetModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_general_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 1);

  srna.add_enum("offset_mode")
      .items(offset_mode_items)
      .label("Mode")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(true);

  srna.add_float_array("location", 3, PROP_TRANSLATION)
      .sdna("loc")
      .label("Location")
      .description("Values for change location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("rotation", 3, PROP_EULER)
      .sdna("rot")
      .label("Rotation")
      .description("Values for changes in rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("scale", 3, PROP_XYZ)
      .sdna("scale")
      .label("Scale")
      .description("Values for changes in scale")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("stroke_location", 3, PROP_XYZ)
      .sdna("stroke_loc")
      .label("Random Offset")
      .description("Value for changes in location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("stroke_rotation", 3, PROP_EULER)
      .sdna("stroke_rot")
      .label("Random Rotation")
      .description("Value for changes in rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("stroke_scale", 3, PROP_XYZ)
      .sdna("stroke_scale")
      .label("Scale")
      .description("Value for changes in scale")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .label("Seed")
      .description("Random seed")
      .update("rna_Modifier_update");

  srna.add_int("stroke_step", PROP_UNSIGNED)
      .label("Step")
      .description("Number of elements that will be grouped")
      .range(1, 500)
      .update("rna_Modifier_update");

  srna.add_int("stroke_start_offset", PROP_UNSIGNED)
      .label("Start Offset")
      .description("Offset starting point")
      .update("rna_Modifier_update");

  srna.add_bool("use_uniform_random_scale")
      .sdna("flag", MOD_GREASE_PENCIL_OFFSET_UNIFORM_RANDOM_SCALE)
      .label("Uniform Scale")
      .description("Use the same random seed for each scale axis for a uniform scale")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_noise(BlenderRNA *brna)
{
  static const EnumPropertyItem modifier_noise_random_mode_items[] = {
      {GP_NOISE_RANDOM_STEP, "STEP", 0, "Steps", "Randomize every number of frames"},
      {GP_NOISE_RANDOM_KEYFRAME, "KEYFRAME", 0, "Keyframes", "Randomize on keyframes only"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilNoiseModifier", "Modifier");
  srna.label("Grease Pencil Noise Modifier")
      .description("Noise effect modifier")
      .sdna("GreasePencilNoiseModifierData")
      .icon(ICON_MOD_NOISE);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilNoiseModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilNoiseModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_random_panel", 1);

  RNA_define_lib_overridable(true);

  srna.add_float("factor", PROP_FACTOR)
      .sdna("factor")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(0.1)
      .precision(2)
      .label("Position Factor")
      .description("Amount of noise to apply")
      .update("rna_Modifier_update");

  srna.add_float("factor_strength", PROP_FACTOR)
      .sdna("factor_strength")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(0.1)
      .precision(2)
      .label("Strength Factor")
      .description("Amount of noise to apply to opacity")
      .update("rna_Modifier_update");

  srna.add_float("factor_thickness", PROP_FACTOR)
      .sdna("factor_thickness")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(0.1)
      .precision(2)
      .label("Thickness Factor")
      .description("Amount of noise to apply to thickness")
      .update("rna_Modifier_update");

  srna.add_float("factor_uvs", PROP_FACTOR)
      .sdna("factor_uvs")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(0.1)
      .precision(2)
      .label("UV Factor")
      .description("Amount of noise to apply to UV rotation")
      .update("rna_Modifier_update");

  srna.add_bool("use_random")
      .sdna("flag", GP_NOISE_USE_RANDOM)
      .label("Random")
      .description("Use random values over time")
      .update("rna_Modifier_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .label("Noise Seed")
      .description("Random seed")
      .update("rna_Modifier_update");

  srna.add_float("noise_scale", PROP_FACTOR)
      .sdna("noise_scale")
      .range(0.0, 1.0)
      .label("Noise Scale")
      .description("Scale the noise frequency")
      .update("rna_Modifier_update");

  srna.add_float("noise_offset", PROP_FACTOR)
      .sdna("noise_offset")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 100.0)
      .step(0.1)
      .label("Noise Offset")
      .description("Offset the noise along the strokes")
      .update("rna_Modifier_update");

  srna.add_int("step")
      .sdna("step")
      .range(1, 100)
      .label("Step")
      .description("Number of frames between randomization steps")
      .update("rna_Modifier_update");

  srna.add_enum("random_mode")
      .sdna("noise_mode")
      .items(modifier_noise_random_mode_items)
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .label("Mode")
      .description("Where to perform randomization");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_length(BlenderRNA *brna)
{
  static const EnumPropertyItem gpencil_length_mode_items[] = {
      {GP_LENGTH_RELATIVE, "RELATIVE", 0, "Relative", "Length in ratio to the stroke's length"},
      {GP_LENGTH_ABSOLUTE, "ABSOLUTE", 0, "Absolute", "Length in geometry space"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLengthModifier", "Modifier");
  srna.label("Length Modifier")
      .description("Stretch or shrink strokes")
      .sdna("GreasePencilLengthModifierData")
      .icon(ICON_MOD_LENGTH);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilLengthModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_random_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_curvature_panel", 1);
  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 2);

  RNA_define_lib_overridable(true);

  srna.add_float("start_factor")
      .sdna("start_fac")
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .precision(2)
      .label("Start Factor")
      .description("Added length to the start of each stroke relative to its length")
      .update("rna_Modifier_update");

  srna.add_float("end_factor")
      .sdna("end_fac")
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .precision(2)
      .label("End Factor")
      .description("Added length to the end of each stroke relative to its length")
      .update("rna_Modifier_update");

  srna.add_float("start_length", PROP_DISTANCE)
      .sdna("start_fac")
      .soft_range(-100.0f, 100.0f)
      .step(0.1f)
      .label("Start Factor")
      .description("Absolute added length to the start of each stroke")
      .update("rna_Modifier_update");

  srna.add_float("end_length", PROP_DISTANCE)
      .sdna("end_fac")
      .soft_range(-100.0f, 100.0f)
      .step(0.1f)
      .label("End Factor")
      .description("Absolute added length to the end of each stroke")
      .update("rna_Modifier_update");

  srna.add_float("random_start_factor")
      .sdna("rand_start_fac")
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .precision(1)
      .label("Random Start Factor")
      .description("Size of random length added to the start of each stroke")
      .update("rna_Modifier_update");

  srna.add_float("random_end_factor")
      .sdna("rand_end_fac")
      .soft_range(-10.0f, 10.0f)
      .step(0.1)
      .precision(1)
      .label("Random End Factor")
      .description("Size of random length added to the end of each stroke")
      .update("rna_Modifier_update");

  srna.add_float("random_offset")
      .sdna("rand_offset")
      .soft_range(0.0f, 100.0f)
      .step(0.1)
      .label("Random Noise Offset")
      .description("Smoothly offset each stroke's random value")
      .update("rna_Modifier_update");

  srna.add_bool("use_random")
      .sdna("flag", GP_LENGTH_USE_RANDOM)
      .label("Random")
      .description("Use random values over time")
      .update("rna_Modifier_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .label("Seed")
      .description("Random seed")
      .update("rna_Modifier_update");

  srna.add_int("step")
      .sdna("step")
      .range(1, 100)
      .label("Step")
      .description("Number of frames between randomization steps")
      .update("rna_Modifier_update");

  srna.add_float("overshoot_factor", PROP_FACTOR)
      .sdna("overshoot_fac")
      .range(0.0f, 1.0f)
      .label("Used Length")
      .description(
          "Defines what portion of the stroke is used for the calculation of the extension")
      .update("rna_Modifier_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(gpencil_length_mode_items)
      .label("Mode")
      .description("Mode to define length")
      .update("rna_Modifier_update");

  srna.add_bool("use_curvature")
      .sdna("flag", GP_LENGTH_USE_CURVATURE)
      .label("Use Curvature")
      .description("Follow the curvature of the stroke")
      .update("rna_Modifier_update");

  srna.add_bool("invert_curvature")
      .sdna("flag", GP_LENGTH_INVERT_CURVATURE)
      .label("Invert Curvature")
      .description("Invert the curvature of the stroke's extension")
      .update("rna_Modifier_update");

  srna.add_float("point_density")
      .range(0.1f, 1000.0f)
      .step(1.0f)
      .precision(1)
      .scale_type(PROP_SCALE_CUBIC)
      .label("Point Density")
      .description("Multiplied by Start/End for the total added point count")
      .update("rna_Modifier_update");

  srna.add_float("segment_influence", PROP_FACTOR)
      .range(-2.0f, 3.0f)
      .soft_range(0.0f, 1.0f)
      .step(0.1f)
      .precision(2)
      .label("Segment Influence")
      .description(
          "Factor to determine how much the length of the individual segments "
          "should influence the final computed curvature. Higher factors makes "
          "small segments influence the overall curvature less.")
      .update("rna_Modifier_update");

  srna.add_float("max_angle", PROP_ANGLE)
      .label("Filter Angle")
      .description(
          "Ignore points on the stroke that deviate from their neighbors by more "
          "than this angle when determining the extrapolation shape")
      .range(0.0f, DEG2RAD(180.0f))
      .soft_range(0.0f, DEG2RAD(179.5f))
      .precision(1)
      .update(NC_SCENE, "rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_mirror(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilMirrorModifier", "Modifier");
  srna.label("Grease Pencil Mirror Modifier")
      .sdna("GreasePencilMirrorModifierData")
      .icon(ICON_MOD_MIRROR);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilMirrorModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Object used as center")
      .funcs(nullptr, "rna_GreasePencilMirrorModifier_object_set")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_axis_x")
      .sdna("flag", MOD_GREASE_PENCIL_MIRROR_AXIS_X)
      .label("X")
      .description("Mirror the X axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_axis_y")
      .sdna("flag", MOD_GREASE_PENCIL_MIRROR_AXIS_Y)
      .label("Y")
      .description("Mirror the Y axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_axis_z")
      .sdna("flag", MOD_GREASE_PENCIL_MIRROR_AXIS_Z)
      .label("Z")
      .description("Mirror the Z axis")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_thickness(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilThickModifierData", "Modifier");
  srna.label("Grease Pencil Thickness Modifier")
      .description("Adjust stroke thickness")
      .sdna("GreasePencilThickModifierData")
      .icon(ICON_MOD_THICKNESS);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilThickModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilThickModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_float("thickness")
      .sdna("thickness")
      .range(-10.0f, 100.0f)
      .soft_range(-1.0f, 1.0f)
      .step(0.005)
      .label("Thickness")
      .description("Absolute thickness to apply everywhere")
      .update("rna_Modifier_update");

  srna.add_float("thickness_factor")
      .sdna("thickness_fac")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 10.0)
      .step(0.1)
      .label("Thickness Factor")
      .description("Factor to multiply the thickness with")
      .update("rna_Modifier_update");

  srna.add_bool("use_weight_factor")
      .sdna("flag", MOD_GREASE_PENCIL_THICK_WEIGHT_FACTOR)
      .label("Weighted")
      .description("Use weight to modulate effect")
      .update("rna_Modifier_update");

  srna.add_bool("use_uniform_thickness")
      .sdna("flag", MOD_GREASE_PENCIL_THICK_NORMALIZE)
      .label("Uniform Thickness")
      .description("Replace the stroke thickness")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_array(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilArrayModifier", "Modifier");
  srna.label("Instance Modifier")
      .description("Create grid of duplicate instances")
      .sdna("GreasePencilArrayModifierData")
      .icon(ICON_MOD_ARRAY);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilArrayModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_constant_offset_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_relative_offset_panel", 1);
  rna_def_modifier_panel_open_prop(srna, "open_object_offset_panel", 2);
  rna_def_modifier_panel_open_prop(srna, "open_randomize_panel", 3);
  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 4);

  RNA_define_lib_overridable(true);

  srna.add_int("count")
      .range(1, SHRT_MAX)
      .soft_range(1, 50)
      .label("Count")
      .description("Number of items")
      .update("rna_Modifier_update");

  /* Offset parameters */
  srna.add_pointer("offset_object")
      .sdna("object")
      .label("Offset Object")
      .description(
          "Use the location and rotation of another object to determine the distance and "
          "rotational change between arrayed items")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float_array("constant_offset", 3, PROP_TRANSLATION)
      .sdna("offset")
      .label("Constant Offset")
      .description("Value for the distance between items")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("relative_offset", 3, PROP_XYZ)
      .sdna("shift")
      .label("Relative Offset")
      .description("The size of the geometry will determine the distance between arrayed items")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("random_offset", 3, PROP_XYZ)
      .sdna("rnd_offset")
      .label("Random Offset")
      .description("Value for changes in location")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("random_rotation", 3, PROP_EULER)
      .sdna("rnd_rot")
      .label("Random Rotation")
      .description("Value for changes in rotation")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(100)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_float_array("random_scale", 3, PROP_XYZ)
      .sdna("rnd_scale")
      .label("Scale")
      .description("Value for changes in scale")
      .soft_range(-FLT_MAX, FLT_MAX)
      .step(1)
      .precision(RNA_TRANSLATION_PREC_DEFAULT)
      .update("rna_Modifier_update");

  srna.add_int("seed", PROP_UNSIGNED)
      .label("Seed")
      .description("Random seed")
      .update("rna_Modifier_update");

  srna.add_int("replace_material")
      .sdna("mat_rpl")
      .range(0, SHRT_MAX)
      .label("Material")
      .description("Index of the material used for generated strokes (0 keep original material)")
      .update("rna_Modifier_update");

  srna.add_bool("use_constant_offset")
      .sdna("flag", MOD_GREASE_PENCIL_ARRAY_USE_OFFSET)
      .label("Offset")
      .description("Enable offset")
      .update("rna_Modifier_update");

  srna.add_bool("use_object_offset")
      .sdna("flag", MOD_GREASE_PENCIL_ARRAY_USE_OB_OFFSET)
      .label("Use Object Offset")
      .description("Add another object's transformation to the total offset")
      .update("rna_Modifier_update");

  srna.add_bool("use_relative_offset")
      .sdna("flag", MOD_GREASE_PENCIL_ARRAY_USE_RELATIVE)
      .label("Shift")
      .description("Add an offset relative to the object's bounding box")
      .update("rna_Modifier_update");

  srna.add_bool("use_uniform_random_scale")
      .sdna("flag", MOD_GREASE_PENCIL_ARRAY_UNIFORM_RANDOM_SCALE)
      .label("Uniform Scale")
      .description("Use the same random seed for each scale axis for a uniform scale")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_lattice(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilLatticeModifier", "Modifier");
  srna.label("Grease Pencil Lattice Modifier")
      .description("Deform strokes using a lattice object")
      .sdna("GreasePencilLatticeModifierData")
      .icon(ICON_MOD_LATTICE);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilLatticeModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilLatticeModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Lattice object to deform with")
      .funcs(nullptr,
             "rna_GreasePencilLatticeModifier_object_set",
             nullptr,
             "rna_Lattice_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("strength")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0, 1)
      .precision(2)
      .label("Strength")
      .description("Strength of modifier effect")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_dash_segment(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilDashModifierSegment");
  srna.label("Dash Modifier Segment")
      .description("Configuration for a single dash segment")
      .sdna("GreasePencilDashModifierSegment")
      .path_func("rna_GreasePencilDashModifierSegment_path");

  srna.add_string("name")
      .label("Name")
      .description("Name of the dash segment")
      .funcs(nullptr, nullptr, "rna_GreasePencilDashModifierSegment_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .name_property()
      .update(NC_OBJECT | ND_MODIFIER | NA_RENAME);

  srna.add_int("dash")
      .range(1, INT16_MAX)
      .label("Dash")
      .description(
          "The number of consecutive points from the original stroke to include in this segment")
      .update("rna_Modifier_update");

  srna.add_int("gap")
      .range(0, INT16_MAX)
      .label("Gap")
      .description("The number of points skipped after this segment")
      .update("rna_Modifier_update");

  srna.add_float("radius", PROP_FACTOR)
      .soft_range(0, 1)
      .step(0.1)
      .precision(2)
      .label("Radius")
      .description("The factor to apply to the original point's radius for the new points")
      .update("rna_Modifier_update");

  srna.add_float("opacity", PROP_FACTOR)
      .soft_range(0, 1)
      .step(0.1)
      .precision(2)
      .label("Opacity")
      .description("The factor to apply to the original point's opacity for the new points")
      .update("rna_Modifier_update");

  srna.add_int("material_index")
      .sdna("mat_nr")
      .range(-1, INT16_MAX)
      .label("Material Index")
      .description("Use this index on generated segment. -1 means using the existing material.")
      .update("rna_Modifier_update");

  srna.add_bool("use_cyclic")
      .sdna("flag", MOD_GREASE_PENCIL_DASH_USE_CYCLIC)
      .label("Cyclic")
      .description("Enable cyclic on individual stroke dashes")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_dash(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilDashModifierData", "Modifier");
  srna.label("Grease Pencil Dash Modifier")
      .description("Create dot-dash effect for strokes")
      .sdna("GreasePencilDashModifierData")
      .icon(ICON_MOD_DASH);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilDashModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_collection("segments")
      .struct_type("GreasePencilDashModifierSegment")
      .sdna("segments_array")
      .funcs("rna_GreasePencilDashModifier_segments_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .label("Segments");

  srna.add_int("segment_active_index", PROP_UNSIGNED)
      .animatable(false)
      .label("Active Dash Segment Index")
      .description("Active index in the segment list");

  srna.add_int("dash_offset")
      .label("Offset")
      .description("Offset into each stroke before the beginning of the dashed segment generation")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_weight_angle(BlenderRNA *brna)
{
  static const EnumPropertyItem axis_items[] = {
      {0, "X", 0, "X", ""},
      {1, "Y", 0, "Y", ""},
      {2, "Z", 0, "Z", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem space_items[] = {
      {MOD_GREASE_PENCIL_WEIGHT_ANGLE_SPACE_LOCAL, "LOCAL", 0, "Local Space", ""},
      {MOD_GREASE_PENCIL_WEIGHT_ANGLE_SPACE_WORLD, "WORLD", 0, "World Space", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilWeightAngleModifier", "Modifier");
  srna.label("Weight Modifier Angle")
      .description("Calculate Vertex Weight dynamically")
      .sdna("GreasePencilWeightAngleModifierData")
      .icon(ICON_MOD_VERTEX_WEIGHT);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilWeightAngleModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilWeightAngleModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_string("target_vertex_group")
      .sdna("target_vgname")
      .label("Vertex Group")
      .description("Output Vertex group")
      .funcs(nullptr, nullptr, "rna_GreasePencilWeightAngleModifier_target_vgname_set")
      .update("rna_Modifier_update");

  srna.add_bool("use_multiply")
      .sdna("flag", GP_WEIGHT_MULTIPLY_DATA)
      .label("Multiply Weights")
      .description("Multiply the calculated weights with the existing values in the vertex group")
      .update("rna_Modifier_update");

  srna.add_bool("use_invert_output")
      .sdna("flag", GP_WEIGHT_INVERT_OUTPUT)
      .label("Invert")
      .description("Invert output weight values")
      .update("rna_Modifier_update");

  srna.add_float("angle", PROP_ANGLE)
      .sdna("angle")
      .label("Angle")
      .description("Angle")
      .range(0.0f, DEG2RAD(180.0f))
      .update(NC_SCENE, "rna_Modifier_update");

  srna.add_enum("axis").sdna("axis").items(axis_items).label("Axis").update("rna_Modifier_update");

  srna.add_enum("space")
      .sdna("space")
      .items(space_items)
      .label("Space")
      .description("Coordinates space")
      .update("rna_Modifier_update");

  srna.add_float("minimum_weight", PROP_FACTOR)
      .sdna("min_weight")
      .label("Minimum")
      .description("Minimum value for vertex weight")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_multiply(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilMultiplyModifier", "Modifier");
  srna.label("Multiply Modifier")
      .description("Generate multiple strokes from one stroke")
      .sdna("GreasePencilMultiModifierData")
      .icon(ICON_GP_MULTIFRAME_EDITING);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilMultiModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_fading_panel", 1);
  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_fade")
      .sdna("flag", MOD_GREASE_PENCIL_MULTIPLY_ENABLE_FADING)
      .label("Fade")
      .description("Fade the stroke thickness for each generated stroke")
      .update("rna_Modifier_update");

  srna.add_int("duplicates")
      .sdna("duplications")
      .range(0, 999)
      .soft_range(1, 10)
      .label("Duplicates")
      .description("How many copies of strokes be displayed")
      .update("rna_Modifier_update");

  srna.add_float("distance", PROP_DISTANCE)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(0.0, 1.0)
      .step(0.01)
      .label("Distance")
      .description("Distance of duplications")
      .update("rna_Modifier_update");

  srna.add_float("offset")
      .soft_range(-1, 1)
      .step(0.01)
      .label("Offset")
      .description("Offset of duplicates, -1 to 1 (inner to outer)")
      .update("rna_Modifier_update");

  srna.add_float("fading_thickness")
      .range(0, 1)
      .label("Thickness")
      .description("Fade influence of stroke's thickness")
      .update("rna_Modifier_update");

  srna.add_float("fading_opacity")
      .range(0, 1)
      .label("Opacity")
      .description("Fade influence of stroke's opacity")
      .update("rna_Modifier_update");

  srna.add_float("fading_center", PROP_FACTOR)
      .range(0, 1)
      .label("Center")
      .description("Fade center")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_hook(BlenderRNA *brna)
{
  static const EnumPropertyItem hook_falloff_items[] = {
      {MOD_GREASE_PENCIL_HOOK_Falloff_None, "NONE", 0, "No Falloff", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Curve, "CURVE", 0, "Curve", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Smooth, "SMOOTH", ICON_SMOOTHCURVE, "Smooth", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Sphere, "SPHERE", ICON_SPHERECURVE, "Sphere", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Root, "ROOT", ICON_ROOTCURVE, "Root", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_InvSquare,
       "INVERSE_SQUARE",
       ICON_INVERSESQUARECURVE,
       "Inverse Square",
       ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Sharp, "SHARP", ICON_SHARPCURVE, "Sharp", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Linear, "LINEAR", ICON_LINCURVE, "Linear", ""},
      {MOD_GREASE_PENCIL_HOOK_Falloff_Const, "CONSTANT", ICON_NOCURVE, "Constant", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilHookModifier", "Modifier");
  srna.label("Hook Modifier")
      .description("Hook modifier to modify the location of stroke points")
      .sdna("GreasePencilHookModifierData")
      .icon(ICON_HOOK);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilHookModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilHookModifier_vertex_group_name_set");
  rna_def_modifier_grease_pencil_custom_curve(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_falloff_panel", 1);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Parent Object for hook, also recalculates and clears offset")
      .editable()
      .id_self_check()
      .funcs(nullptr, "rna_GreasePencilHookModifier_object_set")
      .update("rna_Modifier_dependency_update");

  srna.add_string("subtarget")
      .sdna("subtarget")
      .label("Sub-Target")
      .description(
          "Name of Parent Bone for hook (if applicable), also recalculates and clears offset")
      .update("rna_Modifier_dependency_update");

  srna.add_float("strength")
      .sdna("force")
      .range(0, 1)
      .label("Strength")
      .description("Relative force of the hook")
      .update("rna_Modifier_update");

  srna.add_enum("falloff_type")
      .items(hook_falloff_items) /* share the enum */
      .label("Falloff Type")
      .translation_context(BLT_I18NCONTEXT_ID_CURVE_LEGACY) /* Abusing id_curve :/ */
      .update("rna_Modifier_update");

  srna.add_float("falloff_radius", PROP_DISTANCE)
      .sdna("falloff")
      .range(0, FLT_MAX)
      .soft_range(0, 100)
      .step(100)
      .precision(2)
      .label("Radius")
      .description("If not zero, the distance from the hook where influence ends")
      .update("rna_Modifier_update");

  srna.add_float_array("center", 3)
      .sdna("cent")
      .label("Hook Center")
      .update("rna_Modifier_update");

  srna.add_float_array("matrix_inverse", {4, 4}, PROP_MATRIX)
      .sdna("parentinv")
      .label("Matrix")
      .description("Reverse the transformation between this object and its target")
      .update(NC_OBJECT | ND_TRANSFORM, "rna_Modifier_update");

  srna.add_bool("use_falloff_uniform")
      .sdna("flag", MOD_GREASE_PENCIL_HOOK_UNIFORM_SPACE)
      .label("Uniform Falloff")
      .description("Compensate for non-uniform object scale")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_weight_proximity(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(
      brna, "GreasePencilWeightProximityModifier", "Modifier");
  srna.label("Weight Modifier Proximity")
      .description("Calculate Vertex Weight dynamically")
      .sdna("GreasePencilWeightProximityModifierData")
      .icon(ICON_MOD_VERTEX_WEIGHT);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilWeightProximityModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilWeightProximityModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_bool("use_multiply")
      .sdna("flag", MOD_GREASE_PENCIL_WEIGHT_PROXIMITY_MULTIPLY_DATA)
      .label("Multiply Weights")
      .description("Multiply the calculated weights with the existing values in the vertex group")
      .update("rna_Modifier_update");

  srna.add_bool("use_invert_output")
      .sdna("flag", MOD_GREASE_PENCIL_WEIGHT_PROXIMITY_INVERT_OUTPUT)
      .label("Invert")
      .description("Invert output weight values")
      .update("rna_Modifier_update");

  srna.add_string("target_vertex_group")
      .sdna("target_vgname")
      .label("Vertex Group")
      .description("Output Vertex group")
      .funcs(nullptr, nullptr, "rna_GreasePencilWeightProximityModifier_target_vgname_set")
      .update("rna_Modifier_update");

  /* Distance reference object */
  srna.add_pointer("object")
      .label("Target Object")
      .description("Object used as distance reference")
      .funcs(nullptr, "rna_GreasePencilWeightProximityModifier_object_set")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("distance_start", PROP_DISTANCE)
      .sdna("dist_start")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1000.0)
      .step(1.0)
      .precision(2)
      .label("Lowest")
      .description("Distance mapping to 0.0 weight")
      .update("rna_Modifier_update");

  srna.add_float("minimum_weight", PROP_FACTOR)
      .sdna("min_weight")
      .label("Minimum")
      .description("Minimum value for vertex weight")
      .update("rna_Modifier_update");

  srna.add_float("distance_end", PROP_DISTANCE)
      .sdna("dist_end")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 1000.0)
      .step(1.0)
      .precision(2)
      .label("Highest")
      .description("Distance mapping to 1.0 weight")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_simplify(BlenderRNA *brna)
{
  static EnumPropertyItem prop_gpencil_simplify_mode_items[] = {
      {MOD_GREASE_PENCIL_SIMPLIFY_FIXED,
       "FIXED",
       ICON_IPO_CONSTANT,
       "Fixed",
       "Delete alternating vertices in the stroke, except extremes"},
      {MOD_GREASE_PENCIL_SIMPLIFY_ADAPTIVE,
       "ADAPTIVE",
       ICON_IPO_EASE_IN_OUT,
       "Adaptive",
       "Use a Ramer-Douglas-Peucker algorithm to simplify the stroke preserving main shape"},
      {MOD_GREASE_PENCIL_SIMPLIFY_SAMPLE,
       "SAMPLE",
       ICON_IPO_EASE_IN_OUT,
       "Sample",
       "Re-sample the stroke with segments of the specified length"},
      {MOD_GREASE_PENCIL_SIMPLIFY_MERGE,
       "MERGE",
       ICON_IPO_EASE_IN_OUT,
       "Merge",
       "Simplify the stroke by merging vertices closer than a given distance"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilSimplifyModifier", "Modifier");
  srna.label("Simplify Modifier")
      .description("Simplify Stroke modifier")
      .sdna("GreasePencilSimplifyModifierData")
      .icon(ICON_MOD_SIMPLIFY);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilSimplifyModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilSimplifyModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  srna.add_float("factor", PROP_FACTOR)
      .sdna("factor")
      .range(0, 100.0)
      .soft_range(0, 5.0f)
      .step(1.0f)
      .label("Factor")
      .description("Factor of Simplify")
      .update("rna_Modifier_update");

  srna.add_enum("mode")
      .items(prop_gpencil_simplify_mode_items)
      .label("Mode")
      .description("How to simplify the stroke")
      .update("rna_Modifier_update");

  srna.add_int("step", PROP_UNSIGNED)
      .sdna("step")
      .range(1, 50)
      .label("Iterations")
      .description("Number of times to apply simplify")
      .update("rna_Modifier_update");

  srna.add_float("length", PROP_DISTANCE)
      .sdna("length")
      .range(0, FLT_MAX)
      .soft_range(0.005, 1.0)
      .step(0.05)
      .label("Length")
      .description("Length of each segment")
      .update("rna_Modifier_update");

  srna.add_float("sharp_threshold", PROP_ANGLE)
      .sdna("sharp_threshold")
      .range(0, M_PI)
      .step(1.0)
      .precision(1)
      .label("Sharp Threshold")
      .description("Preserve corners that have sharper angle than this threshold")
      .update("rna_Modifier_update");

  srna.add_float("distance", PROP_DISTANCE)
      .sdna("distance")
      .range(0, FLT_MAX)
      .soft_range(0, 1.0)
      .step(0.01)
      .label("Distance")
      .description("Distance between points")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_armature(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilArmatureModifier", "Modifier");
  srna.label("Armature Modifier")
      .description("Deform stroke points using armature object")
      .sdna("GreasePencilArmatureModifierData")
      .icon(ICON_MOD_ARMATURE);

  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilArmatureModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_pointer("object")
      .label("Object")
      .description("Armature object to deform with")
      .funcs(nullptr,
             "rna_GreasePencilArmatureModifier_object_set",
             nullptr,
             "rna_Armature_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_bool("use_bone_envelopes")
      .sdna("deformflag", ARM_DEF_ENVELOPE)
      .label("Use Bone Envelopes")
      .description("Bind Bone envelopes to armature modifier")
      .update("rna_Modifier_update");

  srna.add_bool("use_vertex_groups")
      .sdna("deformflag", ARM_DEF_VGROUP)
      .label("Use Vertex Groups")
      .description("Bind vertex groups to armature modifier")
      .update("rna_Modifier_update");

  srna.add_bool("use_deform_preserve_volume")
      .sdna("deformflag", ARM_DEF_QUATERNION)
      .label("Preserve Volume")
      .description("Deform rotation interpolation with quaternions")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_time_segment(BlenderRNA *brna)
{
  static const EnumPropertyItem segment_mode_items[] = {
      {MOD_GREASE_PENCIL_TIME_SEG_MODE_NORMAL,
       "NORMAL",
       0,
       "Regular",
       "Apply offset in usual animation direction"},
      {MOD_GREASE_PENCIL_TIME_SEG_MODE_REVERSE,
       "REVERSE",
       0,
       "Reverse",
       "Apply offset in reverse animation direction"},
      {MOD_GREASE_PENCIL_TIME_SEG_MODE_PINGPONG,
       "PINGPONG",
       0,
       "Ping Pong",
       "Loop back and forth"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilTimeModifierSegment");
  srna.label("Time Modifier Segment")
      .description("Configuration for a single dash segment")
      .sdna("GreasePencilTimeModifierSegment")
      .path_func("rna_GreasePencilTimeModifierSegment_path");

  srna.add_string("name")
      .label("Name")
      .description("Name of the dash segment")
      .funcs(nullptr, nullptr, "rna_GreasePencilTimeModifierSegment_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .name_property()
      .update(NC_OBJECT | ND_MODIFIER | NA_RENAME);

  srna.add_int("segment_start")
      .range(0, INT16_MAX)
      .label("Frame Start")
      .description("First frame of the segment")
      .update("rna_Modifier_update");

  srna.add_int("segment_end")
      .range(0, INT16_MAX)
      .label("End")
      .description("Last frame of the segment")
      .update("rna_Modifier_update");

  srna.add_int("segment_repeat")
      .range(1, INT16_MAX)
      .label("Repeat")
      .description("Number of cycle repeats")
      .update("rna_Modifier_update");

  srna.add_enum("segment_mode")
      .sdna("segment_mode")
      .items(segment_mode_items)
      .label("Mode")
      .update("rna_Modifier_update");
}

static void rna_def_modifier_grease_pencil_time(BlenderRNA *brna)
{
  static const EnumPropertyItem time_mode_items[] = {
      {MOD_GREASE_PENCIL_TIME_MODE_NORMAL,
       "NORMAL",
       0,
       "Regular",
       "Apply offset in usual animation direction"},
      {MOD_GREASE_PENCIL_TIME_MODE_REVERSE,
       "REVERSE",
       0,
       "Reverse",
       "Apply offset in reverse animation direction"},
      {MOD_GREASE_PENCIL_TIME_MODE_FIX,
       "FIX",
       0,
       "Fixed Frame",
       "Keep frame and do not change with time"},
      {MOD_GREASE_PENCIL_TIME_MODE_PINGPONG,
       "PINGPONG",
       0,
       "Ping Pong",
       "Loop back and forth starting in reverse"},
      {MOD_GREASE_PENCIL_TIME_MODE_CHAIN,
       "CHAIN",
       0,
       "Chain",
       "List of chained animation segments"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilTimeModifier", "Modifier");
  srna.label("Grease Pencil Time Modifier")
      .description("Offset keyframes")
      .sdna("GreasePencilTimeModifierData")
      .icon(ICON_MOD_TIME);

  rna_def_modifier_grease_pencil_layer_filter(srna);

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_custom_range_panel", 1);

  RNA_define_lib_overridable(true);

  srna.add_collection("segments")
      .struct_type("GreasePencilTimeModifierSegment")
      .sdna("segments_array")
      .funcs("rna_GreasePencilTimeModifier_segments_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get")
      .label("Segments");

  srna.add_int("segment_active_index", PROP_UNSIGNED)
      .animatable(false)
      .label("Active Time Segment Index")
      .description("Active index in the segment list");

  srna.add_enum("mode")
      .sdna("mode")
      .items(time_mode_items)
      .label("Mode")
      .update("rna_Modifier_update");

  srna.add_int("offset")
      .sdna("offset")
      .range(SHRT_MIN, SHRT_MAX)
      .label("Frame Offset")
      .description("Number of frames to offset original keyframe number or frame to fix")
      .update("rna_Modifier_update");

  srna.add_float("frame_scale")
      .sdna("frame_scale")
      .range(0.001f, 100.0f)
      .label("Frame Scale")
      .description("Evaluation time in seconds")
      .update("rna_Modifier_update");

  srna.add_int("frame_start", PROP_TIME)
      .animatable(false)
      .sdna("sfra")
      .funcs(nullptr, "rna_GreasePencilTimeModifier_start_frame_set")
      .range(MINAFRAME, MAXFRAME)
      .soft_range(MINFRAME, MAXFRAME)
      .label("Start Frame")
      .description("First frame of the range")
      .update("rna_Modifier_update");

  srna.add_int("frame_end", PROP_TIME)
      .animatable(false)
      .sdna("efra")
      .funcs(nullptr, "rna_GreasePencilTimeModifier_end_frame_set")
      .range(MINAFRAME, MAXFRAME)
      .soft_range(MINFRAME, MAXFRAME)
      .label("End Frame")
      .description("Final frame of the range")
      .update("rna_Modifier_update");

  srna.add_bool("use_keep_loop")
      .sdna("flag", MOD_GREASE_PENCIL_TIME_KEEP_LOOP)
      .label("Keep Loop")
      .description("Retiming end frames and move to start of animation to keep loop")
      .update("rna_Modifier_update");

  srna.add_bool("use_custom_frame_range")
      .sdna("flag", MOD_GREASE_PENCIL_TIME_CUSTOM_RANGE)
      .label("Custom Range")
      .description("Define a custom range of frames to use in modifier")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_envelope(BlenderRNA *brna)
{
  static const EnumPropertyItem envelope_mode_items[] = {
      {MOD_GREASE_PENCIL_ENVELOPE_DEFORM,
       "DEFORM",
       0,
       "Deform",
       "Deform the stroke to best match the envelope shape"},
      {MOD_GREASE_PENCIL_ENVELOPE_SEGMENTS,
       "SEGMENTS",
       0,
       "Segments",
       "Add segments to create the envelope. Keep the original stroke."},
      {MOD_GREASE_PENCIL_ENVELOPE_FILLS,
       "FILLS",
       0,
       "Fills",
       "Add fill segments to create the envelope. Don't keep the original stroke."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilEnvelopeModifier", "Modifier");
  srna.label("Grease Pencil Envelope Modifier")
      .description("Envelope stroke effect modifier")
      .sdna("GreasePencilEnvelopeModifierData")
      .icon(ICON_MOD_ENVELOPE);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilEnvelopeModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilEnvelopeModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .sdna("mode")
      .items(envelope_mode_items)
      .label("Mode")
      .description("Algorithm to use for generating the envelope")
      .update("rna_Modifier_update");

  srna.add_int("spread")
      .sdna("spread")
      .range(1, INT_MAX)
      .label("Spread Length")
      .description("The number of points to skip to create straight segments")
      .update("rna_Modifier_update");

  srna.add_int("mat_nr")
      .sdna("mat_nr")
      .range(-1, INT16_MAX)
      .label("Material Index")
      .description("The material to use for the new strokes")
      .update("rna_Modifier_update");

  srna.add_float("thickness", PROP_FACTOR)
      .sdna("thickness")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .label("Thickness")
      .description("Multiplier for the thickness of the new strokes")
      .update("rna_Modifier_update");

  srna.add_float("strength", PROP_FACTOR)
      .sdna("strength")
      .range(0, FLT_MAX)
      .soft_range(0, 1)
      .label("Strength")
      .description("Multiplier for the strength of the new strokes")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update("rna_Modifier_update");

  srna.add_int("skip")
      .sdna("skip")
      .range(0, INT_MAX)
      .label("Skip Segments")
      .description("The number of generated segments to skip to reduce complexity")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_outline(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilOutlineModifier", "Modifier");
  srna.label("Outline Modifier")
      .description("Outline of Strokes modifier from camera view")
      .sdna("GreasePencilOutlineModifierData")
      .icon(ICON_MOD_OUTLINE);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilOutlineModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_int("thickness")
      .sdna("thickness")
      .range(1, 1000)
      .label("Thickness")
      .description("Thickness of the perimeter stroke")
      .update("rna_Modifier_update");

  srna.add_float("sample_length")
      .sdna("sample_length")
      .soft_range(0.0f, 100.0f)
      .step(0.1f)
      .precision(2)
      .label("Sample Length")
      .update("rna_Modifier_update");

  srna.add_int("subdivision")
      .sdna("subdiv")
      .range(0, 10)
      .label("Subdivisions")
      .description("Number of subdivisions")
      .update("rna_Modifier_update");

  srna.add_bool("use_keep_shape")
      .sdna("flag", MOD_GREASE_PENCIL_OUTLINE_KEEP_SHAPE)
      .label("Keep Shape")
      .description("Try to keep global shape")
      .update("rna_Modifier_update");

  srna.add_pointer("outline_material")
      .editable()
      .funcs(nullptr,
             "rna_GreasePencilOutlineModifier_outline_material_set",
             nullptr,
             "rna_GreasePencilModifier_material_poll")
      .label("Outline Material")
      .description("Material used for outline strokes")
      .update("rna_Modifier_update");

  srna.add_pointer("object")
      .label("Target Object")
      .description("Target object to define stroke start")
      .editable()
      .id_self_check()
      .funcs(nullptr, "rna_GreasePencilOutlineModifier_object_set")
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_shrinkwrap(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilShrinkwrapModifier", "Modifier");
  srna.label("Shrinkwrap Modifier")
      .description("Shrink wrapping modifier to shrink wrap an object to a target")
      .sdna("GreasePencilShrinkwrapModifierData")
      .icon(ICON_MOD_SHRINKWRAP);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilShrinkwrapModifier_material_filter_set");
  rna_def_modifier_grease_pencil_vertex_group(
      srna, "rna_GreasePencilShrinkwrapModifier_vertex_group_name_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_enum("wrap_method")
      .sdna("shrink_type")
      .items(rna_enum_shrinkwrap_type_items)
      .label("Wrap Method")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("wrap_mode")
      .sdna("shrink_mode")
      .items(rna_enum_modifier_shrinkwrap_mode_items)
      .label("Snap Mode")
      .description("Select how vertices are constrained to the target surface")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("cull_face")
      .sdna("shrink_opts")
      .items(rna_enum_shrinkwrap_face_cull_items)
      .funcs("rna_GreasePencilShrinkwrapModifier_face_cull_get",
             "rna_GreasePencilShrinkwrapModifier_face_cull_set")
      .label("Face Cull")
      .description(
          "Stop vertices from projecting to a face on the target when facing towards/away")
      .update("rna_Modifier_update");

  srna.add_pointer("target")
      .label("Target")
      .description("Mesh target to shrink to")
      .funcs(nullptr,
             "rna_GreasePencilShrinkwrapModifier_target_set",
             nullptr,
             "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_pointer("auxiliary_target")
      .sdna("aux_target")
      .label("Auxiliary Target")
      .description("Additional mesh target to shrink to")
      .funcs(nullptr,
             "rna_GreasePencilShrinkwrapModifier_aux_target_set",
             nullptr,
             "rna_Mesh_object_poll")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  srna.add_float("offset", PROP_DISTANCE)
      .sdna("keep_dist")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100, 100)
      .step(1)
      .precision(2)
      .label("Offset")
      .description("Distance to keep from the target")
      .update("rna_Modifier_update");

  srna.add_float("project_limit", PROP_DISTANCE)
      .sdna("proj_limit")
      .range(0.0, FLT_MAX)
      .soft_range(0, 100)
      .step(1)
      .precision(2)
      .label("Project Limit")
      .description("Limit the distance used for projection (zero disables)")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_x")
      .sdna("proj_axis", MOD_SHRINKWRAP_PROJECT_OVER_X_AXIS)
      .label("X")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_y")
      .sdna("proj_axis", MOD_SHRINKWRAP_PROJECT_OVER_Y_AXIS)
      .label("Y")
      .update("rna_Modifier_update");

  srna.add_bool("use_project_z")
      .sdna("proj_axis", MOD_SHRINKWRAP_PROJECT_OVER_Z_AXIS)
      .label("Z")
      .update("rna_Modifier_update");

  srna.add_int("subsurf_levels")
      .sdna("subsurf_levels")
      .range(0, 6)
      .label("Subdivision Levels")
      .description(
          "Number of subdivisions that must be performed before extracting vertices' "
          "positions and normals")
      .update("rna_Modifier_update");

  srna.add_bool("use_negative_direction")
      .sdna("shrink_opts", MOD_SHRINKWRAP_PROJECT_ALLOW_NEG_DIR)
      .label("Negative")
      .description("Allow vertices to move in the negative direction of axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_positive_direction")
      .sdna("shrink_opts", MOD_SHRINKWRAP_PROJECT_ALLOW_POS_DIR)
      .label("Positive")
      .description("Allow vertices to move in the positive direction of axis")
      .update("rna_Modifier_update");

  srna.add_bool("use_invert_cull")
      .sdna("shrink_opts", MOD_SHRINKWRAP_INVERT_CULL_TARGET)
      .label("Invert Cull")
      .description("When projecting in the negative direction invert the face cull mode")
      .update("rna_Modifier_update");

  srna.add_float("smooth_factor", PROP_FACTOR)
      .sdna("smooth_factor")
      .range(0, 1)
      .label("Smooth Factor")
      .description("Amount of smoothing to apply")
      .update("rna_Modifier_update");

  srna.add_int("smooth_step")
      .sdna("smooth_step")
      .range(1, 10)
      .label("Steps")
      .description("Number of times to apply smooth (high numbers can reduce FPS)")
      .update("rna_Modifier_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_build(BlenderRNA *brna)
{
  static EnumPropertyItem prop_gpencil_build_mode_items[] = {
      {MOD_GREASE_PENCIL_BUILD_MODE_SEQUENTIAL,
       "SEQUENTIAL",
       0,
       "Sequential",
       "Strokes appear/disappear one after the other, but only a single one changes at a time"},
      {MOD_GREASE_PENCIL_BUILD_MODE_CONCURRENT,
       "CONCURRENT",
       0,
       "Concurrent",
       "Multiple strokes appear/disappear at once"},
      {MOD_GREASE_PENCIL_BUILD_MODE_ADDITIVE,
       "ADDITIVE",
       0,
       "Additive",
       "Builds only new strokes (assuming 'additive' drawing)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static EnumPropertyItem prop_gpencil_build_transition_items[] = {
      {MOD_GREASE_PENCIL_BUILD_TRANSITION_GROW,
       "GROW",
       0,
       "Grow",
       "Show points in the order they occur in each stroke "
       "(e.g. for animating lines being drawn)"},
      {MOD_GREASE_PENCIL_BUILD_TRANSITION_SHRINK,
       "SHRINK",
       0,
       "Shrink",
       "Hide points from the end of each stroke to the start "
       "(e.g. for animating lines being erased)"},
      {MOD_GREASE_PENCIL_BUILD_TRANSITION_VANISH,
       "FADE", /* "Fade" is the original id string kept for compatibility purpose. */
       0,
       "Vanish",
       "Hide points in the order they occur in each stroke "
       "(e.g. for animating ink fading or vanishing after getting drawn)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static EnumPropertyItem prop_gpencil_build_time_align_items[] = {
      {MOD_GREASE_PENCIL_BUILD_TIMEALIGN_START,
       "START",
       0,
       "Align Start",
       "All strokes start at same time (i.e. short strokes finish earlier)"},
      {MOD_GREASE_PENCIL_BUILD_TIMEALIGN_END,
       "END",
       0,
       "Align End",
       "All strokes end at same time (i.e. short strokes start later)"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilBuildModifier", "Modifier");
  srna.label("Build Modifier")
      .description("Animate strokes appearing and disappearing")
      .sdna("GreasePencilBuildModifierData")
      .icon(ICON_MOD_BUILD);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilBuildModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);
  rna_def_modifier_panel_open_prop(srna, "open_frame_range_panel", 1);
  rna_def_modifier_panel_open_prop(srna, "open_fading_panel", 2);

  RNA_define_lib_overridable(true);

  srna.add_enum("mode")
      .items(prop_gpencil_build_mode_items)
      .label("Mode")
      .description("How strokes are being built")
      .translation_context(BLT_I18NCONTEXT_ID_GPENCIL)
      .update("rna_Modifier_update");

  srna.add_enum("transition")
      .items(prop_gpencil_build_transition_items)
      .label("Transition")
      .description("How are strokes animated (i.e. are they appearing or disappearing)")
      .update("rna_Modifier_update");

  srna.add_float("start_delay")
      .sdna("start_delay")
      .label("Delay")
      .description("Number of frames after each GP keyframe before the modifier has any effect")
      .range(0, MAXFRAMEF)
      .soft_range(0, 200)
      .step(1)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_float("length")
      .sdna("length")
      .label("Length")
      .description(
          "Maximum number of frames that the build effect can run for "
          "(unless another GP keyframe occurs before this time has elapsed)")
      .range(1, MAXFRAMEF)
      .soft_range(1, 1000)
      .step(1)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_enum("concurrent_time_alignment")
      .sdna("time_alignment")
      .items(prop_gpencil_build_time_align_items)
      .label("Time Alignment")
      .description("How should strokes start to appear/disappear")
      .update("rna_Modifier_update");

  srna.add_enum("time_mode")
      .sdna("time_mode")
      .items(grease_pencil_build_time_mode_items)
      .funcs(nullptr, nullptr, "grease_pencil_build_time_mode_filter")
      .label("Timing")
      .description("Use drawing speed, a number of frames, or a manual factor to build strokes")
      .update("rna_Modifier_update");

  /* Speed factor for MOD_GREASE_PENCIL_BUILD_TIMEMODE_DRAWSPEED. */
  /* TODO: Does it work? */
  srna.add_float("speed_factor", PROP_FACTOR)
      .sdna("speed_fac")
      .label("Speed Factor")
      .description("Multiply recorded drawing speed by a factor")
      .range(0.0f, 100.0f)
      .soft_range(0, 5)
      .step(0.001)
      .precision(-1)
      .update("rna_Modifier_update");

  /* Max gap in seconds between strokes for MOD_GREASE_PENCIL_BUILD_TIMEMODE_DRAWSPEED. */
  srna.add_float("speed_maxgap")
      .sdna("speed_maxgap")
      .label("Maximum Gap")
      .description("The maximum gap between strokes in seconds")
      .range(0.0f, 100.0f)
      .soft_range(0, 4)
      .step(0.01)
      .precision(-1)
      .update("rna_Modifier_update");

  srna.add_bool("use_restrict_frame_range")
      .sdna("flag", MOD_GREASE_PENCIL_BUILD_RESTRICT_TIME)
      .label("Restrict Frame Range")
      .description("Only modify strokes during the specified frame range")
      .update("rna_Modifier_update");

  /* Use percentage bool (used by sequential & concurrent modes) */
  srna.add_bool("use_percentage")
      .sdna("time_mode", MOD_GREASE_PENCIL_BUILD_TIMEMODE_PERCENTAGE)
      .label("Restrict Visible Points")
      .description("Use a percentage factor to determine the visible points")
      .update("rna_Modifier_update");
  srna.add_float("percentage_factor", PROP_FACTOR)
      .sdna("percentage_fac")
      .label("Factor")
      .description("Defines how much of the stroke is visible")
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_float("frame_start")
      .sdna("start_frame")
      .label("Start Frame")
      .description("Start Frame (when Restrict Frame Range is enabled)")
      .range(MINAFRAMEF, MAXFRAMEF)
      .update("rna_Modifier_update");

  srna.add_float("frame_end")
      .sdna("end_frame")
      .label("End Frame")
      .description("End Frame (when Restrict Frame Range is enabled)")
      .range(MINAFRAMEF, MAXFRAMEF)
      .update("rna_Modifier_update");

  srna.add_bool("use_fading")
      .sdna("flag", MOD_GREASE_PENCIL_BUILD_USE_FADING)
      .label("Use Fading")
      .description("Fade out strokes instead of directly cutting off")
      .update("rna_Modifier_update");

  srna.add_float("fade_factor", PROP_FACTOR)
      .sdna("fade_fac")
      .label("Fade Factor")
      .description("Defines how much of the stroke is fading in/out")
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_string("target_vertex_group")
      .sdna("target_vgname")
      .label("Vertex Group")
      .description("Output Vertex group")
      .funcs(nullptr, nullptr, "rna_GreasePencilBuildModifier_target_vgname_set")
      .update("rna_Modifier_update");

  srna.add_float("fade_opacity_strength", PROP_FACTOR)
      .sdna("fade_opacity_strength")
      .label("Opacity Strength")
      .description("How much strength fading applies on top of stroke opacity")
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_float("fade_thickness_strength", PROP_FACTOR)
      .sdna("fade_thickness_strength")
      .label("Thickness Strength")
      .description("How much strength fading applies on top of stroke thickness")
      .range(0.0f, 1.0f)
      .update("rna_Modifier_update");

  srna.add_pointer("object")
      .label("Object")
      .description("Object used as build starting position")
      .funcs(nullptr, "rna_GreasePencilBuildModifier_object_set")
      .editable()
      .id_self_check()
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

static void rna_def_modifier_grease_pencil_texture(BlenderRNA *brna)
{
  static const EnumPropertyItem fit_type_items[] = {
      {MOD_GREASE_PENCIL_TEXTURE_CONSTANT_LENGTH,
       "CONSTANT_LENGTH",
       0,
       "Constant Length",
       "Keep the texture at a constant length regardless of the length of each stroke"},
      {MOD_GREASE_PENCIL_TEXTURE_FIT_STROKE,
       "FIT_STROKE",
       0,
       "Stroke Length",
       "Scale the texture to fit the length of each stroke"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem mode_items[] = {
      {MOD_GREASE_PENCIL_TEXTURE_STROKE,
       "STROKE",
       0,
       "Stroke",
       "Manipulate only stroke texture coordinates"},
      {MOD_GREASE_PENCIL_TEXTURE_FILL,
       "FILL",
       0,
       "Fill",
       "Manipulate only fill texture coordinates"},
      {MOD_GREASE_PENCIL_TEXTURE_STROKE_AND_FILL,
       "STROKE_AND_FILL",
       0,
       "Stroke & Fill",
       "Manipulate both stroke and fill texture coordinates"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "GreasePencilTextureModifier", "Modifier");
  srna.label("Grease Pencil Texture Modifier")
      .description("Transform stroke texture coordinates Modifier")
      .sdna("GreasePencilTextureModifierData")
      .icon(ICON_MOD_UVPROJECT);

  rna_def_modifier_grease_pencil_layer_filter(srna);
  rna_def_modifier_grease_pencil_material_filter(
      srna, "rna_GreasePencilTextureModifier_material_filter_set");

  rna_def_modifier_panel_open_prop(srna, "open_influence_panel", 0);

  RNA_define_lib_overridable(true);

  srna.add_float("uv_offset")
      .sdna("uv_offset")
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-100.0, 100.0)
      .step(0.1)
      .label("UV Offset")
      .description("Offset value to add to stroke UVs")
      .update("rna_Modifier_update");

  srna.add_float("uv_scale")
      .sdna("uv_scale")
      .range(0.0, FLT_MAX)
      .soft_range(0.0, 100.0)
      .step(0.1)
      .label("UV Scale")
      .description("Factor to scale the UVs")
      .update("rna_Modifier_update");

  /* Rotation of Dot Texture. */
  srna.add_float("alignment_rotation", PROP_ANGLE)
      .sdna("alignment_rotation")
      .default_value(0.0f)
      .range(-DEG2RADF(90.0f), DEG2RADF(90.0f))
      .label("Rotation")
      .description("Additional rotation applied to dots and square strokes")
      .update("rna_Modifier_update");

  srna.add_float("fill_rotation", PROP_ANGLE)
      .sdna("fill_rotation")
      .label("Fill Rotation")
      .description("Additional rotation of the fill UV")
      .update("rna_Modifier_update");

  srna.add_float_array("fill_offset", 2, PROP_COORDS)
      .sdna("fill_offset")
      .label("Fill Offset")
      .description("Additional offset of the fill UV")
      .update("rna_Modifier_update");

  srna.add_float("fill_scale", PROP_COORDS)
      .sdna("fill_scale")
      .range(0.01f, 100.0f)
      .label("Fill Scale")
      .description("Additional scale of the fill UV")
      .update("rna_Modifier_update");

  srna.add_enum("fit_method")
      .sdna("fit_method")
      .items(fit_type_items)
      .label("Fit Method")
      .update("rna_Modifier_dependency_update");

  srna.add_enum("mode")
      .sdna("mode")
      .items(mode_items)
      .label("Mode")
      .update("rna_Modifier_dependency_update");

  RNA_define_lib_overridable(false);
}

void RNA_def_modifier(BlenderRNA *brna)
{
  /* data */
  rna::StructBuilder srna = rna::add_struct(brna, "Modifier");
  srna.label("Modifier")
      .description("Modifier affecting the geometry data of an object")
      .refine_func("rna_Modifier_refine")
      .path_func("rna_Modifier_path")
      .sdna("ModifierData")
      .icon(ICON_MODIFIER);

  /* strings */
  srna.add_string("name")
      .funcs(nullptr, nullptr, "rna_Modifier_name_set")
      .editable_func("rna_ID_owner_editable_if_in_bmain")
      .label("Name")
      .description("Modifier name")
      .update(NC_OBJECT | ND_MODIFIER | NA_RENAME, "rna_Modifier_name_update")
      .name_property();

  /* enums */
  srna.add_enum("type")
      .editable(false)
      .sdna("type")
      .items(rna_enum_object_modifier_type_items)
      .label("Type");

  /* flags */
  srna.add_bool("show_viewport")
      .sdna("mode", eModifierMode_Realtime)
      .label("Realtime")
      .description("Display modifier in viewport")
      .library_editable()
      .overridable_library()
      .update(NC_OBJECT | ND_MODIFIER, "rna_Modifier_update")
      .icon(ICON_RESTRICT_VIEW_ON, 1);

  srna.add_bool("show_render")
      .sdna("mode", eModifierMode_Render)
      .overridable_library()
      .label("Render")
      .description("Use modifier during render")
      .icon(ICON_RESTRICT_RENDER_ON, 1)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("show_in_editmode")
      .sdna("mode", eModifierMode_Editmode)
      .label("Edit Mode")
      .description("Display modifier in Edit mode")
      .update("rna_Modifier_update")
      .icon(ICON_EDITMODE_HLT);

  srna.add_bool("show_on_cage")
      .sdna("mode", eModifierMode_OnCage)
      .label("On Cage")
      .description("Adjust edit cage to modifier result")
      .icon(ICON_MESH_DATA)
      .update("rna_Modifier_update");

  srna.add_bool("show_expanded")
      .funcs("rna_Modifier_show_expanded_get", "rna_Modifier_show_expanded_set")
      .no_deg_update()
      .sdna("ui_expand_flag")
      .overridable_library()
      .label("Expanded")
      .description("Set modifier expanded in the user interface")
      .icon(ICON_RIGHTARROW, 1)
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_active")
      .sdna("flag", eModifierFlag_Active)
      .funcs(nullptr, "rna_Modifier_is_active_set")
      .no_deg_update()
      .animatable(false)
      .overridable_library()
      .label("Active")
      .description("The active modifier in the list")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("use_pin_to_last")
      .sdna("flag", eModifierFlag_PinLast)
      .funcs(nullptr, "rna_Modifier_use_pin_to_last_set")
      .no_deg_update()
      .animatable(false)
      .label("Pin to Last")
      .description("Keep the modifier at the end of the list")
      .update(NC_OBJECT | ND_MODIFIER);

  srna.add_bool("is_override_data")
      .label("Override Modifier")
      .description(
          "In a local override object, whether this modifier comes from the linked "
          "reference object, or is local to the override")
      .editable(false)
      .sdna_negative("flag", eModifierFlag_OverrideLibrary_Local);

  srna.add_bool("use_apply_on_spline")
      .sdna("mode", eModifierMode_ApplyOnSpline)
      .label("Apply on Spline")
      .description(
          "Apply this and all preceding deformation modifiers on splines' points rather than "
          "on filled curve/surface")
      .icon(ICON_SURFACE_DATA)
      .update("rna_Modifier_update");

  srna.add_float("execution_time", PROP_TIME_ABSOLUTE)
      .animatable(false)
      .editable(false)
      .label("Execution Time")
      .description(
          "Time in seconds that the modifier took to evaluate. This is only set on evaluated "
          "objects. "
          "If multiple modifiers run in parallel, execution time is not a reliable metric.");

  srna.add_int("persistent_uid")
      .editable(false)
      .label("Persistent UID")
      .description(
          "Uniquely identifies the modifier within the modifier stack that it is part of");

  /* types */
  rna_def_modifier_subsurf(brna);
  rna_def_modifier_lattice(brna);
  rna_def_modifier_curve(brna);
  rna_def_modifier_build(brna);
  rna_def_modifier_mirror(brna);
  rna_def_modifier_decimate(brna);
  rna_def_modifier_wave(brna);
  rna_def_modifier_armature(brna);
  rna_def_modifier_hook(brna);
  rna_def_modifier_softbody(brna);
  rna_def_modifier_boolean(brna);
  rna_def_modifier_array(brna);
  rna_def_modifier_edgesplit(brna);
  rna_def_modifier_displace(brna);
  rna_def_modifier_uvproject(brna);
  rna_def_modifier_smooth(brna);
  rna_def_modifier_correctivesmooth(brna);
  rna_def_modifier_cast(brna);
  rna_def_modifier_meshdeform(brna);
  rna_def_modifier_particlesystem(brna);
  rna_def_modifier_particleinstance(brna);
  rna_def_modifier_explode(brna);
  rna_def_modifier_cloth(brna);
  rna_def_modifier_collision(brna);
  rna_def_modifier_bevel(brna);
  rna_def_modifier_shrinkwrap(brna);
  rna_def_modifier_mask(brna);
  rna_def_modifier_simpledeform(brna);
  rna_def_modifier_warp(brna);
  rna_def_modifier_multires(brna);
  rna_def_modifier_surface(brna);
  rna_def_modifier_fluid(brna);
  rna_def_modifier_solidify(brna);
  rna_def_modifier_screw(brna);
  rna_def_modifier_uvwarp(brna);
  rna_def_modifier_weightvgedit(brna);
  rna_def_modifier_weightvgmix(brna);
  rna_def_modifier_weightvgproximity(brna);
  rna_def_modifier_dynamic_paint(brna);
  rna_def_modifier_ocean(brna);
  rna_def_modifier_remesh(brna);
  rna_def_modifier_skin(brna);
  rna_def_modifier_laplaciansmooth(brna);
  rna_def_modifier_triangulate(brna);
  rna_def_modifier_meshcache(brna);
  rna_def_modifier_laplaciandeform(brna);
  rna_def_modifier_weld(brna);
  rna_def_modifier_wireframe(brna);
  rna_def_modifier_datatransfer(brna);
  rna_def_modifier_normaledit(brna);
  rna_def_modifier_meshseqcache(brna);
  rna_def_modifier_surfacedeform(brna);
  rna_def_modifier_weightednormal(brna);
  rna_def_modifier_nodes(brna);
  rna_def_modifier_mesh_to_volume(brna);
  rna_def_modifier_volume_displace(brna);
  rna_def_modifier_volume_to_mesh(brna);
  rna_def_modifier_grease_pencil_opacity(brna);
  rna_def_modifier_grease_pencil_subdiv(brna);
  rna_def_modifier_grease_pencil_color(brna);
  rna_def_modifier_grease_pencil_tint(brna);
  rna_def_modifier_grease_pencil_smooth(brna);
  rna_def_modifier_grease_pencil_offset(brna);
  rna_def_modifier_grease_pencil_noise(brna);
  rna_def_modifier_grease_pencil_mirror(brna);
  rna_def_modifier_grease_pencil_thickness(brna);
  rna_def_modifier_grease_pencil_lattice(brna);
  rna_def_modifier_grease_pencil_dash_segment(brna);
  rna_def_modifier_grease_pencil_dash(brna);
  rna_def_modifier_grease_pencil_multiply(brna);
  rna_def_modifier_grease_pencil_length(brna);
  rna_def_modifier_grease_pencil_weight_angle(brna);
  rna_def_modifier_grease_pencil_array(brna);
  rna_def_modifier_grease_pencil_weight_proximity(brna);
  rna_def_modifier_grease_pencil_hook(brna);
  rna_def_modifier_grease_pencil_lineart(brna);
  rna_def_modifier_grease_pencil_armature(brna);
  rna_def_modifier_grease_pencil_time_segment(brna);
  rna_def_modifier_grease_pencil_time(brna);
  rna_def_modifier_grease_pencil_simplify(brna);
  rna_def_modifier_grease_pencil_envelope(brna);
  rna_def_modifier_grease_pencil_outline(brna);
  rna_def_modifier_grease_pencil_shrinkwrap(brna);
  rna_def_modifier_grease_pencil_build(brna);
  rna_def_modifier_grease_pencil_texture(brna);
}

}  // namespace blender

#endif
