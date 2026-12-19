/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "DNA_node_types.h"
#include "DNA_scene_types.h"

#include "BLI_path_utils.hh"

#ifdef WITH_PYTHON
#  include "BPY_extern.hh"
#endif

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "UI_interface_c.hh"

#include "RE_engine.h"

namespace blender {

static const EnumPropertyItem rna_enum_bake_pass_type_items_data[] = {
    {SCE_PASS_COMBINED, "COMBINED", 0, "Combined", ""},
    {SCE_PASS_AO, "AO", 0, "Ambient Occlusion", ""},
    {SCE_PASS_SHADOW, "SHADOW", 0, "Shadow", ""},
    {SCE_PASS_POSITION, "POSITION", 0, "Position", ""},
    {SCE_PASS_NORMAL, "NORMAL", 0, "Normal", ""},
    {SCE_PASS_UV, "UV", 0, "UV", ""},
    {int(SCE_PASS_ROUGHNESS), "ROUGHNESS", 0, "ROUGHNESS", ""},
    {SCE_PASS_EMIT, "EMIT", 0, "Emission", ""},
    {SCE_PASS_ENVIRONMENT, "ENVIRONMENT", 0, "Environment", ""},
    {SCE_PASS_DIFFUSE_COLOR, "DIFFUSE", 0, "Diffuse", ""},
    {SCE_PASS_GLOSSY_COLOR, "GLOSSY", 0, "Glossy", ""},
    {SCE_PASS_TRANSM_COLOR, "TRANSMISSION", 0, "Transmission", ""},
};

const Span<EnumPropertyItem> rna_enum_bake_pass_type_items = rna_enum_bake_pass_type_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "MEM_guardedalloc.h"

#  include "RNA_access.hh"

#  include "BKE_appdir.hh"
#  include "BKE_context.hh"
#  include "BKE_image.hh"
#  include "BKE_image_metadata.hh"
#  include "BKE_report.hh"
#  include "BKE_scene.hh"

#  include "GPU_capabilities.hh"
#  include "GPU_shader.hh"
#  include "IMB_colormanagement.hh"
#  include "IMB_imbuf_types.hh"

#  include "DEG_depsgraph_query.hh"

#  include "ED_render.hh"

namespace blender {

/* RenderEngine Callbacks */

static void engine_tag_redraw(RenderEngine *engine)
{
  engine->flag |= RE_ENGINE_DO_DRAW;
}

static void engine_tag_update(RenderEngine *engine)
{
  engine->flag |= RE_ENGINE_DO_UPDATE;
}

static bool engine_support_display_space_shader(RenderEngine * /*engine*/, Scene * /*scene*/)
{
  return true;
}

static int engine_get_preview_pixel_size(RenderEngine * /*engine*/, Scene *scene)
{
  return BKE_render_preview_pixel_size(&scene->r);
}

static void engine_bind_display_space_shader(RenderEngine * /*engine*/, Scene * /*scene*/)
{
  gpu::Shader *shader = GPU_shader_get_builtin_shader(GPU_SHADER_3D_IMAGE);
  GPU_shader_bind(shader);
  /** \note "image" binding slot is 0. */
}

static void engine_unbind_display_space_shader(RenderEngine * /*engine*/)
{
  GPU_shader_unbind();
}

static void engine_update(RenderEngine *engine, Main *bmain, Depsgraph *depsgraph)
{
  extern FunctionRNA *rna_RenderEngine_update_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_update_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "data", &bmain);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_render(RenderEngine *engine, Depsgraph *depsgraph)
{
  extern FunctionRNA *rna_RenderEngine_render_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_render_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_render_frame_finish(RenderEngine *engine)
{
  extern FunctionRNA *rna_RenderEngine_render_frame_finish_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_render_frame_finish_func;

  RNA_parameter_list_create(&list, &ptr, func);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_draw(RenderEngine *engine, const bContext *context, Depsgraph *depsgraph)
{
  extern FunctionRNA *rna_RenderEngine_draw_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_draw_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &context);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_bake(RenderEngine *engine,
                        Depsgraph *depsgraph,
                        Object *object,
                        const int pass_type,
                        const int pass_filter,
                        const int width,
                        const int height)
{
  extern FunctionRNA *rna_RenderEngine_bake_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_bake_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  RNA_parameter_set_lookup(&list, "object", &object);
  RNA_parameter_set_lookup(&list, "pass_type", &pass_type);
  RNA_parameter_set_lookup(&list, "pass_filter", &pass_filter);
  RNA_parameter_set_lookup(&list, "width", &width);
  RNA_parameter_set_lookup(&list, "height", &height);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_view_update(RenderEngine *engine, const bContext *context, Depsgraph *depsgraph)
{
  extern FunctionRNA *rna_RenderEngine_view_update_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_view_update_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &context);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_view_pause(RenderEngine *engine, const bContext *context)
{
  extern FunctionRNA *rna_RenderEngine_view_pause_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_view_pause_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &context);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_view_resume(RenderEngine *engine, const bContext *context)
{
  extern FunctionRNA *rna_RenderEngine_view_resume_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_view_resume_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &context);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static eRenderEngineUseBackfaceCulling engine_view_use_backface_culling(RenderEngine *engine,
                                                                        Scene *scene)
{
  extern FunctionRNA *rna_RenderEngine_view_use_backface_culling_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_view_use_backface_culling_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "scene", &scene);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  void *ret;
  RNA_parameter_get_lookup(&list, "use_backface_culling", &ret);
  eRenderEngineUseBackfaceCulling use_backface_culling = eRenderEngineUseBackfaceCulling(
      *static_cast<int *>(ret));

  RNA_parameter_list_free(&list);

  return use_backface_culling;
}

static void engine_view_draw(RenderEngine *engine, const bContext *context, Depsgraph *depsgraph)
{
  extern FunctionRNA *rna_RenderEngine_view_draw_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_view_draw_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "context", &context);
  RNA_parameter_set_lookup(&list, "depsgraph", &depsgraph);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_update_script_node(RenderEngine *engine, bNodeTree *ntree, bNode *node)
{
  extern FunctionRNA *rna_RenderEngine_update_script_node_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  PointerRNA nodeptr = RNA_pointer_create_discrete(id_cast<ID *>(ntree), RNA_Node, node);
  func = rna_RenderEngine_update_script_node_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "node", &nodeptr);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_update_render_passes(RenderEngine *engine, Scene *scene, ViewLayer *view_layer)
{
  extern FunctionRNA *rna_RenderEngine_update_render_passes_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_update_render_passes_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "scene", &scene);
  RNA_parameter_set_lookup(&list, "renderlayer", &view_layer);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void engine_update_custom_camera(RenderEngine *engine, Camera *cam)
{
  extern FunctionRNA *rna_RenderEngine_update_custom_camera_func;
  ParameterList list;
  FunctionRNA *func;

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, engine->type->rna_ext.srna, engine);
  func = rna_RenderEngine_update_custom_camera_func;

  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "cam", &cam);
  engine->type->rna_ext.call(nullptr, &ptr, func, &list);

  RNA_parameter_list_free(&list);
}

/* RenderEngine registration */

static bool rna_RenderEngine_unregister(Main *bmain, StructRNA *type)
{
  RenderEngineType *et = static_cast<RenderEngineType *>(RNA_struct_blender_type_get(type));

  if (!et) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);

