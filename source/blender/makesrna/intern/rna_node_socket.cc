/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "BLT_translation.hh"

#include "DNA_node_types.h"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"
#include "RNA_types.hh"

#include "rna_internal.hh"

#include "UI_interface_c.hh"

#include "WM_api.hh"

#include "CLG_log.h"

namespace blender {

static const EnumPropertyItem rna_enum_node_socket_type_items_data[] = {
    {SOCK_CUSTOM, "CUSTOM", 0, "Custom", ""},
    {SOCK_FLOAT, "VALUE", ICON_NODE_SOCKET_FLOAT, "Value", ""},
    {SOCK_INT, "INT", ICON_NODE_SOCKET_INT, "Integer", ""},
    {SOCK_BOOLEAN, "BOOLEAN", ICON_NODE_SOCKET_BOOLEAN, "Boolean", ""},
    {SOCK_VECTOR, "VECTOR", ICON_NODE_SOCKET_VECTOR, "Vector", ""},
    {SOCK_ROTATION, "ROTATION", ICON_NODE_SOCKET_ROTATION, "Rotation", ""},
    {SOCK_MATRIX, "MATRIX", ICON_NODE_SOCKET_MATRIX, "Matrix", ""},
    {SOCK_STRING, "STRING", ICON_NODE_SOCKET_STRING, "String", ""},
    {SOCK_RGBA, "RGBA", ICON_NODE_SOCKET_RGBA, "RGBA", ""},
    {SOCK_SHADER, "SHADER", ICON_NODE_SOCKET_SHADER, "Shader", ""},
    {SOCK_OBJECT, "OBJECT", ICON_NODE_SOCKET_OBJECT, "Object", ""},
    {SOCK_IMAGE, "IMAGE", ICON_NODE_SOCKET_IMAGE, "Image", ""},
    {SOCK_GEOMETRY, "GEOMETRY", ICON_NODE_SOCKET_GEOMETRY, "Geometry", ""},
    {SOCK_COLLECTION, "COLLECTION", ICON_NODE_SOCKET_COLLECTION, "Collection", ""},
    {SOCK_TEXTURE, "TEXTURE", ICON_NODE_SOCKET_TEXTURE, "Texture", ""},
    {SOCK_MATERIAL, "MATERIAL", ICON_NODE_SOCKET_MATERIAL, "Material", ""},
    {SOCK_MENU, "MENU", ICON_NODE_SOCKET_MENU, "Menu", ""},
    {SOCK_BUNDLE, "BUNDLE", ICON_NODE_SOCKET_BUNDLE, "Bundle", ""},
    {SOCK_CLOSURE, "CLOSURE", ICON_NODE_SOCKET_CLOSURE, "Closure", ""},
    {SOCK_FONT, "FONT", ICON_NODE_SOCKET_FONT, "Font", ""},
    {SOCK_SCENE, "SCENE", ICON_NODE_SOCKET_SCENE, "Scene", ""},
    {SOCK_TEXT_ID, "TEXT", ICON_NODE_SOCKET_TEXT, "Text", ""},
    {SOCK_MASK, "MASK", ICON_NODE_SOCKET_MASK, "Mask", ""},
    {SOCK_SOUND, "SOUND", ICON_NODE_SOCKET_SOUND, "Sound", ""},
    {SOCK_INT_VECTOR, "INT_VECTOR", ICON_NODE_SOCKET_INT_VECTOR, "Integer Vector", ""},
    {SOCK_DYNAMIC, "DYNAMIC", ICON_NODE_SOCKET_DYNAMIC, "Dynamic", ""},
};

const Span<EnumPropertyItem> rna_enum_node_socket_type_items =
    rna_enum_node_socket_type_items_data;

static const EnumPropertyItem rna_enum_socket_closure_type_items_data[] = {
    {int(ClosureSocketValueType::None), "NONE", 0, "None", ""},
    {int(ClosureSocketValueType::FloatCurve), "FLOAT_CURVE", 0, "Float Curve", ""},
    {int(ClosureSocketValueType::VectorCurves), "VECTOR_CURVES", 0, "Vector Curves", ""},
    {int(ClosureSocketValueType::RGBCurves), "RGB_CURVES", 0, "RGB Curves", ""},
    {int(ClosureSocketValueType::ColorRamp), "COLOR_RAMP", 0, "Color Ramp", ""},
};
const Span<EnumPropertyItem> rna_enum_socket_closure_type_items =
    rna_enum_socket_closure_type_items_data;

}  // namespace blender

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_material_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_ref.hh"

#  include "BKE_context.hh"
#  include "BKE_main_invariants.hh"
#  include "BKE_node.hh"
#  include "BKE_node_enum.hh"
#  include "BKE_node_runtime.hh"
#  include "BKE_node_tree_update.hh"

#  include "DEG_depsgraph_build.hh"

#  include "NOD_socket_declarations.hh"

#  include "ED_node.hh"

namespace blender {

static CLG_LogRef LOG = {"rna.node"};

extern FunctionRNA *rna_NodeSocket_draw_func;
extern FunctionRNA *rna_NodeSocket_draw_color_func;
extern FunctionRNA *rna_NodeSocket_draw_color_simple_func;

/* ******** Node Socket ******** */

static void rna_NodeSocket_draw(
    bContext *C, ui::Layout *layout, PointerRNA *ptr, PointerRNA *node_ptr, const StringRef text)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  ParameterList list;
  FunctionRNA *func;

  func = rna_NodeSocket_draw_func; /* RNA_struct_find_function(&ptr, "draw"); */

  RNA_parameter_list_create(&list, ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  RNA_parameter_set_lookup(&list, "layout", &layout);
  RNA_parameter_set_lookup(&list, "node", node_ptr);
  const std::string text_str = text;
  const char *text_c_str = text_str.c_str();
  RNA_parameter_set_lookup(&list, "text", &text_c_str);
  sock->typeinfo->ext_socket.call(C, ptr, func, &list);

  RNA_parameter_list_free(&list);
}

static void rna_NodeSocket_draw_color(bContext *C,
                                      PointerRNA *ptr,
                                      PointerRNA *node_ptr,
                                      float *r_color)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  ParameterList list;
  FunctionRNA *func;
  void *ret;

  func = rna_NodeSocket_draw_color_func; /* RNA_struct_find_function(&ptr, "draw_color"); */

  RNA_parameter_list_create(&list, ptr, func);
  RNA_parameter_set_lookup(&list, "context", &C);
  RNA_parameter_set_lookup(&list, "node", node_ptr);
  sock->typeinfo->ext_socket.call(C, ptr, func, &list);

  RNA_parameter_get_lookup(&list, "color", &ret);
  copy_v4_v4(r_color, static_cast<float *>(ret));

  RNA_parameter_list_free(&list);
}

static void rna_NodeSocket_draw_color_simple(const bke::bNodeSocketType *socket_type,
                                             float *r_color)
{
  ParameterList list;
  FunctionRNA *func;
  void *ret;

  func = rna_NodeSocket_draw_color_simple_func; /* RNA_struct_find_function(&ptr,
                                                 * "draw_color_simple"); */

  PointerRNA ptr = RNA_pointer_create_discrete(nullptr, socket_type->ext_socket.srna, nullptr);
  RNA_parameter_list_create(&list, &ptr, func);
  RNA_parameter_set_lookup(&list, "type", socket_type);
  socket_type->ext_socket.call(nullptr, &ptr, func, &list);

  RNA_parameter_get_lookup(&list, "color", &ret);
  copy_v4_v4(r_color, static_cast<float *>(ret));

  RNA_parameter_list_free(&list);
}

static bool rna_NodeSocket_is_builtin(bke::bNodeSocketType *st)
{
  BLI_assert(st);
  /* `st->ext_socket.data` is the python object. If it's nullptr then it's a builtin socket. */
  return st->ext_socket.data == nullptr;
}

static bool rna_NodeSocket_unregister(Main *bmain, StructRNA *type)
{
  bke::bNodeSocketType *st = static_cast<bke::bNodeSocketType *>(
      RNA_struct_blender_type_get(type));
  if (!st || rna_NodeSocket_is_builtin(st)) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);
  ui::refresh_for_srna_unregister(bmain, st->ext_interface.srna);
  ui::refresh_for_srna_unregister(bmain, st->ext_socket.srna);
  RNA_struct_free_extension(type, &st->ext_socket);
  RNA_struct_free(&RNA_blender_rna_get(), type);

  bke::node_unregister_socket_type(*st);

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return true;
}

