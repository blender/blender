/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup balembic
 */

#include "abc_writer_mesh.h"
#include "abc_hierarchy_iterator.h"
#include "intern/abc_axis_conversion.h"
#include "intern/abc_util.h"

#include "BKE_anonymous_attribute_id.hh"
#include "BKE_attribute.h"
#include "BKE_attribute.hh"
#include "BKE_lib_id.hh"
#include "BKE_material.hh"
#include "BKE_mesh.hh"
#include "BKE_mesh_wrapper.hh"
#include "BKE_object.hh"
#include "BKE_subdiv.hh"
#include "BKE_subdiv_modifier.hh"

#include "bmesh.hh"
#include "bmesh_tools.hh"

#include "DNA_customdata_types.h"
#include "DNA_material_types.h"
#include "DNA_mesh_types.h"
#include "DNA_modifier_types.h"
#include "DNA_object_types.h"

#include "CLG_log.h"

namespace blender {

static CLG_LogRef LOG = {"io.alembic"};

using Alembic::Abc::FloatArraySample;
using Alembic::Abc::Int32ArraySample;
using Alembic::Abc::OObject;
using Alembic::Abc::V2fArraySample;
using Alembic::Abc::V3fArraySample;

using Alembic::AbcGeom::kFacevaryingScope;
using Alembic::AbcGeom::OBoolProperty;
using Alembic::AbcGeom::OCompoundProperty;
using Alembic::AbcGeom::OFaceSet;
using Alembic::AbcGeom::OFaceSetSchema;
using Alembic::AbcGeom::OInt32Property;
using Alembic::AbcGeom::ON3fGeomParam;
using Alembic::AbcGeom::OPolyMesh;
using Alembic::AbcGeom::OPolyMeshSchema;
using Alembic::AbcGeom::OStringProperty;
using Alembic::AbcGeom::OSubD;
using Alembic::AbcGeom::OSubDSchema;
using Alembic::AbcGeom::OV2fGeomParam;
using Alembic::AbcGeom::UInt32ArraySample;

namespace io::alembic {

/* NOTE: Alembic's polygon winding order is clockwise, to match with RenderMan. */

static void get_topology(Mesh *mesh,
                         std::vector<int32_t> &face_verts,
                         std::vector<int32_t> &loop_counts);
static void get_edge_creases(Mesh *mesh,
                             std::vector<int32_t> &indices,
                             std::vector<int32_t> &lengths,
                             std::vector<float> &sharpnesses);
static void get_vert_creases(Mesh *mesh,
                             std::vector<int32_t> &indices,
                             std::vector<float> &sharpnesses);
static void get_loop_normals(const Mesh *mesh, std::vector<Imath::V3f> &normals);

/* Get the last subdiv modifier ignoring subsequent particle systems modifiers, regardless of
 * enable/disable status.
 * TODO(kevindietrich) : deduplicate this with USD, but USD does not ignore particle systems. */
static const SubsurfModifierData *get_last_subdiv_modifier(eEvaluationMode eval_mode, Object *obj)
{
  BLI_assert(obj);

  /* Return the subdiv modifier if it is the last modifier and has
   * the required mode enabled. */

  ModifierData *md = obj->modifiers.last();

  while (md != nullptr) {
    if (md->type != eModifierType_ParticleSystem) {
      break;
    }
    md = md->prev;
  }

  if (!md) {
    return nullptr;
  }

  /* Determine if the modifier is enabled for the current evaluation mode. */
  ModifierMode mod_mode = (eval_mode == DAG_EVAL_RENDER) ? eModifierMode_Render :
                                                           eModifierMode_Realtime;

  if ((md->mode & mod_mode) != mod_mode) {
    return nullptr;
  }

  if (md->type == eModifierType_Subsurf) {
    return reinterpret_cast<SubsurfModifierData *>(md);
  }

  return nullptr;
}

ABCGenericMeshWriter::ABCGenericMeshWriter(const ABCWriterConstructorArgs &args)
    : ABCAbstractWriter(args), is_subd_(false)
{
}

void ABCGenericMeshWriter::create_alembic_objects(const HierarchyContext *context)
{
  if (export_as_subdivision_surface(context->object)) {
    is_subd_ = args_.export_params->use_subdiv_schema;
  }

  if (is_subd_) {
    CLOG_DEBUG(&LOG, "exporting OSubD %s", args_.abc_path.c_str());
    abc_subdiv_ = OSubD(args_.abc_parent, args_.abc_name, timesample_index_);
    abc_subdiv_schema_ = abc_subdiv_.getSchema();

    abc_custom_data_container_ = abc_subdiv_schema_.getUserProperties();
    abc_subdiv_render_levels_ = OInt32Property(
        abc_custom_data_container_, "subdivRenderLevels", timesample_index_);
    abc_subdiv_viewport_levels_ = OInt32Property(
        abc_custom_data_container_, "subdivViewportLevels", timesample_index_);
  }
  else {
    CLOG_DEBUG(&LOG, "exporting OPolyMesh %s", args_.abc_path.c_str());
    abc_poly_mesh_ = OPolyMesh(args_.abc_parent, args_.abc_name, timesample_index_);
    abc_poly_mesh_schema_ = abc_poly_mesh_.getSchema();

    abc_custom_data_container_ = abc_poly_mesh_.getSchema().getUserProperties();
    OBoolProperty type(abc_custom_data_container_, "meshtype");
    type.set(subsurf_modifier_ == nullptr);
  }

  if (context->object->data->id_type() == ID_ME) {
    Mesh *mesh = id_cast<Mesh *>(context->object->data);
    if (mesh->active_color_attribute && mesh->default_color_attribute) {
      /* We need to the get the valid versions of the names as the attributes are exported with
       * validated names. */
      OStringProperty active_color_attribute(abc_custom_data_container_,
                                             ABC_ACTIVE_COLOR_ATTRIBUTE_PROPNAME);
      active_color_attribute.set(get_valid_abc_name(mesh->active_color_attribute));

      OStringProperty default_color_attribute(abc_custom_data_container_,
                                              ABC_DEFAULT_COLOR_ATTRIBUTE_PROPNAME);
      default_color_attribute.set(get_valid_abc_name(mesh->default_color_attribute));
    }
  }
}

Alembic::Abc::OObject ABCGenericMeshWriter::get_alembic_object() const
{
  if (is_subd_) {
    return abc_subdiv_;
  }
  return abc_poly_mesh_;
}

Alembic::Abc::OCompoundProperty ABCGenericMeshWriter::abc_prop_for_custom_props()
{
  if (is_subd_) {
    return abc_schema_prop_for_custom_props(abc_subdiv_schema_);
  }
  return abc_schema_prop_for_custom_props(abc_poly_mesh_schema_);
}

bool ABCGenericMeshWriter::export_as_subdivision_surface(Object *ob_eval) const
{
  if (args_.export_params->apply_subdiv || ob_eval->type != OB_MESH) {
    return false;
  }

  /* A subdivision surface modifier at the end of the stack is not applied in the
   * evaluated mesh, but only stores its settings for lazy evaluation. */
  const Mesh *mesh = BKE_object_get_evaluated_mesh_no_subsurf(ob_eval);
  if (mesh == nullptr || mesh->runtime->subsurf_runtime_data == nullptr) {
    return false;
  }
  return !mesh->runtime->subsurf_runtime_data->settings.is_simple;
}

bool ABCGenericMeshWriter::is_supported(const HierarchyContext *context) const
{
  return context->is_object_visible(args_.export_params->evaluation_mode);
}

void ABCGenericMeshWriter::do_write(HierarchyContext &context)
{
  Object *object = context.object;
  bool needsfree = false;

  Mesh *mesh = get_export_mesh(object, needsfree);

  if (mesh == nullptr) {
    return;
  }

  /* Ensure data exists if currently in edit mode. */
  if (mesh->runtime->wrapper_type == ME_WRAPPER_TYPE_BMESH) {
    BKE_mesh_wrapper_ensure_mdata(mesh);
  }

  if (args_.export_params->triangulate) {
    const bool tag_only = false;
    const int quad_method = args_.export_params->quad_method;
    const int ngon_method = args_.export_params->ngon_method;

    BMeshCreateParams bmesh_create_params{};
    BMeshFromMeshParams bmesh_from_mesh_params{};
    bmesh_from_mesh_params.calc_face_normal = true;
    bmesh_from_mesh_params.calc_vert_normal = true;
    BMesh *bm = BKE_mesh_to_bmesh_ex(mesh, &bmesh_create_params, &bmesh_from_mesh_params);

    BM_mesh_triangulate(bm, quad_method, ngon_method, 4, tag_only, nullptr, nullptr, nullptr);

    Mesh *triangulated_mesh = BKE_mesh_from_bmesh_for_eval_nomain(bm, nullptr, mesh);
    BM_mesh_free(bm);

    if (needsfree) {
      free_export_mesh(mesh);
    }
    mesh = triangulated_mesh;
    needsfree = true;
  }

  m_custom_data_config.pack_uvs = args_.export_params->packuv;
  m_custom_data_config.mesh = mesh;
  m_custom_data_config.face_offsets = mesh->face_offsets_for_write().data();
  m_custom_data_config.corner_verts = mesh->corner_verts_for_write().data();
  m_custom_data_config.faces_num = mesh->faces_num;
  m_custom_data_config.totloop = mesh->corners_num;
  m_custom_data_config.totvert = mesh->verts_num;
  m_custom_data_config.timesample_index = timesample_index_;

  try {
    if (is_subd_) {
      write_subd(context, mesh);
    }
    else {
      write_mesh(context, mesh);
    }

    if (needsfree) {
      free_export_mesh(mesh);
    }
  }
  catch (...) {
    if (needsfree) {
      free_export_mesh(mesh);
    }
    throw;
  }
}

void ABCGenericMeshWriter::free_export_mesh(Mesh *mesh)
{
  BKE_id_free(nullptr, mesh);
}

void ABCGenericMeshWriter::write_mesh(HierarchyContext &context, Mesh *mesh)
{
  std::vector<Imath::V3f> points, normals;
  std::vector<int32_t> face_verts, loop_counts;
  std::vector<Imath::V3f> velocities;

  get_positions(mesh->vert_positions(), points);
  get_topology(mesh, face_verts, loop_counts);

  if (args_.export_params->face_sets) {
    write_face_sets(context.object, mesh, abc_poly_mesh_schema_);
  }

  OPolyMeshSchema::Sample mesh_sample = OPolyMeshSchema::Sample(
      V3fArraySample(points), Int32ArraySample(face_verts), Int32ArraySample(loop_counts));

  UVSample uvs_and_indices;

  if (args_.export_params->uvs) {
    const char *name = get_uv_sample(uvs_and_indices, m_custom_data_config, *mesh);

    if (!uvs_and_indices.indices.empty() && !uvs_and_indices.uvs.empty()) {
      OV2fGeomParam::Sample uv_sample;
      uv_sample.setVals(V2fArraySample(uvs_and_indices.uvs));
      uv_sample.setIndices(UInt32ArraySample(uvs_and_indices.indices));
      uv_sample.setScope(kFacevaryingScope);

      abc_poly_mesh_schema_.setUVSourceName(name);
      mesh_sample.setUVs(uv_sample);
    }

    write_uv_maps(abc_poly_mesh_schema_.getArbGeomParams(), m_custom_data_config, *mesh);
  }

  if (args_.export_params->normals) {
    get_loop_normals(mesh, normals);

    ON3fGeomParam::Sample normals_sample;
    if (!normals.empty()) {
      normals_sample.setScope(kFacevaryingScope);
      normals_sample.setVals(V3fArraySample(normals));
    }

    mesh_sample.setNormals(normals_sample);
  }

  if (args_.export_params->orcos) {
    write_generated_coordinates(abc_poly_mesh_schema_.getArbGeomParams(), m_custom_data_config);
  }

  if (get_velocities(mesh->attributes(), velocities)) {
    mesh_sample.setVelocities(V3fArraySample(velocities));
  }

  update_bounding_box(context.object);
  mesh_sample.setSelfBounds(bounding_box_);

  abc_poly_mesh_schema_.set(mesh_sample);

  write_arb_geo_params(mesh, *context.object, abc_poly_mesh_schema_.getNumSamples());
}

void ABCGenericMeshWriter::write_subd(HierarchyContext &context, Mesh *mesh)
{
  std::vector<float> edge_crease_sharpness, vert_crease_sharpness;
  std::vector<Imath::V3f> points;
  std::vector<int32_t> face_verts, loop_counts;
  std::vector<int32_t> edge_crease_indices, edge_crease_lengths, vert_crease_indices;

  get_positions(mesh->vert_positions(), points);
  get_topology(mesh, face_verts, loop_counts);
  get_edge_creases(mesh, edge_crease_indices, edge_crease_lengths, edge_crease_sharpness);
  get_vert_creases(mesh, vert_crease_indices, vert_crease_sharpness);

  if (args_.export_params->face_sets) {
    write_face_sets(context.object, mesh, abc_subdiv_schema_);
  }

  OSubDSchema::Sample subdiv_sample = OSubDSchema::Sample(
      V3fArraySample(points), Int32ArraySample(face_verts), Int32ArraySample(loop_counts));

  UVSample sample;
  if (args_.export_params->uvs) {
    const char *name = get_uv_sample(sample, m_custom_data_config, *mesh);

    if (!sample.indices.empty() && !sample.uvs.empty()) {
      OV2fGeomParam::Sample uv_sample;
      uv_sample.setVals(V2fArraySample(sample.uvs));
      uv_sample.setIndices(UInt32ArraySample(sample.indices));
      uv_sample.setScope(kFacevaryingScope);

      abc_subdiv_schema_.setUVSourceName(name);
      subdiv_sample.setUVs(uv_sample);
    }

    write_uv_maps(abc_subdiv_schema_.getArbGeomParams(), m_custom_data_config, *mesh);
  }

  if (args_.export_params->orcos) {
    write_generated_coordinates(abc_subdiv_schema_.getArbGeomParams(), m_custom_data_config);
  }

  if (!edge_crease_indices.empty()) {
    subdiv_sample.setCreaseIndices(Int32ArraySample(edge_crease_indices));
    subdiv_sample.setCreaseLengths(Int32ArraySample(edge_crease_lengths));
    subdiv_sample.setCreaseSharpnesses(FloatArraySample(edge_crease_sharpness));
  }

  if (!vert_crease_indices.empty()) {
    subdiv_sample.setCornerIndices(Int32ArraySample(vert_crease_indices));
    subdiv_sample.setCornerSharpnesses(FloatArraySample(vert_crease_sharpness));
  }

  const SubsurfModifierData *subsurf_data = get_last_subdiv_modifier(
      args_.export_params->evaluation_mode, context.object);

  if (subsurf_data) {
    AbcFaceVaryingInterpolateBoundary fvar_interpolate_boundary =
        AbcFaceVaryingInterpolateBoundary::ALL;
    AbcInterpolateBoundary interpolate_boundary = AbcInterpolateBoundary::NONE;
    int propagate_corners = 0;

    /* Confusingly, ALL is NONE and NONE is ALL. */
    switch (subsurf_data->uv_smooth) {
      case SUBSURF_UV_SMOOTH_NONE:
        fvar_interpolate_boundary = AbcFaceVaryingInterpolateBoundary::ALL;
        break;
      case SUBSURF_UV_SMOOTH_PRESERVE_CORNERS:
      case SUBSURF_UV_SMOOTH_PRESERVE_CORNERS_AND_JUNCTIONS:
        fvar_interpolate_boundary = AbcFaceVaryingInterpolateBoundary::EDGE_AND_CORNERS;
        break;
      case SUBSURF_UV_SMOOTH_PRESERVE_CORNERS_JUNCTIONS_AND_CONCAVE:
        fvar_interpolate_boundary = AbcFaceVaryingInterpolateBoundary::EDGE_AND_CORNERS;
        propagate_corners = 1;
        break;
      case SUBSURF_UV_SMOOTH_PRESERVE_BOUNDARIES:
        fvar_interpolate_boundary = AbcFaceVaryingInterpolateBoundary::BOUNDARIES;
        break;
      case SUBSURF_UV_SMOOTH_ALL:
        fvar_interpolate_boundary = AbcFaceVaryingInterpolateBoundary::NONE;
        break;
    }

    switch (subsurf_data->boundary_smooth) {
      case SUBSURF_BOUNDARY_SMOOTH_PRESERVE_CORNERS:
        interpolate_boundary = AbcInterpolateBoundary::EDGE_AND_CORNERS;
        break;
      case SUBSURF_BOUNDARY_SMOOTH_ALL:
        interpolate_boundary = AbcInterpolateBoundary::EDGE_ONLY;
        break;
    }

    subdiv_sample.setFaceVaryingInterpolateBoundary(int(fvar_interpolate_boundary));
    subdiv_sample.setFaceVaryingPropagateCorners(propagate_corners);
    subdiv_sample.setInterpolateBoundary(int(interpolate_boundary));

    abc_subdiv_viewport_levels_.set(subsurf_data->levels);
    abc_subdiv_render_levels_.set(subsurf_data->renderLevels);
  }

  update_bounding_box(context.object);
  subdiv_sample.setSelfBounds(bounding_box_);
  abc_subdiv_schema_.set(subdiv_sample);

  write_arb_geo_params(mesh, *context.object, abc_subdiv_schema_.getNumSamples());
}

static void write_empty_samples(OFaceSet &face_set, const size_t num_geom_samples)
{
  OFaceSetSchema &face_set_schema = face_set.getSchema();
  OFaceSetSchema::Sample samp;

  /* Write empty samples for missing frames.
   * NOTE: we need a non-null pointer for the array sample otherwise Alembic will treat it as a
   * null sample and either throw an exception on the first frame, or reuse the last frame's
   * data. */
  static int address_for_empty_sample = 0;
  samp.setFaces(Int32ArraySample(&address_for_empty_sample, 0));
  for (size_t i = face_set_schema.getNumSamples(); i < num_geom_samples; i++) {
    face_set_schema.set(samp);
  }
}

template<typename Schema>
void ABCGenericMeshWriter::write_face_sets(Object *object, Mesh *mesh, Schema &schema)
{
  std::map<std::string, std::vector<int32_t>> geo_groups;
  get_geo_groups(object, mesh, geo_groups);

  std::map<std::string, std::vector<int32_t>>::iterator it;
  for (it = geo_groups.begin(); it != geo_groups.end(); ++it) {
    OFaceSet face_set;
    if (schema.hasFaceSet(it->first)) {
      face_set = schema.getFaceSet(it->first);
    }
    else {
      face_set = schema.createFaceSet(it->first);
      face_set_names_.append(it->first);
    }

    write_empty_samples(face_set, schema.getNumSamples());

    OFaceSetSchema &face_set_schema = face_set.getSchema();
    face_set_schema.setTimeSampling(timesample_index());

    OFaceSetSchema::Sample samp;
    samp.setFaces(Int32ArraySample(it->second));
    face_set_schema.set(samp);
  }

  /* Write empty samples for face sets which were not used in this frame. */
  for (const std::string &name : face_set_names_) {
    OFaceSet face_set = schema.getFaceSet(name);
    /* +1 because we wrote a sample above. */
    write_empty_samples(face_set, schema.getNumSamples() + 1);
  }
}

void ABCGenericMeshWriter::write_arb_geo_params(Mesh *mesh,
                                                const Object &object,
                                                const size_t num_geom_samples)
{
  OCompoundProperty arb_geom_params;
  if (is_subd_) {
    arb_geom_params = abc_subdiv_.getSchema().getArbGeomParams();
  }
  else {
    arb_geom_params = abc_poly_mesh_.getSchema().getArbGeomParams();
  }

  const bke::AttributeAccessor attributes = mesh->attributes();

  if (attribute_maps_) {
    /* Write empty samples for attributes up until this frame, so everything lines up. */
    BLI_assert(num_geom_samples >= 1);
    attribute_maps_->write_empty_samples(num_geom_samples - 1);
  }

  attributes.foreach_attribute([&](const bke::AttributeIter &iter) {
    /* Skip "internal" Blender properties and attributes dealt with elsewhere.
     * Skip edge domain because Alembic doesn't have a good conversion for them. */
    if (iter.name[0] == '.' || bke::attribute_name_is_anonymous(iter.name) ||
        iter.domain == bke::AttrDomain::Edge ||
        ELEM(iter.name,
             "position",
             "material_index",
             "velocity",
             "crease_vert",
             "custom_normal",
             "sharp_face"))
    {
      return;
    }

    if (iter.domain == bke::AttrDomain::Corner) {
      if (iter.data_type == bke::AttrType::Float2) {
        /* UVs are written on a different path. */
        return;
      }

      if (ELEM(iter.data_type, bke::AttrType::ColorByte, bke::AttrType::ColorFloat)) {
        if (!args_.export_params->vcolors) {
          return;
        }
      }
    }

    AttributeParamMaps &param_maps = get_attribute_param_maps();
    /* Pass num_geom_samples - 1 so we write empty samples up until this frame. */
    BLI_assert(num_geom_samples >= 1);
    create_geom_param_for_attribute(arb_geom_params,
                                    param_maps,
                                    iter,
                                    timesample_index(),
                                    mesh->faces(),
                                    BKE_id_name(object.id),
                                    num_geom_samples - 1);
  });

  if (attribute_maps_) {
    /* If an attribute was missing this frame, write empty samples for it.
     * This is mostly to ensure that attributes have the same number of samples as the geometry
     * data if some disappear midway in the animation and never come back. */
    attribute_maps_->write_empty_samples(num_geom_samples);
  }
}

AttributeParamMaps &ABCGenericMeshWriter::get_attribute_param_maps()
{
  if (!attribute_maps_) {
    attribute_maps_ = std::make_unique<AttributeParamMaps>();
  }
  return *attribute_maps_.get();
}

void ABCGenericMeshWriter::get_geo_groups(Object *object,
                                          Mesh *mesh,
                                          std::map<std::string, std::vector<int32_t>> &geo_groups)
{
  const bke::AttributeAccessor attributes = mesh->attributes();
  const VArraySpan<int> material_indices = *attributes.lookup_or_default<int>(
      "material_index", bke::AttrDomain::Face, 0);

  for (const int i : material_indices.index_range()) {
    short mnr = material_indices[i];

    Material *mat = BKE_object_material_get_eval(object, mnr + 1);

    if (!mat) {
      continue;
    }

    std::string name = args_.hierarchy_iterator->get_id_name(&mat->id);

    if (!geo_groups.contains(name)) {
      std::vector<int32_t> faceArray;
      geo_groups[name] = faceArray;
    }

    geo_groups[name].push_back(i);
  }

  if (geo_groups.empty()) {
    Material *mat = BKE_object_material_get_eval(object, 1);

    std::string name = (mat) ? args_.hierarchy_iterator->get_id_name(&mat->id) : "default";

    std::vector<int32_t> faceArray;

    for (int i = 0, e = mesh->faces().size(); i < e; i++) {
      faceArray.push_back(i);
    }

    geo_groups[name] = faceArray;
  }
}

/* NOTE: Alembic's polygon winding order is clockwise, to match with RenderMan. */

static void get_topology(Mesh *mesh,
                         std::vector<int32_t> &face_verts,
                         std::vector<int32_t> &loop_counts)
{
  const OffsetIndices faces = mesh->faces();
  const Span<int> corner_verts = mesh->corner_verts();

  face_verts.clear();
  loop_counts.clear();
  face_verts.reserve(corner_verts.size());
  loop_counts.reserve(faces.size());

  /* NOTE: data needs to be written in the reverse order. */
  for (const int i : faces.index_range()) {
    const IndexRange face = faces[i];
    loop_counts.push_back(face.size());

    int corner = face.start() + (face.size() - 1);
    for (int j = 0; j < face.size(); j++, corner--) {
      face_verts.push_back(corner_verts[corner]);
    }
  }
}

static void get_edge_creases(Mesh *mesh,
                             std::vector<int32_t> &indices,
                             std::vector<int32_t> &lengths,
                             std::vector<float> &sharpnesses)
{
  indices.clear();
  lengths.clear();
  sharpnesses.clear();

  const bke::AttributeAccessor attributes = mesh->attributes();
  const bke::AttributeReader attribute = attributes.lookup<float>("crease_edge",
                                                                  bke::AttrDomain::Edge);
  if (!attribute) {
    return;
  }
  const VArraySpan creases(*attribute);
  const Span<int2> edges = mesh->edges();
  for (const int i : edges.index_range()) {
    const float crease = std::clamp(creases[i], 0.0f, 1.0f);

    if (crease != 0.0f) {
      indices.push_back(edges[i][0]);
      indices.push_back(edges[i][1]);
      sharpnesses.push_back(bke::subdiv::crease_to_sharpness(crease));
    }
  }

  lengths.resize(sharpnesses.size(), 2);
}

static void get_vert_creases(Mesh *mesh,
                             std::vector<int32_t> &indices,
                             std::vector<float> &sharpnesses)
{
  indices.clear();
  sharpnesses.clear();

  const bke::AttributeAccessor attributes = mesh->attributes();
  const bke::AttributeReader attribute = attributes.lookup<float>("crease_vert",
                                                                  bke::AttrDomain::Point);
  if (!attribute) {
    return;
  }
  const VArraySpan creases(*attribute);
  for (const int i : creases.index_range()) {
    const float crease = std::clamp(creases[i], 0.0f, 1.0f);

    if (crease != 0.0f) {
      indices.push_back(i);
      sharpnesses.push_back(bke::subdiv::crease_to_sharpness(crease));
    }
  }
}

static void get_loop_normals(const Mesh *mesh, std::vector<Imath::V3f> &normals)
{
  normals.clear();

  switch (mesh->normals_domain()) {
    case bke::MeshNormalDomain::Point: {
      /* If all faces are smooth shaded, and there are no custom normals, we don't need to
       * export normals at all. This is also done by other software, see #71246. */
      break;
    }
    case bke::MeshNormalDomain::Face: {
      normals.resize(mesh->corners_num);
      MutableSpan dst_normals(reinterpret_cast<float3 *>(normals.data()), normals.size());

      const OffsetIndices faces = mesh->faces();
      const Span<float3> face_normals = mesh->face_normals();
      threading::parallel_for(faces.index_range(), 1024, [&](const IndexRange range) {
        for (const int i : range) {
          float3 y_up;
          copy_yup_from_zup(y_up, face_normals[i]);
          dst_normals.slice(faces[i]).fill(y_up);
        }
      });
      break;
    }
    case bke::MeshNormalDomain::Corner: {
      normals.resize(mesh->corners_num);
      MutableSpan dst_normals(reinterpret_cast<float3 *>(normals.data()), normals.size());

      /* NOTE: data needs to be written in the reverse order. */
      const OffsetIndices faces = mesh->faces();
      const Span<float3> corner_normals = mesh->corner_normals();
      threading::parallel_for(faces.index_range(), 1024, [&](const IndexRange range) {
        for (const int i : range) {
          const IndexRange face = faces[i];
          for (const int i : face.index_range()) {
            copy_yup_from_zup(dst_normals[face.last(i)], corner_normals[face[i]]);
          }
        }
      });
      break;
    }
  }
}

ABCMeshWriter::ABCMeshWriter(const ABCWriterConstructorArgs &args) : ABCGenericMeshWriter(args) {}

Mesh *ABCMeshWriter::get_export_mesh(Object *object_eval, bool & /*r_needsfree*/)
{
  Mesh *mesh = BKE_object_get_evaluated_mesh_no_subsurf(object_eval);
  if (mesh == nullptr || export_as_subdivision_surface(object_eval)) {
    return mesh;
  }
  return BKE_mesh_wrapper_ensure_subdivision(mesh);
}

}  // namespace io::alembic
}  // namespace blender