  /* Stop all renders in case we were using this one. */
  ED_render_engine_changed(bmain, false);
  RE_FreeAllPersistentData();

  RNA_struct_free_extension(type, &et->rna_ext);
  RNA_struct_free(&RNA_blender_rna_get(), type);
  BLI_freelinkN(&R_engines, et);
  return true;
}

static StructRNA *rna_RenderEngine_register(Main *bmain,
                                            ReportList *reports,
                                            void *data,
                                            const char *identifier,
                                            StructValidateFunc validate,
                                            StructCallbackFunc call,
                                            StructFreeFunc free)
{
  const char *error_prefix = "Registering render engine class:";
  RenderEngineType *et, dummy_et = {nullptr};
  RenderEngine dummy_engine = {nullptr};
  bool have_function[13];

  /* setup dummy engine & engine type to store static properties in */
  dummy_engine.type = &dummy_et;
  dummy_et.flag |= RE_USE_SHADING_NODES_CUSTOM;
  PointerRNA dummy_engine_ptr = RNA_pointer_create_discrete(
      nullptr, RNA_RenderEngine, &dummy_engine);

  /* validate the python class */
  if (validate(&dummy_engine_ptr, data, have_function) != 0) {
    return nullptr;
  }

  if (strlen(identifier) >= sizeof(dummy_et.idname)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "%s '%s' is too long, maximum length is %d",
                error_prefix,
                identifier,
                int(sizeof(dummy_et.idname)));
    return nullptr;
  }