static StructRNA *rna_NodeSocket_register(Main *bmain,
                                          ReportList *reports,
                                          void *data,
                                          const char *identifier,
                                          StructValidateFunc validate,
                                          StructCallbackFunc call,
                                          StructFreeFunc free)
{
  bke::bNodeSocketType *st;
  bNodeSocket dummy_sock = {};
  bool have_function[3];

  /* setup dummy socket & socket type to store static properties in */
  bke::bNodeSocketType dummy_st = {};
  dummy_st.type = SOCK_CUSTOM;

  dummy_sock.typeinfo = &dummy_st;
  PointerRNA dummy_sock_ptr = RNA_pointer_create_discrete(nullptr, RNA_NodeSocket, &dummy_sock);

  /* validate the python class */
  if (validate(&dummy_sock_ptr, data, have_function) != 0) {
    return nullptr;
  }

  if (strlen(identifier) >= sizeof(dummy_sock.idname)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Registering node socket class: '%s' is too long, maximum length is %d",
                identifier,
                int(sizeof(dummy_sock.idname)));
    return nullptr;
  }

  /* check if we have registered this socket type before */
  st = bke::node_socket_type_find(dummy_st.idname);
  if (!st) {
    /* create a new node socket type */
    st = MEM_new<bke::bNodeSocketType>(__func__, dummy_st);
    bke::node_register_socket_type(*st);
  }
  else {
    if (rna_NodeSocket_is_builtin(st)) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "Registering socket class: '%s', bl_idname '%s' is a builtin socket",
                  identifier,
                  dummy_st.idname.c_str());
      return nullptr;
    }
  }

  st->free_self = [](bke::bNodeSocketType *stype) { MEM_delete(stype); };

  /* if RNA type is already registered, unregister first */
  if (st->ext_socket.srna) {
    StructRNA *srna = st->ext_socket.srna;
    RNA_struct_free_extension(srna, &st->ext_socket);
    RNA_struct_free(&RNA_blender_rna_get(), srna);
  }
  st->ext_socket.srna = rna::add_struct(
      &RNA_blender_rna_get(), st->idname.c_str(), RNA_NodeSocket);
  st->ext_socket.data = data;
  st->ext_socket.call = call;
  st->ext_socket.free = free;
  RNA_struct_blender_type_set(st->ext_socket.srna, st);

  /* XXX bad level call! needed to initialize the basic draw functions ... */
  ED_init_custom_node_socket_type(st);

  st->draw = (have_function[0]) ? rna_NodeSocket_draw : nullptr;
  st->draw_color = (have_function[1]) ? rna_NodeSocket_draw_color : nullptr;
  st->draw_color_simple = (have_function[2]) ? rna_NodeSocket_draw_color_simple : nullptr;

  /* update while blender is running */
  WM_main_add_notifier(NC_NODE | NA_EDITED, nullptr);
  BKE_main_ensure_invariants(*bmain);
  return st->ext_socket.srna;
}

static StructRNA *rna_NodeSocket_refine(PointerRNA *ptr)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);

  if (sock->typeinfo->ext_socket.srna) {
    return sock->typeinfo->ext_socket.srna;
  }
  else {
    return RNA_NodeSocket;
  }
}

static std::optional<std::string> rna_NodeSocket_path(const PointerRNA *ptr)
{
  const bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  const bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);

  const bNode &node = bke::node_find_node(*ntree, *sock);
  const ListBaseT<bNodeSocket> *sockets = (sock->in_out == SOCK_IN) ? &node.inputs : &node.outputs;
  const int socketindex = BLI_findindex(sockets, sock);

  char name_esc[sizeof(node.name) * 2];
  BLI_str_escape(name_esc, node.name);

  if (sock->in_out == SOCK_IN) {
    return fmt::format("nodes[\"{}\"].inputs[{}]", name_esc, socketindex);
  }
  return fmt::format("nodes[\"{}\"].outputs[{}]", name_esc, socketindex);
}

static IDProperty **rna_NodeSocket_idprops(PointerRNA *ptr)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  return &sock->prop;
}

static PointerRNA rna_NodeSocket_node_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNode &node = bke::node_find_node(*ntree, *sock);
  return RNA_pointer_create_discrete(&ntree->id, RNA_Node, &node);
}

static void rna_NodeSocket_type_set(PointerRNA *ptr, int value)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNode &node = bke::node_find_node(*ntree, *sock);
  if (node.type_legacy != NODE_CUSTOM) {
    /* Can't change the socket type on built-in nodes like this. */
    return;
  }
  bke::node_modify_socket_type_static(ntree, &node, sock, value, 0);
}

static int rna_NodeSocket_inferred_structure_type_get(PointerRNA *ptr)
{
  bNodeSocket *socket = ptr->data_as<bNodeSocket>();
  return int(socket->runtime->inferred_structure_type);
}

static void rna_NodeSocket_bl_idname_get(PointerRNA *ptr, char *value)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  ntype->idname.ref().copy_unsafe(value);
}

static int rna_NodeSocket_bl_idname_length(PointerRNA *ptr)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  return ntype->idname.size();
}

static void rna_NodeSocket_bl_idname_set(PointerRNA *ptr, const char *value)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bke::bNodeSocketType *ntype = sock->typeinfo;

  if (ntype->type != SOCK_CUSTOM) {
    CLOG_ERROR(
        &LOG, "Cannot modify 'bl_idname' of built-in socket type '%s'", ntype->idname.c_str());
    return;
  }

  ntype->idname = UString(value);
}

static void rna_NodeSocket_bl_label_get(PointerRNA *ptr, char *value)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  StringRef(ntype->label).copy_unsafe(value);
}

static int rna_NodeSocket_bl_label_length(PointerRNA *ptr)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  return ntype->label.size();
}

static void rna_NodeSocket_bl_label_set(PointerRNA *ptr, const char *value)
{
  bNodeSocket *node = static_cast<bNodeSocket *>(ptr->data);
  bke::bNodeSocketType *ntype = node->typeinfo;
  ntype->label = value;
}

static void rna_NodeSocket_bl_subtype_label_get(PointerRNA *ptr, char *value)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  StringRef(ntype->subtype_label).copy_unsafe(value);
}

static int rna_NodeSocket_bl_subtype_label_length(PointerRNA *ptr)
{
  const bNodeSocket *node = static_cast<const bNodeSocket *>(ptr->data);
  const bke::bNodeSocketType *ntype = node->typeinfo;
  return ntype->subtype_label.size();
}

static void rna_NodeSocket_bl_subtype_label_set(PointerRNA *ptr, const char *value)
{
  bNodeSocket *node = static_cast<bNodeSocket *>(ptr->data);
  bke::bNodeSocketType *ntype = node->typeinfo;
  ntype->subtype_label = value;
}

static bool rna_NodeSocket_is_linked_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  ntree->ensure_topology_cache();
  return sock->is_directly_linked();
}

static bool rna_NodeSocket_is_inactive_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = ptr->data_as<bNodeSocket>();
  ntree->ensure_topology_cache();
  return sock->is_inactive();
}

static bool rna_NodeSocket_is_icon_visible_get(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = ptr->data_as<bNodeSocket>();
  ntree->ensure_topology_cache();
  return sock->is_icon_visible();
}

static void rna_NodeSocket_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);

  BKE_ntree_update_tag_socket_property(ntree, sock);
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

static void rna_NodeSocket_enabled_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);

  BKE_ntree_update_tag_socket_availability(ntree, sock);
  BKE_main_ensure_invariants(*bmain, ntree->id);
}

static void rna_NodeSocket_label_get(PointerRNA *ptr, char *value)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  strcpy(value, bke::node_socket_label(*sock).c_str());
}

static int rna_NodeSocket_label_length(PointerRNA *ptr)
{
  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  /* Socket label may require the owner_node pointer. */
  ntree->ensure_topology_cache();
  return bke::node_socket_label(*sock).size();
}

static bool rna_NodeSocket_is_output_get(PointerRNA *ptr)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  return sock->in_out == SOCK_OUT;
}

static bool rna_NodeSocket_select_get(PointerRNA *ptr)
{
  const bNodeSocket *socket = ptr->data_as<bNodeSocket>();

  return (socket->flag & SELECT) != 0;
}

static int rna_NodeSocket_link_limit_get(PointerRNA *ptr)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  return bke::node_socket_link_limit(*sock);
}

static void rna_NodeSocket_link_limit_set(PointerRNA *ptr, int value)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  sock->limit = (value == 0 ? 0xFFF : value);
}

static void rna_NodeSocket_hide_set(PointerRNA *ptr, bool value)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);

  /* don't hide linked sockets */
  if (sock->flag & SOCK_IS_LINKED) {
    return;
  }

  bNodeTree *ntree = reinterpret_cast<bNodeTree *>(ptr->owner_id);
  bNode &node = bke::node_find_node(*ntree, *sock);

  /* The Reroute node is the socket itself, do not hide this. */
  if (node.is_reroute()) {
    return;
  }

  if (value) {
    sock->flag |= SOCK_HIDDEN;
    sock->flag &= ~SOCK_SELECT;
  }
  else {
    sock->flag &= ~SOCK_HIDDEN;
  }
}

/* ******** Standard Node Socket Base Types ******** */

static void rna_NodeSocketStandard_draw(ID *id,
                                        bNodeSocket *sock,
                                        bContext *C,
                                        ui::Layout *layout,
                                        PointerRNA *nodeptr,
                                        const char *text)
{
  PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_NodeSocket, sock);
  sock->typeinfo->draw(C, layout, &ptr, nodeptr, text);
}

static void rna_NodeSocketStandard_draw_color(
    ID *id, bNodeSocket *sock, bContext *C, PointerRNA *nodeptr, float r_color[4])
{
  PointerRNA ptr = RNA_pointer_create_discrete(id, RNA_NodeSocket, sock);
  sock->typeinfo->draw_color(C, &ptr, nodeptr, r_color);
}

static void rna_NodeSocketStandard_draw_color_simple(StructRNA *type, float r_color[4])
{
  const bke::bNodeSocketType *typeinfo = static_cast<const bke::bNodeSocketType *>(
      RNA_struct_blender_type_get(type));
  typeinfo->draw_color_simple(typeinfo, r_color);
}

static const char *rna_NodeSocketStandard_name_func(const PointerRNA *ptr,
                                                    const PropertyRNA * /*prop*/,
                                                    const bool do_translate)
{
  const bNodeSocket *socket = ptr->data_as<bNodeSocket>();
  if (do_translate) {
    return ed::space_node::node_socket_get_label(socket);
  }
  return socket->name;
}

static const char *rna_NodeSocketStandard_description_func(const PointerRNA *ptr,
                                                           const PropertyRNA * /*prop*/,
                                                           const bool do_translate)
{
  const bNodeSocket *socket = ptr->data_as<bNodeSocket>();
  if (do_translate) {
    return ed::space_node::node_socket_get_description(socket);
  }
  return socket->description;
}