  /* Check if we have registered this engine type before, and remove it. */
  et = static_cast<RenderEngineType *>(
      BLI_findstring(&R_engines, dummy_et.idname, offsetof(RenderEngineType, idname)));
  if (et) {
    BKE_reportf(reports,
                RPT_INFO,
                "%s '%s', bl_idname '%s' has been registered before, unregistering previous",
                error_prefix,
                identifier,
                dummy_et.idname);

    StructRNA *srna = et->rna_ext.srna;
    if (!(srna && rna_RenderEngine_unregister(bmain, srna))) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "%s '%s', bl_idname '%s' %s",
                  error_prefix,
                  identifier,
                  dummy_et.idname,
                  srna ? "is built-in" : "could not be unregistered");
      return nullptr;
    }
  }

  /* create a new engine type */
  et = MEM_new_uninitialized<RenderEngineType>("Python render engine");
  memcpy(et, &dummy_et, sizeof(dummy_et));

  et->rna_ext.srna = rna::add_struct(&RNA_blender_rna_get(), et->idname, RNA_RenderEngine);
  et->rna_ext.data = data;
  et->rna_ext.call = call;
  et->rna_ext.free = free;
  RNA_struct_blender_type_set(et->rna_ext.srna, et);

  et->update = (have_function[0]) ? engine_update : nullptr;
  et->render = (have_function[1]) ? engine_render : nullptr;
  et->render_frame_finish = (have_function[2]) ? engine_render_frame_finish : nullptr;
  et->draw = (have_function[3]) ? engine_draw : nullptr;
  et->bake = (have_function[4]) ? engine_bake : nullptr;
  et->view_update = (have_function[5]) ? engine_view_update : nullptr;
  et->view_draw = (have_function[6]) ? engine_view_draw : nullptr;
  et->view_pause = (have_function[7]) ? engine_view_pause : nullptr;
  et->view_resume = (have_function[8]) ? engine_view_resume : nullptr;
  et->view_use_backface_culling = (have_function[9]) ? engine_view_use_backface_culling : nullptr;
  et->update_script_node = (have_function[10]) ? engine_update_script_node : nullptr;
  et->update_render_passes = (have_function[11]) ? engine_update_render_passes : nullptr;
  et->update_custom_camera = (have_function[12]) ? engine_update_custom_camera : nullptr;

  RE_engines_register(et);

  return et->rna_ext.srna;
}

static void **rna_RenderEngine_instance(PointerRNA *ptr)
{
  RenderEngine *engine = static_cast<RenderEngine *>(ptr->data);
  return &engine->py_instance;
}

static StructRNA *rna_RenderEngine_refine(PointerRNA *ptr)
{
  RenderEngine *engine = static_cast<RenderEngine *>(ptr->data);
  return (engine->type && engine->type->rna_ext.srna) ? engine->type->rna_ext.srna :
                                                        RNA_RenderEngine;
}

static void rna_RenderEngine_tempdir_get(PointerRNA * /*ptr*/, char *value)
{
  strcpy(value, BKE_tempdir_session());
}

static int rna_RenderEngine_tempdir_length(PointerRNA * /*ptr*/)
{
  return strlen(BKE_tempdir_session());
}

static PointerRNA rna_RenderEngine_render_get(PointerRNA *ptr)
{
  RenderEngine *engine = static_cast<RenderEngine *>(ptr->data);

  if (engine->re) {
    RenderData *r = RE_engine_get_render_data(engine->re);

    return RNA_pointer_create_with_parent(*ptr, RNA_RenderSettings, r);
  }
  return {};
}

static PointerRNA rna_RenderEngine_camera_override_get(PointerRNA *ptr)
{
  RenderEngine *engine = static_cast<RenderEngine *>(ptr->data);
  /* TODO(sergey): Shouldn't engine point to an evaluated datablocks already? */
  if (engine->re) {
    Object *cam = RE_GetCamera(engine->re);
    Object *cam_eval = DEG_get_evaluated(engine->depsgraph, cam);
    return RNA_id_pointer_create(reinterpret_cast<ID *>(cam_eval));
  }
  else {
    return RNA_id_pointer_create(reinterpret_cast<ID *>(engine->camera_override));
  }
}

static void rna_RenderEngine_engine_frame_set(RenderEngine *engine, int frame, float subframe)
{
#  ifdef WITH_PYTHON
  BPy_BEGIN_ALLOW_THREADS;
#  endif

  RE_engine_frame_set(engine, frame, subframe);

#  ifdef WITH_PYTHON
  BPy_END_ALLOW_THREADS;
#  endif
}

static void rna_RenderResult_views_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  RenderResult *rr = static_cast<RenderResult *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &rr->views, nullptr);
}

static void rna_RenderResult_layers_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  RenderResult *rr = static_cast<RenderResult *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &rr->layers, nullptr);
}

static void rna_RenderResult_stamp_data_add_field(RenderResult *rr,
                                                  const char *field,
                                                  const char *value)
{
  BKE_render_result_stamp_data(rr, field, value);
}

static void rna_RenderLayer_passes_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  RenderLayer *rl = static_cast<RenderLayer *>(ptr->data);
  rna_iterator_listbase_begin(iter, ptr, &rl->passes, nullptr);
}

static int rna_RenderPass_rect_get_length(const PointerRNA *ptr,
                                          int length[RNA_MAX_ARRAY_DIMENSION])
{
  const RenderPass *rpass = static_cast<RenderPass *>(ptr->data);

  length[0] = rpass->rectx * rpass->recty;
  length[1] = rpass->channels;

  return length[0] * length[1];
}

static void rna_RenderPass_rect_get(PointerRNA *ptr, float *values)
{
  RenderPass *rpass = static_cast<RenderPass *>(ptr->data);
  const size_t size_in_bytes = sizeof(float) * rpass->rectx * rpass->recty * rpass->channels;
  const float *buffer = rpass->ibuf ? rpass->ibuf->float_data() : nullptr;

  if (!buffer) {
    /* No float buffer to read from, initialize to all zeroes. */
    memset(values, 0, size_in_bytes);
    return;
  }

  memcpy(values, buffer, size_in_bytes);
}

void rna_RenderPass_rect_set(PointerRNA *ptr, const float *values)
{
  RenderPass *rpass = static_cast<RenderPass *>(ptr->data);
  float *buffer = rpass->ibuf ? rpass->ibuf->float_data_for_write() : nullptr;

  if (!buffer) {
    /* Only writing to an already existing buffer is supported. */
    return;
  }

  const size_t size_in_bytes = sizeof(float) * rpass->rectx * rpass->recty * rpass->channels;
  memcpy(buffer, values, size_in_bytes);
}

static RenderPass *rna_RenderPass_find_by_name(RenderLayer *rl, const char *name, const char *view)
{
  return RE_pass_find_by_name(rl, name, view);
}

}  // namespace blender

#else /* RNA_RUNTIME */