/* ******** Node Socket Subtypes ******** */

void rna_NodeSocketStandard_float_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNodeSocketValueFloat *dval = static_cast<bNodeSocketValueFloat *>(sock->default_value);
  int subtype = sock->typeinfo->subtype;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0.0f : -FLT_MAX);
  *max = FLT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

void rna_NodeSocketStandard_float_precision(PointerRNA *ptr, float *step, float *precision)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNodeSocketValueFloat *dval = static_cast<bNodeSocketValueFloat *>(sock->default_value);
  *step = dval->step / UI_PRECISION_FLOAT_SCALE;
  *precision = dval->precision;
}

void rna_NodeSocketStandard_int_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNodeSocketValueInt *dval = static_cast<bNodeSocketValueInt *>(sock->default_value);
  int subtype = sock->typeinfo->subtype;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0 : INT_MIN);
  *max = INT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

void rna_NodeSocketStandard_vector_range(
    PointerRNA *ptr, float *min, float *max, float *softmin, float *softmax)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNodeSocketValueVector *dval = static_cast<bNodeSocketValueVector *>(sock->default_value);

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = -FLT_MAX;
  *max = FLT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

void rna_NodeSocketStandard_int_vector_range(
    PointerRNA *ptr, int *min, int *max, int *softmin, int *softmax)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  bNodeSocketValueIntVector *dval = static_cast<bNodeSocketValueIntVector *>(sock->default_value);
  int subtype = sock->typeinfo->subtype;

  if (dval->max < dval->min) {
    dval->max = dval->min;
  }

  *min = (subtype == PROP_UNSIGNED ? 0 : INT_MIN);
  *max = INT_MAX;
  *softmin = dval->min;
  *softmax = dval->max;
}

float rna_NodeSocketStandard_float_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    return 0.0f;
  }
  auto *decl = static_cast<const nodes::decl::Float *>(sock->runtime->declaration);
  return decl->default_value;
}

int rna_NodeSocketStandard_int_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    return 0;
  }
  auto *decl = static_cast<const nodes::decl::Int *>(sock->runtime->declaration);
  return decl->default_value;
}

bool rna_NodeSocketStandard_boolean_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    return false;
  }
  auto *decl = static_cast<const nodes::decl::Bool *>(sock->runtime->declaration);
  return decl->default_value;
}

void rna_NodeSocketStandard_vector_default(PointerRNA *ptr,
                                           PropertyRNA * /*prop*/,
                                           float *r_values)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    const int dimensions = sock->default_value_typed<bNodeSocketValueVector>()->dimensions;
    std::fill_n(r_values, dimensions, 0.0f);
    return;
  }
  auto *decl = static_cast<const nodes::decl::Vector *>(sock->runtime->declaration);
  std::copy_n(&decl->default_value[0], decl->dimensions, r_values);
}

void rna_NodeSocketStandard_int_vector_default(PointerRNA *ptr,
                                               PropertyRNA * /*prop*/,
                                               int *r_values)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    const int dimensions = sock->default_value_typed<bNodeSocketValueIntVector>()->dimensions;
    std::fill_n(r_values, dimensions, 0);
    return;
  }
  auto *decl = static_cast<const nodes::decl::IntVector *>(sock->runtime->declaration);
  std::copy_n(&decl->default_value[0], decl->dimensions, r_values);
}

void rna_NodeSocketStandard_color_default(PointerRNA *ptr, PropertyRNA * /*prop*/, float *r_values)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    std::fill_n(r_values, 4, 0.0f);
    return;
  }
  auto *decl = static_cast<const nodes::decl::Color *>(sock->runtime->declaration);

#  if defined(__GNUC__) && !defined(__clang__)
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Warray-bounds"
#  endif

  std::copy_n(&decl->default_value[0], 4, r_values);

#  if defined(__GNUC__) && !defined(__clang__)
#    pragma GCC diagnostic pop
#  endif
}

std::string rna_NodeSocketStandard_string_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    return "";
  }
  auto *decl = static_cast<const nodes::decl::String *>(sock->runtime->declaration);
  return decl->default_value;
}

int rna_NodeSocketStandard_menu_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  bNodeSocket *sock = static_cast<bNodeSocket *>(ptr->data);
  if (!sock->runtime->declaration) {
    return 0;
  }
  auto *decl = static_cast<const nodes::decl::Menu *>(sock->runtime->declaration);
  return decl->default_value.value;
}

/* using a context update function here, to avoid searching the node if possible */
static void rna_NodeSocketStandard_value_update(bContext *C, PointerRNA *ptr)
{
  /* default update */
  rna_NodeSocket_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

static void rna_NodeSocketStandard_value_and_relation_update(bContext *C, PointerRNA *ptr)
{
  rna_NodeSocketStandard_value_update(C, ptr);
  Main *bmain = CTX_data_main(C);
  DEG_relations_tag_update(bmain);
}

Span<EnumPropertyItem> RNA_node_enum_definition_itemf(const bke::RuntimeNodeEnumItems &enum_items,
                                                      Vector<EnumPropertyItem> &r_items)
{
  EnumPropertyItem tmp = {0};

  for (const bke::RuntimeNodeEnumItem &item : enum_items.items) {
    tmp.value = item.identifier;
    /* Item name is unique and used as the RNA identifier as well.
     * The integer value is persistent and unique and should be used
     * when storing the enum value. */
    tmp.identifier = item.name.c_str();
    tmp.icon = item.icon;
    tmp.name = item.name.c_str();
    tmp.description = item.description.c_str();

    r_items.append(tmp);
  }

  return r_items;
}

Span<EnumPropertyItem> RNA_node_socket_menu_itemf(bContext * /*C*/,
                                                  PointerRNA *ptr,
                                                  PropertyRNA *prop,
                                                  Vector<EnumPropertyItem> &r_items)
{
  const bNodeSocket *socket = static_cast<bNodeSocket *>(ptr->data);
  if (!socket) {
    return rna_enum_dummy_NULL_items;
  }
  const bNodeSocketValueMenu *data = static_cast<bNodeSocketValueMenu *>(socket->default_value);
  if (!data->enum_items) {
    return rna_enum_dummy_NULL_items;
  }
  const char *socket_translation_context = bke::node_socket_translation_context(*socket);
  rna::PropertyBuilder(prop).translation_context(socket_translation_context);
  return RNA_node_enum_definition_itemf(*data->enum_items, r_items);
}

std::optional<std::string> rna_NodeSocketString_filepath_filter(const bContext * /*C*/,
                                                                PointerRNA *ptr,
                                                                PropertyRNA * /*prop*/)
{
  bNodeSocket *socket = static_cast<bNodeSocket *>(ptr->data);
  BLI_assert(socket->type == SOCK_STRING);
  if (const auto *decl = dynamic_cast<const nodes::decl::String *>(socket->runtime->declaration)) {
    return decl->path_filter;
  }
  return std::nullopt;
}

}  // namespace blender

#else