namespace blender {

static void rna_def_render_engine(BlenderRNA *brna)
{
  static const EnumPropertyItem render_pass_type_items[] = {
      {SOCK_FLOAT, "VALUE", 0, "Value", ""},
      {SOCK_VECTOR, "VECTOR", 0, "Vector", ""},
      {SOCK_RGBA, "COLOR", 0, "Color", ""},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "RenderEngine");
  srna.sdna("RenderEngine")
      .label("Render Engine")
      .description("Render engine")
      .refine_func("rna_RenderEngine_refine")
      .register_funcs(
          "rna_RenderEngine_register", "rna_RenderEngine_unregister", "rna_RenderEngine_instance");

  /* final render callbacks */
  rna::FunctionBuilder func = srna.add_function("update");
  func.description("Export scene data for render").registerable_optional().allow_write();
  func.add_pointer("data").struct_type("BlendData").label("");
  func.add_pointer("depsgraph").struct_type("Depsgraph").label("");

  func = srna.add_function("render");
  func.description("Render scene into an image").registerable_optional().allow_write();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .required();

  func = srna.add_function("render_frame_finish");
  func.description("Perform finishing operations after all view layers in a frame were rendered")
      .registerable_optional()
      .allow_write();

  func = srna.add_function("draw");
  func.description("Draw render image").registerable_optional();
  func.add_pointer("context")
      .struct_type("Context")
      .label("")
      .description("The context")
      .required();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .required();

  func = srna.add_function("bake");
  func.description("Bake passes").registerable_optional().allow_write();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .required();
  func.add_pointer("object")
      .struct_type("Object")
      .label("")
      .description("Object to bake")
      .required();
  func.add_enum("pass_type")
      .label("Pass")
      .description("Pass to bake")
      .items(rna_enum_bake_pass_type_items)
      .required();
  func.add_int("pass_filter")
      .label("Pass Filter")
      .description("Filter to combined, diffuse, glossy and transmission passes")
      .range(0, INT_MAX)
      .required();
  func.add_int("width").label("Width").description("Image width").range(0, INT_MAX).required();
  func.add_int("height").label("Height").description("Image height").range(0, INT_MAX).required();

  /* viewport render callbacks */
  func = srna.add_function("view_update");
  func.description("Update on data changes for viewport render")
      .registerable_optional()
      .allow_write();
  func.add_pointer("context")
      .struct_type("Context")
      .label("")
      .description("The context")
      .required();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .required();

  func = srna.add_function("view_draw");
  func.description("Draw viewport render").registerable_optional();
  func.add_pointer("context")
      .struct_type("Context")
      .label("")
      .description("The context")
      .required();
  func.add_pointer("depsgraph")
      .struct_type("Depsgraph")
      .label("")
      .description("Evaluated dependency graph")
      .required();

  func = srna.add_function("view_pause");
  func.description("Pause viewport render").registerable_optional().allow_write();
  func.add_pointer("context")
      .struct_type("Context")
      .label("")
      .description("The context")
      .required();

  func = srna.add_function("view_resume");
  func.description("Resume viewport render").registerable_optional().allow_write();
  func.add_pointer("context")
      .struct_type("Context")
      .label("")
      .description("The context")
      .required();

  func = srna.add_function("view_use_backface_culling");
  func.description("Get backface culling usage").registerable_optional();
  func.add_pointer("scene").struct_type("Scene").label("").description("The scene").required();
  static const EnumPropertyItem use_backface_culling_items[] = {
      {RE_USE_BACKFACE_CULLING_NONE, "NONE", 0, "None", ""},
      {RE_USE_BACKFACE_CULLING_ALL, "ALL", 0, "All", ""},
  };
  func.add_enum("use_backface_culling")
      .label("Use Backface Culling")
      .items(use_backface_culling_items)
      .default_value(RE_USE_BACKFACE_CULLING_NONE)
      .function_output();

  /* shader script callbacks */
  func = srna.add_function("update_script_node");
  func.description("Compile shader script node").registerable_optional().allow_write();
  func.add_pointer("node").struct_type("Node").label("").rna_pointer();

  func = srna.add_function("update_render_passes");
  func.description("Update the render passes that will be generated")
      .registerable_optional()
      .allow_write();
  func.add_pointer("scene").struct_type("Scene").label("");
  func.add_pointer("renderlayer").struct_type("ViewLayer").label("");

  func = srna.add_function("update_custom_camera");
  func.description("Compile custom camera").registerable_optional().allow_write();
  func.add_pointer("cam").struct_type("Camera").label("");

  /* tag for redraw */
  func = srna.add_function("tag_redraw", "engine_tag_redraw");
  func.description("Request redraw for viewport rendering");

  /* tag for update */
  func = srna.add_function("tag_update", "engine_tag_update");
  func.description("Request update call for viewport rendering");

  func = srna.add_function("begin_result", "RE_engine_begin_result");
  func.description("Create render result to write linear floating-point render layers and passes");
  func.add_int("x").label("X").range(0, INT_MAX).required();
  func.add_int("y").label("Y").range(0, INT_MAX).required();
  func.add_int("w").label("Width").range(0, INT_MAX).required();
  func.add_int("h").label("Height").range(0, INT_MAX).required();
  func.add_string("layer").label("Layer").description(
      "Single layer to get render result for"); /* nullptr ok here */
  func.add_string("view").label("View").description(
      "Single view to get render result for"); /* nullptr ok here */
  func.add_pointer("result").struct_type("RenderResult").label("Result").function_return();

  func = srna.add_function("update_result", "RE_engine_update_result");
  func.description(
      "Signal that pixels have been updated and can be redrawn in the user interface");
  func.add_pointer("result").struct_type("RenderResult").label("Result").required();

  func = srna.add_function("end_result", "RE_engine_end_result");
  func.description("All pixels in the render result have been set and are final");
  func.add_pointer("result").struct_type("RenderResult").label("Result").required();
  func.add_bool("cancel").label("Cancel").description(
      "Don't mark tile as done, don't merge results unless forced");
  func.add_bool("highlight").label("Highlight").description("Don't mark tile as done yet");
  func.add_bool("do_merge_results")
      .label("Merge Results")
      .description("Merge results even if cancel=true");

  func = srna.add_function("add_pass", "RE_engine_add_pass");
  func.description("Add a pass to the render layer");
  func.add_string("name")
      .label("Name")
      .description("Name of the Pass, without view or channel tag")
      .required();
  func.add_int("channels").label("Channels").range(0, INT_MAX).required();
  func.add_string("chan_id")
      .label("Channel IDs")
      .description("Channel names, one character per channel")
      .required();
  func.add_string("layer").label("Layer").description(
      "Single layer to add render pass to"); /* nullptr ok here */

  func = srna.add_function("get_result", "RE_engine_get_result");
  func.description("Get final result for non-pixel operations");
  func.add_pointer("result").struct_type("RenderResult").label("Result").function_return();

  func = srna.add_function("test_break", "RE_engine_test_break");
  func.description(
      "Test if the render operation should been canceled, this is a "
      "fast call that should be used regularly for responsiveness");
  func.add_bool("do_break").label("Break").function_return();

  func = srna.add_function("pass_by_index_get", "RE_engine_pass_by_index_get");
  func.add_string("layer")
      .label("Layer")
      .description("Name of render layer to get pass for")
      .required();
  func.add_int("index")
      .label("Index")
      .description("Index of pass to get")
      .range(0, INT_MAX)
      .required();
  func.add_pointer("render_pass")
      .struct_type("RenderPass")
      .label("Index")
      .description("Index of pass to get")
      .function_return();

  func = srna.add_function("active_view_get", "RE_engine_active_view_get");
  func.add_string("view").label("View").description("Single view active").function_return();

  func = srna.add_function("active_view_set", "RE_engine_active_view_set");
  func.add_string("view")
      .label("View")
      .description("Single view to set as active") /* nullptr ok here */
      .required();

  func = srna.add_function("camera_shift_x", "RE_engine_get_camera_shift_x");
  func.add_pointer("camera")
      .struct_type("Object")
      .label("")
      .description("Camera object")
      .required();
  func.add_bool("use_spherical_stereo").label("Spherical Stereo");
  func.add_float("shift_x").label("Shift X").range(0.0f, FLT_MAX).step(1).function_return();

  func = srna.add_function("camera_model_matrix", "RE_engine_get_camera_model_matrix");
  func.add_pointer("camera")
      .struct_type("Object")
      .label("")
      .description("Camera object")
      .required();
  func.add_bool("use_spherical_stereo").label("Spherical Stereo");
  func.add_float_array("r_model_matrix", {4, 4}, PROP_MATRIX)
      .label("Model Matrix")
      .description("Normalized camera model matrix")
      .soft_range(0.0f, 0.0f)
      .step(1)
      .required()
      .function_output();

  func = srna.add_function("use_spherical_stereo", "RE_engine_get_spherical_stereo");
  func.add_pointer("camera")
      .struct_type("Object")
      .label("")
      .description("Camera object")
      .required();
  func.add_bool("use_spherical_stereo").label("Spherical Stereo").function_return();

  func = srna.add_function("update_stats", "RE_engine_update_stats");
  func.description("Update and signal to redraw render status text");
  func.add_string("stats").label("Stats").required();
  func.add_string("info").label("Info").required();

  func = srna.add_function("frame_set", "rna_RenderEngine_engine_frame_set");
  func.description("Evaluate scene at a different frame (for motion blur)");
  func.add_int("frame").label("Frame").range(INT_MIN, INT_MAX).required();
  func.add_float("subframe").label("Subframe").range(0.0f, 1.0f).step(1).required();

  func = srna.add_function("update_progress", "RE_engine_update_progress");
  func.description("Update progress percentage of render");
  func.add_float("progress")
      .label("")
      .description("Percentage of render that's done")
      .range(0.0f, 1.0f)
      .step(1)
      .required();

  func = srna.add_function("update_memory_stats", "RE_engine_update_memory_stats");
  func.description("Update memory usage statistics");
  func.add_float("memory_used")
      .label("")
      .description("Current memory usage in megabytes")
      .range(0.0f, FLT_MAX)
      .step(1);
  func.add_float("memory_peak")
      .label("")
      .description("Peak memory usage in megabytes")
      .range(0.0f, FLT_MAX)
      .step(1);

  func = srna.add_function("report", "RE_engine_report");
  func.description("Report info, warning or error messages");
  func.add_enum_flag("type").label("Type").items(rna_enum_wm_report_items).required();
  func.add_string("message").label("Report Message").required();

  func = srna.add_function("error_set", "RE_engine_set_error_message");
  func.description("Set error message displaying after the render is finished");
  func.add_string("message").label("Report Message").required();

  func = srna.add_function("bind_display_space_shader", "engine_bind_display_space_shader");
  func.description(
      "Bind GLSL fragment shader that converts linear colors to "
      "display space colors using scene color management settings");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene whose color management is used")
      .required();

  func = srna.add_function("unbind_display_space_shader", "engine_unbind_display_space_shader");
  func.description(
      "Unbind GLSL display space shader, must always be called after binding the shader");

  func = srna.add_function("support_display_space_shader", "engine_support_display_space_shader");
  func.description(
      "Test if GLSL display space shader is supported for the "
      "combination of graphics card and scene settings");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene whose color management is used")
      .required();
  func.add_bool("supported").label("Supported").function_return();

  func = srna.add_function("get_preview_pixel_size", "engine_get_preview_pixel_size");
  func.description("Get the pixel size that should be used for preview rendering");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene whose preview settings are used")
      .required();
  func.add_int("pixel_size").label("Pixel Size").range(1, 8).function_return();

  func = srna.add_function("free_blender_memory", "RE_engine_free_blender_memory");
  func.description("Free Blender side memory of render engine");

  func = srna.add_function("tile_highlight_set", "RE_engine_tile_highlight_set");
  func.description("Set highlighted state of the given tile");
  func.add_int("x").label("X").range(0, INT_MAX).required();
  func.add_int("y").label("Y").range(0, INT_MAX).required();
  func.add_int("width").label("Width").range(0, INT_MAX).required();
  func.add_int("height").label("Height").range(0, INT_MAX).required();
  func.add_bool("highlight").label("Highlight").required();

  func = srna.add_function("tile_highlight_clear_all", "RE_engine_tile_highlight_clear_all");
  func.description("Clear highlight from all tiles");

  RNA_define_verify_sdna(false);

  srna.add_bool("is_animation").sdna("flag", RE_ENGINE_ANIMATION);

  srna.add_bool("is_preview").sdna("flag", RE_ENGINE_PREVIEW);

  srna.add_pointer("camera_override")
      .funcs("rna_RenderEngine_camera_override_get")
      .struct_type("Object");

  srna.add_bool_array("layer_override", 20, PROP_LAYER_MEMBER).sdna("layer_override", 1);

  srna.add_int("resolution_x", PROP_PIXEL).sdna("resolution_x").editable(false);

  srna.add_int("resolution_y", PROP_PIXEL).sdna("resolution_y").editable(false);

  srna.add_string("temporary_directory")
      .funcs("rna_RenderEngine_tempdir_get", "rna_RenderEngine_tempdir_length")
      .editable(false);
  func.description("The temp directory used by Blender");

  /* Render Data */
  srna.add_pointer("render")
      .struct_type("RenderSettings")
      .funcs("rna_RenderEngine_render_get")
      .label("Render Data");

  srna.add_bool("use_highlight_tiles").sdna("flag", RE_ENGINE_HIGHLIGHT_TILES);

  func = srna.add_function("register_pass", "RE_engine_register_pass");
  func.description(
      "Register a render pass that will be part of the render with the current settings");
  func.add_pointer("scene")
      .struct_type("Scene")
      .label("")
      .description("Scene the pass is registered for")
      .required();
  func.add_pointer("view_layer")
      .struct_type("ViewLayer")
      .label("")
      .description("View layer the pass belongs to")
      .required();
  func.add_string("name").label("Name").maxlength(MAX_NAME).required();
  func.add_int("channels")
      .label("Channels")
      .default_value(1)
      .range(1, 8)
      .soft_range(1, 4)
      .required();
  func.add_string("chanid").label("Channel IDs").maxlength(8).required();
  func.add_enum("type")
      .label("Type")
      .items(render_pass_type_items)
      .default_value(SOCK_FLOAT)
      .native_type("eNodeSocketDatatype")
      .required();

  /* registration */

  srna.add_string("bl_idname").sdna("type->idname").registerable();

  srna.add_string("bl_label").sdna("type->name").registerable();

  srna.add_bool("bl_use_preview")
      .sdna("type->flag", RE_USE_PREVIEW)
      .registerable_optional()
      .label("Use Preview Render")
      .description(
          "Render engine supports being used for rendering previews of materials, lights and "
          "worlds");

  srna.add_bool("bl_use_postprocess")
      .sdna_negative("type->flag", RE_USE_POSTPROCESS)
      .registerable_optional()
      .label("Use Post Processing")
      .description("Apply compositing on render results");

  srna.add_bool("bl_use_eevee_viewport")
      .sdna("type->flag", RE_USE_EEVEE_VIEWPORT)
      .registerable_optional()
      .label("Use EEVEE Viewport")
      .description("Uses EEVEE for viewport shading in Material Preview shading mode");

  srna.add_bool("bl_use_custom_freestyle")
      .sdna("type->flag", RE_USE_CUSTOM_FREESTYLE)
      .registerable_optional()
      .label("Use Custom Freestyle")
      .description("Handles freestyle rendering on its own, instead of delegating it to EEVEE");

  srna.add_bool("bl_use_image_save")
      .sdna_negative("type->flag", RE_USE_NO_IMAGE_SAVE)
      .default_value(true)
      .registerable_optional()
      .label("Use Image Save")
      .description(
          "Save images/movie to disk while rendering an animation. "
          "Disabling image saving is only supported when bl_use_postprocess is also disabled.");

  srna.add_bool("bl_use_gpu_context")
      .sdna("type->flag", RE_USE_GPU_CONTEXT)
      .registerable_optional()
      .label("Use GPU Context")
      .description(
          "Enable OpenGL context for the render method, for engines that render using OpenGL");

  srna.add_bool("bl_use_shading_nodes_custom")
      .sdna("type->flag", RE_USE_SHADING_NODES_CUSTOM)
      .default_value(true)
      .registerable_optional()
      .label("Use Custom Shading Nodes")
      .description(
          "Don't expose Cycles and EEVEE shading nodes in the node editor user "
          "interface, so separate nodes can be used instead");

  srna.add_bool("bl_use_spherical_stereo")
      .sdna("type->flag", RE_USE_SPHERICAL_STEREO)
      .registerable_optional()
      .label("Use Spherical Stereo")
      .description("Support spherical stereo camera models");

  srna.add_bool("bl_use_stereo_viewport")
      .sdna("type->flag", RE_USE_STEREO_VIEWPORT)
      .registerable_optional()
      .label("Use Stereo Viewport")
      .description("Support rendering stereo 3D viewport");

  srna.add_bool("bl_write_viewport_depth")
      .sdna("type->flag", RE_WRITE_VIEWPORT_DEPTH)
      .registerable_optional()
      .label("Write Viewport Depth")
      .description(
          "The render engine writes depth to the viewport framebuffer "
          "which should be used as is instead of doing an internal depth pass");

  srna.add_bool("bl_use_materialx")
      .sdna("type->flag", RE_USE_MATERIALX)
      .registerable_optional()
      .label("Use MaterialX")
      .description("Use MaterialX for exporting materials to Hydra");

  RNA_define_verify_sdna(true);
}

static void rna_def_hydra_render_engine(BlenderRNA *brna)
{
  /* This is implemented in Python. */
  rna::StructBuilder srna = rna::add_struct(brna, "HydraRenderEngine", "RenderEngine");
  srna.sdna("RenderEngine")
      .label("Hydra Render Engine")
      .description("Base class from USD Hydra based renderers");
}

static void rna_def_render_result(BlenderRNA *brna)
{

  rna::StructBuilder srna = rna::add_struct(brna, "RenderResult");
  srna.label("Render Result").description("Result of rendering, including all layers and passes");

  rna::FunctionBuilder func = srna.add_function("load_from_file", "RE_result_load_from_file");
  func.description("Copies the pixels of this render result from an image file").use_reports();
  func.add_string("filepath", PROP_FILENAME)
      .label("File Name")
      .description(
          "Filename to load into this render tile, must be no smaller than "
          "the render result")
      .maxlength(FILE_MAX)
      .required();

  func = srna.add_function("stamp_data_add_field", "rna_RenderResult_stamp_data_add_field");
  func.description("Add engine-specific stamp data to the result");
  func.add_string("field")
      .label("Field")
      .description("Name of the stamp field to add")
      .maxlength(1024)
      .required();
  func.add_string("value").label("Value").description("Value of the stamp data").required();

  RNA_define_verify_sdna(false);

  srna.add_int("resolution_x", PROP_PIXEL).sdna("rectx").editable(false);

  srna.add_int("resolution_y", PROP_PIXEL).sdna("recty").editable(false);

  srna.add_collection("layers")
      .struct_type("RenderLayer")
      .funcs("rna_RenderResult_layers_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get");

  srna.add_collection("views")
      .struct_type("RenderView")
      .funcs("rna_RenderResult_views_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get");

  RNA_define_verify_sdna(true);
}

static void rna_def_render_view(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RenderView");
  srna.label("Render View");

  RNA_define_verify_sdna(false);

  srna.add_string("name").sdna("name").editable(false).name_property();

  RNA_define_verify_sdna(true);
}

static void rna_def_render_passes(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("RenderPasses");
  rna::StructBuilder srna = rna::add_struct(brna, "RenderPasses");
  srna.sdna("RenderLayer").label("Render Passes").description("Collection of render passes");

  rna::FunctionBuilder func = srna.add_function("find_by_name", "rna_RenderPass_find_by_name");
  func.description("Get the render pass for a given name and view");
  func.add_string("name").label("Pass").default_value(RE_PASSNAME_COMBINED).required();
  func.add_string("view")
      .label("View")
      .description("Render view to get pass from") /* nullptr ok here */
      .required();
  func.add_pointer("render_pass")
      .struct_type("RenderPass")
      .label("")
      .description("The matching render pass")
      .function_return();
}

static void rna_def_render_layer(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "RenderLayer");
  srna.label("Render Layer");

  rna::FunctionBuilder func = srna.add_function("load_from_file", "RE_layer_load_from_file");
  func.description("Copies the pixels of this renderlayer from an image file").use_reports();
  func.add_string("filepath")
      .label("File Path")
      .description(
          "File path to load into this render tile, must be no smaller than the renderlayer")
      .required();
  func.add_int("x")
      .label("Offset X")
      .description("Offset the position to copy from if the image is larger than the render layer")
      .range(0, INT_MAX);
  func.add_int("y")
      .label("Offset Y")
      .description("Offset the position to copy from if the image is larger than the render layer")
      .range(0, INT_MAX);

  RNA_define_verify_sdna(false);

  rna_def_view_layer_common(brna, srna, false);

  prop = srna.add_collection("passes")
             .struct_type("RenderPass")
             .funcs("rna_RenderLayer_passes_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get");
  rna_def_render_passes(brna, prop);

  RNA_define_verify_sdna(true);
}

static void rna_def_render_pass(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "RenderPass");
  srna.label("Render Pass");

  RNA_define_verify_sdna(false);

  srna.add_string("fullname").sdna("fullname").editable(false);

  srna.add_string("name").sdna("name").editable(false).name_property();

  srna.add_string("channel_id").sdna("chan_id").editable(false);

  srna.add_int("channels").sdna("channels").editable(false);

  srna.add_float_array("rect", {0, 0})
      .dynamic("rna_RenderPass_rect_get_length")
      .funcs("rna_RenderPass_rect_get", "rna_RenderPass_rect_set");

  srna.add_int("view_id").sdna("view_id").editable(false);

  RNA_define_verify_sdna(true);
}

void RNA_def_render(BlenderRNA *brna)
{
  rna_def_render_engine(brna);
  rna_def_hydra_render_engine(brna);
  rna_def_render_result(brna);
  rna_def_render_view(brna);
  rna_def_render_layer(brna);
  rna_def_render_pass(brna);
}

}  // namespace blender

#endif /* RNA_RUNTIME */