namespace blender {

static void rna_def_node_socket(BlenderRNA *brna)
{
  static const EnumPropertyItem rna_enum_node_socket_display_shape_items[] = {
      {SOCK_DISPLAY_SHAPE_CIRCLE, "CIRCLE", 0, "Circle", ""},
      {SOCK_DISPLAY_SHAPE_SQUARE, "SQUARE", 0, "Square", ""},
      {SOCK_DISPLAY_SHAPE_DIAMOND, "DIAMOND", 0, "Diamond", ""},
      {SOCK_DISPLAY_SHAPE_CIRCLE_DOT, "CIRCLE_DOT", 0, "Circle with inner dot", ""},
      {SOCK_DISPLAY_SHAPE_SQUARE_DOT, "SQUARE_DOT", 0, "Square with inner dot", ""},
      {SOCK_DISPLAY_SHAPE_DIAMOND_DOT, "DIAMOND_DOT", 0, "Diamond with inner dot", ""},
      {SOCK_DISPLAY_SHAPE_LINE, "LINE", 0, "Line", ""},
      {SOCK_DISPLAY_SHAPE_VOLUME_GRID, "VOLUME_GRID", 0, "Volume Grid", ""},
      {SOCK_DISPLAY_SHAPE_LIST, "LIST", 0, "List", ""}};

  static const float default_draw_color[] = {0.0f, 0.0f, 0.0f, 1.0f};

  rna::StructBuilder srna = rna::add_struct(brna, "NodeSocket");
  srna.label("Node Socket")
      .description("Input or output socket of a node")
      .sdna("bNodeSocket")
      .refine_func("rna_NodeSocket_refine")
      .icon(ICON_NONE)
      .path_func("rna_NodeSocket_path")
      .register_funcs("rna_NodeSocket_register", "rna_NodeSocket_unregister", nullptr)
      .system_idprops_func("rna_NodeSocket_idprops");

  srna.add_string("name")
      .label("Name")
      .description("Socket name")
      .name_property()
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_string("label")
      .funcs("rna_NodeSocket_label_get", "rna_NodeSocket_label_length")
      .editable(false)
      .label("Label")
      .description(
          "Custom dynamic defined UI label for the socket. Can be translated if "
          "translation is enabled in the preferences");

  srna.add_string("identifier")
      .sdna("identifier")
      .editable(false)
      .label("Identifier")
      .description("Unique identifier for mapping sockets");

  srna.add_string("description")
      .sdna("description")
      .label("Tooltip")
      .description("Socket tooltip")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_bool("is_output")
      .funcs("rna_NodeSocket_is_output_get")
      .editable(false)
      .label("Is Output")
      .description("True if the socket is an output, otherwise input");

  srna.add_bool("select")
      .funcs("rna_NodeSocket_select_get")
      .editable(false)
      .label("Select")
      .description("True if the socket is selected");

  srna.add_bool("hide")
      .sdna("flag", SOCK_HIDDEN)
      .funcs(nullptr, "rna_NodeSocket_hide_set")
      .label("Hide")
      .description("Hide the socket")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("enabled")
      .sdna_negative("flag", SOCK_UNAVAIL)
      .label("Enabled")
      .description("Enable the socket")
      .update(NC_NODE | ND_DISPLAY, "rna_NodeSocket_enabled_update");

  srna.add_int("link_limit")
      .sdna("limit")
      .funcs("rna_NodeSocket_link_limit_get", "rna_NodeSocket_link_limit_set")
      .range(1, 0xFFF)
      .label("Link Limit")
      .description("Max number of links allowed for this socket")
      .update(NC_NODE | NA_EDITED);

  srna.add_bool("is_linked")
      .funcs("rna_NodeSocket_is_linked_get")
      .editable(false)
      .label("Linked")
      .description("True if the socket is connected");

  srna.add_bool("is_unavailable")
      .sdna("flag", SOCK_UNAVAIL)
      .editable(false)
      .label("Unavailable")
      .description("True if the socket is unavailable");

  srna.add_bool("is_multi_input")
      .sdna("flag", SOCK_MULTI_INPUT)
      .editable(false)
      .label("Multi Input")
      .description("True if the socket can accept multiple ordered input links");

  srna.add_bool("show_expanded")
      .no_deg_update()
      .sdna_negative("flag", SOCK_COLLAPSED)
      .label("Expanded")
      .description("Socket links are expanded in the user interface")
      .update(NC_NODE | NA_EDITED);

  srna.add_bool("is_inactive")
      .editable(false)
      .funcs("rna_NodeSocket_is_inactive_get")
      .label("Inactive")
      .description(
          "Socket is grayed out because it has been detected to not have any effect on the "
          "output");

  srna.add_bool("is_icon_visible")
      .editable(false)
      .funcs("rna_NodeSocket_is_icon_visible_get")
      .label("Icon Visible")
      .description("Socket is drawn as interactive icon in the node editor");

  srna.add_bool("hide_value")
      .sdna("flag", SOCK_HIDE_VALUE)
      .label("Hide Value")
      .description("Hide the socket input value")
      .update(NC_NODE | ND_DISPLAY);

  srna.add_bool("pin_gizmo")
      .sdna("flag", SOCK_GIZMO_PIN)
      .animatable(false)
      .label("Pin Gizmo")
      .description("Keep gizmo visible even when the node is not selected")
      .update(NC_NODE | ND_NODE_GIZMO);

  srna.add_pointer("node")
      .funcs("rna_NodeSocket_node_get")
      .struct_type("Node")
      .editable(false)
      .no_ownership()
      .override_no_comparison()
      .label("Node")
      .description("Node owning this socket");

  /* NOTE: The type property is used by standard sockets.
   * Ideally should be defined only for the registered subclass,
   * but to use the existing DNA is added in the base type here.
   * Future socket types can ignore or override this if needed. */

  srna.add_enum("type")
      .sdna("type")
      .items(rna_enum_node_socket_type_items)
      .default_value(SOCK_FLOAT)
      .funcs(nullptr, "rna_NodeSocket_type_set")
      .label("Type")
      .description("Data type")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_enum("display_shape")
      .sdna("display_shape")
      .items(rna_enum_node_socket_display_shape_items)
      .default_value(SOCK_DISPLAY_SHAPE_CIRCLE)
      .label("Shape")
      .description("Socket shape")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_enum("inferred_structure_type")
      .items(rna_enum_node_socket_structure_type_items)
      .editable(false)
      .funcs("rna_NodeSocket_inferred_structure_type_get")
      .label("Inferred Structure Type")
      .description(
          "Best known structure type of the socket. This may not match the "
          "socket shape, e.g. for unlinked input sockets");

  /* registration */
  srna.add_string("bl_idname")
      .funcs("rna_NodeSocket_bl_idname_get",
             "rna_NodeSocket_bl_idname_length",
             "rna_NodeSocket_bl_idname_set")
      .registerable()
      .label("ID Name");

  srna.add_string("bl_label")
      .funcs("rna_NodeSocket_bl_label_get",
             "rna_NodeSocket_bl_label_length",
             "rna_NodeSocket_bl_label_set")
      .registerable_optional()
      .label("Type Label")
      .description("Label to display for the socket type in the UI");

  srna.add_string("bl_subtype_label")
      .funcs("rna_NodeSocket_bl_subtype_label_get",
             "rna_NodeSocket_bl_subtype_label_length",
             "rna_NodeSocket_bl_subtype_label_set")
      .registerable_optional()
      .label("Subtype Label")
      .description("Label to display for the socket subtype in the UI");

  /* draw socket */
  rna::FunctionBuilder func = srna.add_function("draw");
  func.description("Draw socket").registerable();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node the socket belongs to")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("text")
      .label("Text")
      .description("Text label to draw alongside properties")
      // .default_value("")
      .required();

  func = srna.add_function("draw_color");
  func.description("Color of the socket icon").registerable_optional();
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node the socket belongs to")
      .never_null()
      .required()
      .rna_pointer();
  func.add_float_array("color", 4)
      .label("Color")
      .default_value(default_draw_color)
      .range(0.0f, 1.0f)
      .step(1)
      .function_output();

  func = srna.add_function("draw_color_simple");
  func.description(
          "Color of the socket icon. Used to draw sockets in places where the socket does not "
          "belong "
          "to a node, like the node interface panel. Also used to draw node sockets if draw_color "
          "is "
          "not defined.")
      .no_self()
      .registerable_optional();
  func.add_float_array("color", 4)
      .label("Color")
      .default_value(default_draw_color)
      .range(0.0f, 1.0f)
      .step(1)
      .function_output();
}

static void rna_def_node_socket_standard(BlenderRNA *brna)
{
  /* XXX Workaround: Registered functions are not exposed in python by bpy,
   * it expects them to be registered from python and use the native implementation.
   * However, the standard socket types below are not registering these functions from python,
   * so in order to call them in py scripts we need to overload and
   * replace them with plain C callbacks.
   * These types provide a usable basis for socket types defined in C.
   */

  static const float default_draw_color[] = {0.0f, 0.0f, 0.0f, 1.0f};

  rna::StructBuilder srna = rna::add_struct(brna, "NodeSocketStandard", "NodeSocket");
  srna.sdna("bNodeSocket");

  /* draw socket */
  rna::FunctionBuilder func = srna.add_function("draw", "rna_NodeSocketStandard_draw");
  func.use_self_id().description("Draw socket");
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node the socket belongs to")
      .never_null()
      .required()
      .rna_pointer();
  func.add_string("text")
      .label("Text")
      .description("Text label to draw alongside properties")
      // .default_value("")
      .required();

  func = srna.add_function("draw_color", "rna_NodeSocketStandard_draw_color");
  func.use_self_id().description("Color of the socket icon");
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node the socket belongs to")
      .never_null()
      .required()
      .rna_pointer();
  func.add_float_array("color", 4)
      .label("Color")
      .default_value(default_draw_color)
      .range(0.0f, 1.0f)
      .step(1)
      .function_output();

  func = srna.add_function("draw_color_simple", "rna_NodeSocketStandard_draw_color_simple");
  func.description("Color of the socket icon").use_self_type().registerable_optional();
  func.add_float_array("color", 4)
      .label("Color")
      .default_value(default_draw_color)
      .range(0.0f, 1.0f)
      .step(1)
      .function_output();
}

/* Common functions for all builtin socket interface types. */
static void rna_def_node_tree_interface_socket_builtin(rna::StructBuilder srna)
{
  /* Override for functions, invoking the typeinfo callback directly
   * instead of expecting an existing RNA registered function implementation.
   */

  rna::FunctionBuilder func = srna.add_function("draw",
                                                "rna_NodeTreeInterfaceSocket_draw_builtin");
  func.use_self_id().description("Draw interface socket settings");
  func.add_pointer("context").struct_type("Context").label("").never_null().required();
  func.add_pointer("layout")
      .struct_type("UILayout")
      .label("Layout")
      .description("Layout in the UI")
      .never_null()
      .required();

  func = srna.add_function("init_socket", "rna_NodeTreeInterfaceSocket_init_socket_builtin");
  func.description("Initialize a node socket instance").use_self_id().allow_write();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node of the socket to initialize")
      .never_null()
      .required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("Socket")
      .description("Socket to initialize")
      .never_null()
      .required();
  func.add_string("data_path")
      .label("Data Path")
      .description("Path to specialized socket data")
      .required();

  func = srna.add_function("from_socket", "rna_NodeTreeInterfaceSocket_from_socket_builtin");
  func.description("Setup template parameters from an existing socket")
      .use_self_id()
      .allow_write();
  func.add_pointer("node")
      .struct_type("Node")
      .label("Node")
      .description("Node of the original socket")
      .never_null()
      .required();
  func.add_pointer("socket")
      .struct_type("NodeSocket")
      .label("Socket")
      .description("Original socket")
      .never_null()
      .required();
}

static void rna_def_node_socket_float(BlenderRNA *brna,
                                      const char *identifier,
                                      PropertySubType subtype)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Float Node Socket")
      .description("Floating-point number socket of a node")
      .icon(ICON_NODE_SOCKET_FLOAT)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueFloat", "default_value");

  srna.add_float("default_value", subtype)
      .sdna("value")
      .funcs(nullptr,
             nullptr,
             "rna_NodeSocketStandard_float_range",
             "rna_NodeSocketStandard_float_precision")
      .default_func("rna_NodeSocketStandard_float_default")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_float(BlenderRNA *brna,
                                                const char *identifier,
                                                PropertySubType subtype)
{
  rna::StructBuilder srna;
  float value_default;

  /* choose sensible common default based on subtype */
  switch (subtype) {
    case PROP_FACTOR:
      value_default = 1.0f;
      break;
    case PROP_PERCENTAGE:
      value_default = 100.0f;
      break;
    default:
      value_default = 0.0f;
      break;
  }

  srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Float Node Socket Interface")
      .description("Floating-point number socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueFloat", "socket_data");

  srna.add_enum("subtype")
      .items(rna_enum_dummy_DEFAULT_items)
      .sdna("subtype")
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketFloat_subtype_itemf")
      .animatable(false)
      .label("Subtype")
      .description("Subtype of the default value")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_float("default_value", subtype)
      .sdna("value")
      .default_value(value_default)
      .animatable(false)
      .funcs(nullptr,
             nullptr,
             "rna_NodeTreeInterfaceSocketFloat_default_value_range",
             "rna_NodeTreeInterfaceSocketFloat_default_value_precision")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_float("min_value")
      .sdna("min")
      .animatable(false)
      .label("Minimum Value")
      .description("Minimum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_float("max_value")
      .sdna("max")
      .animatable(false)
      .label("Maximum Value")
      .description("Maximum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_int("precision")
      .sdna("precision")
      .animatable(false)
      .label("Precision")
      .description("Number of decimal places to display")
      .range(0, 6)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_float("step")
      .sdna("step")
      .animatable(false)
      .range(UI_PRECISION_FLOAT_STEP_MIN, UI_PRECISION_FLOAT_STEP_MAX)
      .label("Step")
      .description("Step size for incrementing/decrementing the value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_int(BlenderRNA *brna,
                                    const char *identifier,
                                    PropertySubType subtype)
{
  rna::StructBuilder srna;
  int value_default;

  /* choose sensible common default based on subtype */
  switch (subtype) {
    case PROP_FACTOR:
      value_default = 1;
      break;
    case PROP_PERCENTAGE:
      value_default = 100;
      break;
    default:
      value_default = 0;
      break;
  }

  srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Integer Node Socket")
      .description("Integer number socket of a node")
      .icon(ICON_NODE_SOCKET_INT)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueInt", "default_value");

  srna.add_int("default_value", subtype)
      .sdna("value")
      .default_value(value_default)
      .funcs(nullptr, nullptr, "rna_NodeSocketStandard_int_range")
      .default_func("rna_NodeSocketStandard_int_default")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_int(BlenderRNA *brna,
                                              const char *identifier,
                                              PropertySubType subtype)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Integer Node Socket Interface")
      .description("Integer number socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueInt", "socket_data");

  srna.add_enum("subtype")
      .items(rna_enum_dummy_DEFAULT_items)
      .sdna("subtype")
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketInt_subtype_itemf")
      .animatable(false)
      .label("Subtype")
      .description("Subtype of the default value")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_int("default_value", subtype)
      .sdna("value")
      .animatable(false)
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketInt_default_value_range")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_int("min_value")
      .sdna("min")
      .animatable(false)
      .label("Minimum Value")
      .description("Minimum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_int("max_value")
      .sdna("max")
      .animatable(false)
      .label("Maximum Value")
      .description("Maximum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_bool(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Boolean Node Socket")
      .description("Boolean value socket of a node")
      .icon(ICON_NODE_SOCKET_BOOLEAN)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueBoolean", "default_value");

  srna.add_bool("default_value")
      .sdna("value", 1)
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .default_func("rna_NodeSocketStandard_boolean_default")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_bool(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Boolean Node Socket Interface")
      .description("Boolean value socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueBoolean", "socket_data");

  srna.add_bool("default_value")
      .sdna("value", 1)
      .animatable(false)
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_rotation(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Rotation Node Socket")
      .description("Rotation value socket of a node")
      .icon(ICON_NODE_SOCKET_ROTATION)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueRotation", "default_value");

  srna.add_float_array("default_value", 3, PROP_EULER)
      .sdna("value_euler")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_rotation(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Rotation Node Socket Interface")
      .description("Rotation value socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueRotation", "socket_data");

  srna.add_float_array("default_value", 3, PROP_EULER)
      .sdna("value_euler")
      .animatable(false)
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_matrix(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Matrix Node Socket")
      .description("Matrix value socket of a node")
      .icon(ICON_NODE_SOCKET_MATRIX)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_matrix(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Matrix Node Socket Interface")
      .description("Matrix value socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_vector(BlenderRNA *brna,
                                       const char *identifier,
                                       PropertySubType subtype,
                                       int dimensions)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Vector Node Socket")
      .description("3D vector socket of a node")
      .icon(ICON_NODE_SOCKET_VECTOR)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueVector", "default_value");

  srna.add_float_array("default_value", dimensions, subtype)
      .sdna("value")
      .default_func("rna_NodeSocketStandard_vector_default")
      .funcs(nullptr, nullptr, "rna_NodeSocketStandard_vector_range")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_vector(BlenderRNA *brna,
                                                 const char *identifier,
                                                 PropertySubType subtype,
                                                 int dimensions)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Vector Node Socket Interface")
      .description("3D vector socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueVector", "socket_data");

  srna.add_enum("subtype")
      .items(rna_enum_dummy_DEFAULT_items)
      .sdna("subtype")
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketVector_subtype_itemf")
      .animatable(false)
      .label("Subtype")
      .description("Subtype of the default value")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_int("dimensions")
      .sdna("dimensions")
      .range(2, 4)
      .animatable(false)
      .label("Dimensions")
      .description("Dimensions of the vector socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_float_array("default_value", dimensions, subtype)
      .sdna("value")
      .animatable(false)
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketVector_default_value_range")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_float("min_value")
      .sdna("min")
      .animatable(false)
      .label("Minimum Value")
      .description("Minimum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_float("max_value")
      .sdna("max")
      .animatable(false)
      .label("Maximum Value")
      .description("Maximum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_int_vector(BlenderRNA *brna,
                                           const char *identifier,
                                           PropertySubType subtype,
                                           int dimensions)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Integer Vector Node Socket")
      .description("Integer vector socket of a node")
      .icon(ICON_NODE_SOCKET_INT_VECTOR)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueIntVector", "default_value");

  srna.add_int_array("default_value", dimensions, subtype)
      .sdna("value")
      .default_func("rna_NodeSocketStandard_int_vector_default")
      .funcs(nullptr, nullptr, "rna_NodeSocketStandard_int_vector_range")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_int_vector(BlenderRNA *brna,
                                                     const char *identifier,
                                                     PropertySubType subtype,
                                                     int dimensions)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Integer Vector Node Socket Interface")
      .description("Integer vector socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueIntVector", "socket_data");

  srna.add_enum("subtype")
      .items(rna_enum_dummy_DEFAULT_items)
      .sdna("subtype")
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketIntVector_subtype_itemf")
      .animatable(false)
      .label("Subtype")
      .description("Subtype of the default value")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_int("dimensions")
      .sdna("dimensions")
      .range(2, 3)
      .animatable(false)
      .label("Dimensions")
      .description("Dimensions of the integer vector socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  srna.add_int_array("default_value", dimensions, subtype)
      .sdna("value")
      .animatable(false)
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketIntVector_default_value_range")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_int("min_value")
      .sdna("min")
      .animatable(false)
      .label("Minimum Value")
      .description("Minimum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_int("max_value")
      .sdna("max")
      .animatable(false)
      .label("Maximum Value")
      .description("Maximum value")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_color(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Color Node Socket")
      .description("RGBA color socket of a node")
      .icon(ICON_NODE_SOCKET_RGBA)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueRGBA", "default_value");

  srna.add_float_array("default_value", 4, PROP_COLOR)
      .sdna("value")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .default_func("rna_NodeSocketStandard_color_default")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_color(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Color Node Socket Interface")
      .description("RGBA color socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueRGBA", "socket_data");

  srna.add_float_array("default_value", 4, PROP_COLOR)
      .sdna("value")
      .animatable(false)
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_string(BlenderRNA *brna,
                                       const char *identifier,
                                       PropertySubType subtype)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("String Node Socket")
      .description("String socket of a node")
      .icon(ICON_NODE_SOCKET_STRING)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueString", "default_value");

  rna::StringPropertyBuilder prop = srna.add_string("default_value", subtype)
                                        .sdna("value")
                                        .ui_name_func("rna_NodeSocketStandard_name_func")
                                        .ui_description_func(
                                            "rna_NodeSocketStandard_description_func")
                                        .default_func("rna_NodeSocketStandard_string_default")
                                        .update(NC_NODE | NA_EDITED,
                                                "rna_NodeSocketStandard_value_update")
                                        .context_update();

  if (subtype == PROP_FILEPATH) {
    prop.path_supports_blend_relative().filepath_filter_func(
        "rna_NodeSocketString_filepath_filter");
  }

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_string(BlenderRNA *brna,
                                                 const char *identifier,
                                                 PropertySubType subtype)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("String Node Socket Interface")
      .description("String socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueString", "socket_data");

  srna.add_enum("subtype")
      .items(rna_enum_dummy_DEFAULT_items)
      .sdna("subtype")
      .funcs(nullptr, nullptr, "rna_NodeTreeInterfaceSocketString_subtype_itemf")
      .animatable(false)
      .label("Subtype")
      .description("Subtype of the default value")
      .translation_context(BLT_I18NCONTEXT_UNIT)
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_subtype_update");

  rna::StringPropertyBuilder prop =
      srna.add_string("default_value", subtype)
          .sdna("value")
          .animatable(false)
          // TODO: Do I need to call rna::StringPropertyBuilder::funcs() here?
          .label("Default Value")
          .description("Input value used for unconnected socket")
          .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  if (subtype == PROP_FILEPATH) {
    prop.path_supports_blend_relative();
  }

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_menu(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Menu Node Socket")
      .description("Menu socket of a node")
      .icon(ICON_NODE_SOCKET_MENU)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueMenu", "default_value");

  srna.add_enum("default_value")
      .sdna("value")
      .items(rna_enum_dummy_NULL_items)
      .funcs(nullptr, nullptr, "RNA_node_socket_menu_itemf")
      .default_func("rna_NodeSocketStandard_menu_default")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_update")
      .animatable(false)
      .context_update();

  srna.sdna_from("bNodeSocket", nullptr);
}

static void rna_def_node_socket_interface_menu(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Menu Node Socket Interface")
      .description("Menu socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueMenu", "socket_data");

  srna.add_enum("default_value")
      .sdna("value")
      .items(rna_enum_dummy_NULL_items)
      .funcs(nullptr, nullptr, "RNA_node_tree_interface_socket_menu_itemf")
      .default_func("RNA_node_tree_interface_socket_menu_default")
      .animatable(false)
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.sdna_from("bNodeTreeInterfaceSocket", nullptr);

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_shader(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Shader Node Socket")
      .description("Shader socket of a node")
      .icon(ICON_NODE_SOCKET_SHADER)
      .sdna("bNodeSocket");
}

static void rna_def_node_socket_interface_shader(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Shader Node Socket Interface")
      .description("Shader socket of a node")
      .sdna("bNodeTreeInterfaceSocket");

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_object(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Object Node Socket")
      .description("Object socket of a node")
      .icon(ICON_NODE_SOCKET_OBJECT)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueObject", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Object")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_object(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Object Node Socket Interface")
      .description("Object socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueObject", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Object")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_image(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Image Node Socket")
      .description("Image socket of a node")
      .icon(ICON_NODE_SOCKET_IMAGE)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueImage", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Image")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library()
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");
}

static void rna_def_node_socket_interface_image(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Image Node Socket Interface")
      .description("Image socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueImage", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Image")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library()
      .funcs(nullptr, nullptr, nullptr, "rna_Image_no_renderresult_or_viewer_poll");

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_geometry(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Geometry Node Socket")
      .description("Geometry socket of a node")
      .icon(ICON_NODE_SOCKET_GEOMETRY)
      .sdna("bNodeSocket");
}

static void rna_def_node_socket_interface_geometry(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Geometry Node Socket Interface")
      .description("Geometry socket of a node")
      .sdna("bNodeTreeInterfaceSocket");

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_bundle(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Bundle Node Socket")
      .description("Bundle socket of a node")
      .icon(ICON_NODE_SOCKET_BUNDLE)
      .sdna("bNodeSocket");
}

static void rna_def_node_socket_interface_bundle(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Bundle Node Socket Interface")
      .description("Bundle socket of a node")
      .sdna("bNodeTreeInterfaceSocket");

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_closure(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Closure Node Socket")
      .description("Closure socket of a node")
      .icon(ICON_NODE_SOCKET_CLOSURE)
      .sdna("bNodeSocket");

  srna.sdna_from("bNodeSocketValueClosure", "default_value");

  srna.add_enum("closure_type")
      .sdna("type")
      .animatable(false)
      .items(rna_enum_socket_closure_type_items)
      .label("Type")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_pointer("curve_mapping")
      .label("Curve Mapping")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");

  srna.add_pointer("color_ramp")
      .label("Color Ramp")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocket_update");
}

static void rna_def_node_socket_interface_closure(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Closure Node Socket Interface")
      .description("Closure socket of a node")
      .sdna("bNodeTreeInterfaceSocket");

  rna_def_node_tree_interface_socket_builtin(srna);

  srna.sdna_from("bNodeSocketValueClosure", "socket_data");

  srna.add_enum("closure_type")
      .sdna("type")
      .animatable(false)
      .items(rna_enum_socket_closure_type_items)
      .label("Type")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_pointer("curve_mapping")
      .label("Curve Mapping")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");

  srna.add_pointer("color_ramp")
      .label("Color Ramp")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update");
}

static void rna_def_node_socket_collection(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Collection Node Socket")
      .description("Collection socket of a node")
      .icon(ICON_NODE_SOCKET_COLLECTION)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueCollection", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Collection")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_collection(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Collection Node Socket Interface")
      .description("Collection socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueCollection", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Collection")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_texture(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Texture Node Socket")
      .description("Texture socket of a node")
      .icon(ICON_NODE_SOCKET_TEXTURE)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueTexture", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Texture")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_texture(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Texture Node Socket Interface")
      .description("Texture socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueTexture", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Texture")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_material(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Material Node Socket")
      .description("Material socket of a node")
      .icon(ICON_NODE_SOCKET_MATERIAL)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueMaterial", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Material")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_material(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Material Node Socket Interface")
      .description("Material socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueMaterial", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Material")
      .funcs(nullptr, nullptr, nullptr, "rna_NodeTreeInterfaceSocketMaterial_default_value_poll")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();

  rna_def_node_tree_interface_socket_builtin(srna);
}

static void rna_def_node_socket_font(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Font Node Socket")
      .description("Font socket of a node")
      .icon(ICON_NODE_SOCKET_FONT)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueFont", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("VectorFont")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_font(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Font Node Socket Interface")
      .description("Font socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueFont", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("VectorFont")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();
}

static void rna_def_node_socket_scene(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Scene Node Socket")
      .description("Scene socket of a node")
      .icon(ICON_NODE_SOCKET_SCENE)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueScene", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Scene")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_scene(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Scene Node Socket Interface")
      .description("Scene socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueScene", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Scene")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();
}

static void rna_def_node_socket_text(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Text Node Socket")
      .description("Text socket of a node")
      .icon(ICON_NODE_SOCKET_TEXT)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueText", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Text")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_text(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Text Node Socket Interface")
      .description("Text socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueText", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Text")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();
}

static void rna_def_node_socket_mask(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Mask Node Socket")
      .description("Mask socket of a node")
      .icon(ICON_NODE_SOCKET_MASK)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueMask", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Mask")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_mask(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Mask Node Socket Interface")
      .description("Mask socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueMask", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Mask")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();
}

static void rna_def_node_socket_sound(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Sound Node Socket")
      .description("Sound socket of a node")
      .icon(ICON_NODE_SOCKET_SOUND)
      .sdna("bNodeSocket")
      .sdna_from("bNodeSocketValueSound", "default_value");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Sound")
      .ui_name_func("rna_NodeSocketStandard_name_func")
      .ui_description_func("rna_NodeSocketStandard_description_func")
      .update(NC_NODE | NA_EDITED, "rna_NodeSocketStandard_value_and_relation_update")
      .editable()
      .id_refcount()
      .context_update()
      .overridable_library();
}

static void rna_def_node_socket_interface_sound(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.label("Sound Node Socket Interface")
      .description("Sound socket of a node")
      .sdna("bNodeTreeInterfaceSocket")
      .sdna_from("bNodeSocketValueSound", "socket_data");

  srna.add_pointer("default_value")
      .sdna("value")
      .struct_type("Sound")
      .label("Default Value")
      .description("Input value used for unconnected socket")
      .update(NC_NODE | NA_EDITED, "rna_NodeTreeInterfaceItem_update")
      .editable()
      .id_refcount()
      .overridable_library();
}

static void rna_def_node_socket_dynamic(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.icon(ICON_NODE_SOCKET_DYNAMIC)
      .label("Dynamic Node Socket")
      .description("Dynamic socket of a node")
      .sdna("bNodeSocket");
}

static void rna_def_node_socket_interface_dynamic(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeTreeInterfaceSocket");
  srna.icon(ICON_NODE_SOCKET_DYNAMIC)
      .label("Dynamic Node Socket Interface")
      .description("Dynamic socket of a node")
      .sdna("bNodeTreeInterfaceSocket");
}

static void rna_def_node_socket_virtual(BlenderRNA *brna, const char *identifier)
{
  rna::StructBuilder srna = rna::add_struct(brna, identifier, "NodeSocketStandard");
  srna.label("Virtual Node Socket").description("Virtual socket of a node").sdna("bNodeSocket");
}

/* Info for generating static subtypes. */
struct bNodeSocketStaticTypeInfo {
  const char *socket_identifier;
  const char *interface_identifier;
  eNodeSocketDatatype type;
  PropertySubType subtype;
  const char *label;
};

/* NOTE: Socket and interface subtypes could be defined from a single central list,
 * but makesrna cannot have a dependency on BKE, so this list would have to live in RNA itself,
 * with BKE etc. accessing the RNA API to get the subtypes info. */
static const bNodeSocketStaticTypeInfo node_socket_subtypes[] = {
    {"NodeSocketFloat", "NodeTreeInterfaceSocketFloat", SOCK_FLOAT, PROP_NONE},
    {"NodeSocketFloatUnsigned", "NodeTreeInterfaceSocketFloatUnsigned", SOCK_FLOAT, PROP_UNSIGNED},
    {"NodeSocketFloatPercentage",
     "NodeTreeInterfaceSocketFloatPercentage",
     SOCK_FLOAT,
     PROP_PERCENTAGE},
    {"NodeSocketFloatFactor", "NodeTreeInterfaceSocketFloatFactor", SOCK_FLOAT, PROP_FACTOR},
    {"NodeSocketFloatMass", "NodeTreeInterfaceSocketFloatMass", SOCK_FLOAT, PROP_MASS},
    {"NodeSocketFloatAngle", "NodeTreeInterfaceSocketFloatAngle", SOCK_FLOAT, PROP_ANGLE},
    {"NodeSocketFloatTime", "NodeTreeInterfaceSocketFloatTime", SOCK_FLOAT, PROP_TIME},
    {"NodeSocketFloatTimeAbsolute",
     "NodeTreeInterfaceSocketFloatTimeAbsolute",
     SOCK_FLOAT,
     PROP_TIME_ABSOLUTE},
    {"NodeSocketFloatDistance", "NodeTreeInterfaceSocketFloatDistance", SOCK_FLOAT, PROP_DISTANCE},
    {"NodeSocketFloatWavelength",
     "NodeTreeInterfaceSocketFloatWavelength",
     SOCK_FLOAT,
     PROP_WAVELENGTH},
    {"NodeSocketFloatColorTemperature",
     "NodeTreeInterfaceSocketFloatColorTemperature",
     SOCK_FLOAT,
     PROP_COLOR_TEMPERATURE},
    {"NodeSocketFloatFrequency",
     "NodeTreeInterfaceSocketFloatFrequency",
     SOCK_FLOAT,
     PROP_FREQUENCY},
    {"NodeSocketFloatPixel", "NodeTreeInterfaceSocketFloatPixel", SOCK_FLOAT, PROP_PIXEL},
    {"NodeSocketFloatWavelengthUm",
     "NodeTreeInterfaceSocketFloatWavelengthUm",
     SOCK_FLOAT,
     PROP_WAVELENGTH_UM},

    {"NodeSocketInt", "NodeTreeInterfaceSocketInt", SOCK_INT, PROP_NONE},
    {"NodeSocketIntUnsigned", "NodeTreeInterfaceSocketIntUnsigned", SOCK_INT, PROP_UNSIGNED},
    {"NodeSocketIntPercentage", "NodeTreeInterfaceSocketIntPercentage", SOCK_INT, PROP_PERCENTAGE},
    {"NodeSocketIntFactor", "NodeTreeInterfaceSocketIntFactor", SOCK_INT, PROP_FACTOR},
    {"NodeSocketIntPixel", "NodeTreeInterfaceSocketIntPixel", SOCK_INT, PROP_PIXEL},

    {"NodeSocketBool", "NodeTreeInterfaceSocketBool", SOCK_BOOLEAN, PROP_NONE},

    {"NodeSocketVector", "NodeTreeInterfaceSocketVector", SOCK_VECTOR, PROP_NONE},
    {"NodeSocketVectorFactor", "NodeTreeInterfaceSocketVectorFactor", SOCK_VECTOR, PROP_FACTOR},
    {"NodeSocketVectorPercentage",
     "NodeTreeInterfaceSocketVectorPercentage",
     SOCK_VECTOR,
     PROP_PERCENTAGE},
    {"NodeSocketVectorTranslation",
     "NodeTreeInterfaceSocketVectorTranslation",
     SOCK_VECTOR,
     PROP_TRANSLATION},
    {"NodeSocketVectorDirection",
     "NodeTreeInterfaceSocketVectorDirection",
     SOCK_VECTOR,
     PROP_DIRECTION},
    {"NodeSocketVectorVelocity",
     "NodeTreeInterfaceSocketVectorVelocity",
     SOCK_VECTOR,
     PROP_VELOCITY},
    {"NodeSocketVectorAcceleration",
     "NodeTreeInterfaceSocketVectorAcceleration",
     SOCK_VECTOR,
     PROP_ACCELERATION},
    {"NodeSocketVectorEuler", "NodeTreeInterfaceSocketVectorEuler", SOCK_VECTOR, PROP_EULER},
    {"NodeSocketVectorXYZ", "NodeTreeInterfaceSocketVectorXYZ", SOCK_VECTOR, PROP_XYZ},
    {"NodeSocketVectorPixel", "NodeTreeInterfaceSocketVectorPixel", SOCK_VECTOR, PROP_PIXEL},

    {"NodeSocketVector2D", "NodeTreeInterfaceSocketVector2D", SOCK_VECTOR, PROP_NONE},
    {"NodeSocketVectorFactor2D",
     "NodeTreeInterfaceSocketVectorFactor2D",
     SOCK_VECTOR,
     PROP_FACTOR},
    {"NodeSocketVectorPercentage2D",
     "NodeTreeInterfaceSocketVectorPercentage2D",
     SOCK_VECTOR,
     PROP_PERCENTAGE},
    {"NodeSocketVectorTranslation2D",
     "NodeTreeInterfaceSocketVectorTranslation2D",
     SOCK_VECTOR,
     PROP_TRANSLATION},
    {"NodeSocketVectorDirection2D",
     "NodeTreeInterfaceSocketVectorDirection2D",
     SOCK_VECTOR,
     PROP_DIRECTION},
    {"NodeSocketVectorVelocity2D",
     "NodeTreeInterfaceSocketVectorVelocity2D",
     SOCK_VECTOR,
     PROP_VELOCITY},
    {"NodeSocketVectorAcceleration2D",
     "NodeTreeInterfaceSocketVectorAcceleration2D",
     SOCK_VECTOR,
     PROP_ACCELERATION},
    {"NodeSocketVectorEuler2D", "NodeTreeInterfaceSocketVectorEuler2D", SOCK_VECTOR, PROP_EULER},
    {"NodeSocketVectorXYZ2D", "NodeTreeInterfaceSocketVectorXYZ2D", SOCK_VECTOR, PROP_XYZ},
    {"NodeSocketVectorPixel2D", "NodeTreeInterfaceSocketVectorPixel2D", SOCK_VECTOR, PROP_PIXEL},

    {"NodeSocketVector4D", "NodeTreeInterfaceSocketVector4D", SOCK_VECTOR, PROP_NONE},
    {"NodeSocketVectorFactor4D",
     "NodeTreeInterfaceSocketVectorFactor4D",
     SOCK_VECTOR,
     PROP_FACTOR},
    {"NodeSocketVectorPercentage4D",
     "NodeTreeInterfaceSocketVectorPercentage4D",
     SOCK_VECTOR,
     PROP_PERCENTAGE},
    {"NodeSocketVectorTranslation4D",
     "NodeTreeInterfaceSocketVectorTranslation4D",
     SOCK_VECTOR,
     PROP_TRANSLATION},
    {"NodeSocketVectorDirection4D",
     "NodeTreeInterfaceSocketVectorDirection4D",
     SOCK_VECTOR,
     PROP_DIRECTION},
    {"NodeSocketVectorVelocity4D",
     "NodeTreeInterfaceSocketVectorVelocity4D",
     SOCK_VECTOR,
     PROP_VELOCITY},
    {"NodeSocketVectorAcceleration4D",
     "NodeTreeInterfaceSocketVectorAcceleration4D",
     SOCK_VECTOR,
     PROP_ACCELERATION},
    {"NodeSocketVectorEuler4D", "NodeTreeInterfaceSocketVectorEuler4D", SOCK_VECTOR, PROP_EULER},
    {"NodeSocketVectorXYZ4D", "NodeTreeInterfaceSocketVectorXYZ4D", SOCK_VECTOR, PROP_XYZ},
    {"NodeSocketVectorPixel4D", "NodeTreeInterfaceSocketVectorPixel4D", SOCK_VECTOR, PROP_PIXEL},

    /* 2D Integer Vector types. */
    {"NodeSocketIntVector2D", "NodeTreeInterfaceSocketIntVector2D", SOCK_INT_VECTOR, PROP_NONE},
    {"NodeSocketIntVectorUnsigned2D",
     "NodeTreeInterfaceSocketIntVectorUnsigned2D",
     SOCK_INT_VECTOR,
     PROP_UNSIGNED},
    {"NodeSocketIntVectorPercentage2D",
     "NodeTreeInterfaceSocketIntVectorPercentage2D",
     SOCK_INT_VECTOR,
     PROP_PERCENTAGE},
    {"NodeSocketIntVectorFactor2D",
     "NodeTreeInterfaceSocketIntVectorFactor2D",
     SOCK_INT_VECTOR,
     PROP_FACTOR},
    {"NodeSocketIntVectorPixel2D",
     "NodeTreeInterfaceSocketIntVectorPixel2D",
     SOCK_INT_VECTOR,
     PROP_PIXEL},

    /* 3D Integer Vector types. */
    {"NodeSocketIntVector3D", "NodeTreeInterfaceSocketIntVector3D", SOCK_INT_VECTOR, PROP_NONE},
    {"NodeSocketIntVectorUnsigned3D",
     "NodeTreeInterfaceSocketIntVectorUnsigned3D",
     SOCK_INT_VECTOR,
     PROP_UNSIGNED},
    {"NodeSocketIntVectorPercentage3D",
     "NodeTreeInterfaceSocketIntVectorPercentage3D",
     SOCK_INT_VECTOR,
     PROP_PERCENTAGE},
    {"NodeSocketIntVectorFactor3D",
     "NodeTreeInterfaceSocketIntVectorFactor3D",
     SOCK_INT_VECTOR,
     PROP_FACTOR},
    {"NodeSocketIntVectorPixel3D",
     "NodeTreeInterfaceSocketIntVectorPixel3D",
     SOCK_INT_VECTOR,
     PROP_PIXEL},

    {"NodeSocketRotation", "NodeTreeInterfaceSocketRotation", SOCK_ROTATION, PROP_NONE},
    {"NodeSocketMatrix", "NodeTreeInterfaceSocketMatrix", SOCK_MATRIX, PROP_NONE},

    {"NodeSocketColor", "NodeTreeInterfaceSocketColor", SOCK_RGBA, PROP_NONE},
    {"NodeSocketString", "NodeTreeInterfaceSocketString", SOCK_STRING, PROP_NONE},
    {"NodeSocketStringFilePath",
     "NodeTreeInterfaceSocketStringFilePath",
     SOCK_STRING,
     PROP_FILEPATH},
    {"NodeSocketShader", "NodeTreeInterfaceSocketShader", SOCK_SHADER, PROP_NONE},
    {"NodeSocketObject", "NodeTreeInterfaceSocketObject", SOCK_OBJECT, PROP_NONE},
    {"NodeSocketImage", "NodeTreeInterfaceSocketImage", SOCK_IMAGE, PROP_NONE},
    {"NodeSocketGeometry", "NodeTreeInterfaceSocketGeometry", SOCK_GEOMETRY, PROP_NONE},
    {"NodeSocketCollection", "NodeTreeInterfaceSocketCollection", SOCK_COLLECTION, PROP_NONE},
    {"NodeSocketTexture", "NodeTreeInterfaceSocketTexture", SOCK_TEXTURE, PROP_NONE},
    {"NodeSocketMaterial", "NodeTreeInterfaceSocketMaterial", SOCK_MATERIAL, PROP_NONE},
    {"NodeSocketMenu", "NodeTreeInterfaceSocketMenu", SOCK_MENU, PROP_NONE},
    {"NodeSocketBundle", "NodeTreeInterfaceSocketBundle", SOCK_BUNDLE, PROP_NONE},
    {"NodeSocketClosure", "NodeTreeInterfaceSocketClosure", SOCK_CLOSURE, PROP_NONE},
    {"NodeSocketFont", "NodeTreeInterfaceSocketFont", SOCK_FONT, PROP_NONE},
    {"NodeSocketScene", "NodeTreeInterfaceSocketScene", SOCK_SCENE, PROP_NONE},
    {"NodeSocketText", "NodeTreeInterfaceSocketText", SOCK_TEXT_ID, PROP_NONE},
    {"NodeSocketMask", "NodeTreeInterfaceSocketMask", SOCK_MASK, PROP_NONE},
    {"NodeSocketSound", "NodeTreeInterfaceSocketSound", SOCK_SOUND, PROP_NONE},
    {"NodeSocketDynamic", "NodeTreeInterfaceSocketDynamic", SOCK_DYNAMIC, PROP_NONE},
};

static void rna_def_node_socket_subtypes(BlenderRNA *brna)
{
  for (const bNodeSocketStaticTypeInfo &info : node_socket_subtypes) {
    const char *identifier = info.socket_identifier;

    switch (info.type) {
      case SOCK_FLOAT:
        rna_def_node_socket_float(brna, identifier, info.subtype);
        break;
      case SOCK_INT:
        rna_def_node_socket_int(brna, identifier, info.subtype);
        break;
      case SOCK_BOOLEAN:
        rna_def_node_socket_bool(brna, identifier);
        break;
      case SOCK_ROTATION:
        rna_def_node_socket_rotation(brna, identifier);
        break;
      case SOCK_MATRIX:
        rna_def_node_socket_matrix(brna, identifier);
        break;
      case SOCK_VECTOR:
        if (StringRef(identifier).endswith("2D")) {
          rna_def_node_socket_vector(brna, identifier, info.subtype, 2);
        }
        else if (StringRef(identifier).endswith("4D")) {
          rna_def_node_socket_vector(brna, identifier, info.subtype, 4);
        }
        else {
          rna_def_node_socket_vector(brna, identifier, info.subtype, 3);
        }
        break;
      case SOCK_INT_VECTOR:
        if (StringRef(identifier).endswith("2D")) {
          rna_def_node_socket_int_vector(brna, identifier, info.subtype, 2);
        }
        else {
          rna_def_node_socket_int_vector(brna, identifier, info.subtype, 3);
        }
        break;
      case SOCK_RGBA:
        rna_def_node_socket_color(brna, identifier);
        break;
      case SOCK_STRING:
        rna_def_node_socket_string(brna, identifier, info.subtype);
        break;
      case SOCK_SHADER:
        rna_def_node_socket_shader(brna, identifier);
        break;
      case SOCK_OBJECT:
        rna_def_node_socket_object(brna, identifier);
        break;
      case SOCK_IMAGE:
        rna_def_node_socket_image(brna, identifier);
        break;
      case SOCK_GEOMETRY:
        rna_def_node_socket_geometry(brna, identifier);
        break;
      case SOCK_COLLECTION:
        rna_def_node_socket_collection(brna, identifier);
        break;
      case SOCK_TEXTURE:
        rna_def_node_socket_texture(brna, identifier);
        break;
      case SOCK_MATERIAL:
        rna_def_node_socket_material(brna, identifier);
        break;
      case SOCK_MENU:
        rna_def_node_socket_menu(brna, identifier);
        break;
      case SOCK_BUNDLE:
        rna_def_node_socket_bundle(brna, identifier);
        break;
      case SOCK_CLOSURE:
        rna_def_node_socket_closure(brna, identifier);
        break;
      case SOCK_FONT:
        rna_def_node_socket_font(brna, identifier);
        break;
      case SOCK_SCENE:
        rna_def_node_socket_scene(brna, identifier);
        break;
      case SOCK_TEXT_ID:
        rna_def_node_socket_text(brna, identifier);
        break;
      case SOCK_MASK:
        rna_def_node_socket_mask(brna, identifier);
        break;
      case SOCK_SOUND:
        rna_def_node_socket_sound(brna, identifier);
        break;
      case SOCK_DYNAMIC:
        rna_def_node_socket_dynamic(brna, identifier);
        break;

      case SOCK_CUSTOM:
        break;
    }
  }

  rna_def_node_socket_virtual(brna, "NodeSocketVirtual");
}

void rna_def_node_socket_interface_subtypes(BlenderRNA *brna)
{
  /* NOTE: interface items are defined outside this file.
   * The subtypes must be defined after the base type, so this function
   * is called from the interface rna file to ensure correct order. */

  for (const bNodeSocketStaticTypeInfo &info : node_socket_subtypes) {
    const char *identifier = info.interface_identifier;

    switch (info.type) {
      case SOCK_FLOAT:
        rna_def_node_socket_interface_float(brna, identifier, info.subtype);
        break;
      case SOCK_INT:
        rna_def_node_socket_interface_int(brna, identifier, info.subtype);
        break;
      case SOCK_BOOLEAN:
        rna_def_node_socket_interface_bool(brna, identifier);
        break;
      case SOCK_ROTATION:
        rna_def_node_socket_interface_rotation(brna, identifier);
        break;
      case SOCK_MATRIX:
        rna_def_node_socket_interface_matrix(brna, identifier);
        break;
      case SOCK_VECTOR:
        if (StringRef(identifier).endswith("2D")) {
          rna_def_node_socket_interface_vector(brna, identifier, info.subtype, 2);
        }
        else if (StringRef(identifier).endswith("4D")) {
          rna_def_node_socket_interface_vector(brna, identifier, info.subtype, 4);
        }
        else {
          rna_def_node_socket_interface_vector(brna, identifier, info.subtype, 3);
        }
        break;
      case SOCK_INT_VECTOR:
        if (StringRef(identifier).endswith("2D")) {
          rna_def_node_socket_interface_int_vector(brna, identifier, info.subtype, 2);
        }
        else {
          rna_def_node_socket_interface_int_vector(brna, identifier, info.subtype, 3);
        }
        break;
      case SOCK_RGBA:
        rna_def_node_socket_interface_color(brna, identifier);
        break;
      case SOCK_STRING:
        rna_def_node_socket_interface_string(brna, identifier, info.subtype);
        break;
      case SOCK_MENU:
        rna_def_node_socket_interface_menu(brna, identifier);
        break;
      case SOCK_SHADER:
        rna_def_node_socket_interface_shader(brna, identifier);
        break;
      case SOCK_OBJECT:
        rna_def_node_socket_interface_object(brna, identifier);
        break;
      case SOCK_IMAGE:
        rna_def_node_socket_interface_image(brna, identifier);
        break;
      case SOCK_GEOMETRY:
        rna_def_node_socket_interface_geometry(brna, identifier);
        break;
      case SOCK_COLLECTION:
        rna_def_node_socket_interface_collection(brna, identifier);
        break;
      case SOCK_TEXTURE:
        rna_def_node_socket_interface_texture(brna, identifier);
        break;
      case SOCK_MATERIAL:
        rna_def_node_socket_interface_material(brna, identifier);
        break;
      case SOCK_BUNDLE:
        rna_def_node_socket_interface_bundle(brna, identifier);
        break;
      case SOCK_CLOSURE:
        rna_def_node_socket_interface_closure(brna, identifier);
        break;
      case SOCK_FONT:
        rna_def_node_socket_interface_font(brna, identifier);
        break;
      case SOCK_SCENE:
        rna_def_node_socket_interface_scene(brna, identifier);
        break;
      case SOCK_TEXT_ID:
        rna_def_node_socket_interface_text(brna, identifier);
        break;
      case SOCK_MASK:
        rna_def_node_socket_interface_mask(brna, identifier);
        break;
      case SOCK_SOUND:
        rna_def_node_socket_interface_sound(brna, identifier);
        break;
      case SOCK_DYNAMIC:
        rna_def_node_socket_interface_dynamic(brna, identifier);
        break;

      case SOCK_CUSTOM:
        break;
    }
  }
}

void RNA_def_node_socket_subtypes(BlenderRNA *brna)
{
  rna_def_node_socket(brna);

  rna_def_node_socket_standard(brna);
  rna_def_node_socket_subtypes(brna);
}

}  // namespace blender

#endif
