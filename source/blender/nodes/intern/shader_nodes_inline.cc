/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include <fmt/format.h>
#include <utility>
#include <variant>

#include "CLG_log.h"

#include "BKE_compute_context_cache.hh"
#include "BKE_lib_id.hh"
#include "BKE_node.hh"
#include "BKE_node_tree_update.hh"
#include "BKE_node_tree_zones.hh"
#include "BKE_type_conversions.hh"

#include "BLI_hash.hh"
#include "BLI_listbase.hh"
#include "BLI_math_vector_c.hh"
#include "BLI_stack.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"

#include "NOD_builtin_closure_trees.hh"
#include "NOD_menu_value.hh"
#include "NOD_multi_function.hh"
#include "NOD_node_declaration.hh"
#include "NOD_node_in_compute_context.hh"
#include "NOD_shader_nodes_inline.hh"
#include "NOD_shader_nodes_multi_function.hh"
#include "NOD_socket.hh"

static CLG_LogRef LOG = {"nodes.shader_inline"};

namespace blender::nodes {
namespace {

struct SocketValue;
struct BundleSocketValue;
using BundleSocketValuePtr = std::shared_ptr<BundleSocketValue>;

struct FallbackValue {};

/** This indicates that the value should be ignored when it is linked to an input socket. */
struct DanglingValue {};

struct NodeAndSocket {
  bNode *node = nullptr;
  bNodeSocket *socket = nullptr;
};

struct PrimitiveSocketValue {
  std::variant<int, float, bool, ColorGeometry4f, float3, MenuValue, std::string> value;

  const void *buffer() const
  {
    return std::visit([](auto &&value) -> const void * { return &value; }, value);
  }

  void *buffer()
  {
    return const_cast<void *>(const_cast<const PrimitiveSocketValue *>(this)->buffer());
  }

  static PrimitiveSocketValue from_value(const GPointer value)
  {
    const CPPType &type = *value.type();
    if (type.is<int>()) {
      return {*static_cast<const int *>(value.get())};
    }
    if (type.is<float>()) {
      return {*static_cast<const float *>(value.get())};
    }
    if (type.is<bool>()) {
      return {*static_cast<const bool *>(value.get())};
    }
    if (type.is<ColorGeometry4f>()) {
      return {*static_cast<const ColorGeometry4f *>(value.get())};
    }
    if (type.is<float3>()) {
      return {*static_cast<const float3 *>(value.get())};
    }
    if (type.is<MenuValue>()) {
      return {*static_cast<const MenuValue *>(value.get())};
    }
    if (type.is<std::string>()) {
      return {*static_cast<const std::string *>(value.get())};
    }
    BLI_assert_unreachable();
    return {};
  }
};

/** References an output socket in the generated node tree. */
struct LinkedSocketValue {
  bNode *node = nullptr;
  bNodeSocket *socket = nullptr;
};

/** References an input socket in the source node tree. */
struct InputSocketValue {
  const bNodeSocket *socket = nullptr;
};

struct ClosureZoneValue {
  const bke::bNodeTreeZone *zone = nullptr;
  const ComputeContext *closure_creation_context = nullptr;
};

struct ColorRampClosureValue {
  const ColorBand *color_ramp = nullptr;
};

struct CurveMappingClosureValue {
  const CurveMapping *curve_mapping = nullptr;
  ClosureSocketValueType type = ClosureSocketValueType::None;
};

struct ClosureValue {
  std::variant<ClosureZoneValue, ColorRampClosureValue, CurveMappingClosureValue> value;
};

struct MultiInputValue {
  Vector<SocketValue, 0> values;
};

struct SocketValue {
  /**
   * The value of an arbitrary socket value can have one of many different types. At a high level
   * it can either have a specific constant-folded value, or it references a socket that can't be
   * constant-folded.
   */
  std::variant<FallbackValue,
               DanglingValue,
               LinkedSocketValue,
               InputSocketValue,
               PrimitiveSocketValue,
               ClosureValue,
               BundleSocketValuePtr,
               MultiInputValue>
      value;

  /** Try to get the value as a primitive value. */
  std::optional<PrimitiveSocketValue> to_primitive(const bke::bNodeSocketType &type) const
  {
    if (const auto *primitive_value = std::get_if<PrimitiveSocketValue>(&this->value)) {
      return *primitive_value;
    }
    if (const auto *input_socket_value = std::get_if<InputSocketValue>(&this->value)) {
      const bNodeSocket &socket = *input_socket_value->socket;
      BLI_assert(socket.type == type.type);
      if (!socket.runtime->declaration) {
        return std::nullopt;
      }
      if (!ELEM(socket_default_input_type(NTREE_SHADER, socket),
                NODE_DEFAULT_INPUT_VALUE,
                NODE_DEFAULT_INPUT_AUTO))
      {
        return std::nullopt;
      }
      switch (socket.typeinfo->type) {
        case SOCK_FLOAT:
          return PrimitiveSocketValue{socket.default_value_typed<bNodeSocketValueFloat>()->value};
        case SOCK_INT:
          return PrimitiveSocketValue{socket.default_value_typed<bNodeSocketValueInt>()->value};
        case SOCK_BOOLEAN:
          return PrimitiveSocketValue{
              bool(socket.default_value_typed<bNodeSocketValueBoolean>()->value)};
        case SOCK_VECTOR:
          return PrimitiveSocketValue{
              float3(socket.default_value_typed<bNodeSocketValueVector>()->value)};
        case SOCK_RGBA:
          return PrimitiveSocketValue{
              ColorGeometry4f(socket.default_value_typed<bNodeSocketValueRGBA>()->value)};
        case SOCK_MENU:
          return PrimitiveSocketValue{
              MenuValue(socket.default_value_typed<bNodeSocketValueMenu>()->value)};
        case SOCK_STRING:
          return PrimitiveSocketValue{
              std::string(socket.default_value_typed<bNodeSocketValueString>()->value)};
        default:
          return std::nullopt;
      }
    }
    if (std::get_if<FallbackValue>(&this->value)) {
      switch (type.type) {
        case SOCK_INT:
        case SOCK_BOOLEAN:
        case SOCK_VECTOR:
        case SOCK_RGBA:
        case SOCK_FLOAT:
        case SOCK_STRING:
        case SOCK_MENU:
          return PrimitiveSocketValue::from_value(
              {type.base_cpp_type, type.base_cpp_type->default_value()});
        default:
          return std::nullopt;
      }
    }
    return std::nullopt;
  }

  std::optional<ClosureValue> to_closure() const
  {
    if (const auto *closure_value = std::get_if<ClosureValue>(&this->value)) {
      return *closure_value;
    }
    if (const auto *input_socket_value = std::get_if<InputSocketValue>(&this->value)) {
      const bNodeSocket &socket = *input_socket_value->socket;
      if (socket.type != SOCK_CLOSURE) {
        return std::nullopt;
      }
      const auto &closure_socket_value = *socket.default_value_typed<bNodeSocketValueClosure>();
      switch (closure_socket_value.type) {
        case ClosureSocketValueType::None: {
          return std::nullopt;
        }
        case ClosureSocketValueType::FloatCurve:
        case ClosureSocketValueType::VectorCurves:
        case ClosureSocketValueType::RGBCurves: {
          if (!closure_socket_value.curve_mapping) {
            return std::nullopt;
          }
          return ClosureValue{
              CurveMappingClosureValue{closure_socket_value.curve_mapping,
                                       ClosureSocketValueType(closure_socket_value.type)}};
        }
        case ClosureSocketValueType::ColorRamp: {
          if (!closure_socket_value.color_ramp) {
            return std::nullopt;
          }
          return ClosureValue{ColorRampClosureValue{closure_socket_value.color_ramp}};
        }
      }
    }
    return std::nullopt;
  }
};

struct BundleSocketValue {
  struct Item {
    std::string key;
    SocketValue value;
    const bke::bNodeSocketType *socket_type = nullptr;
  };

  Vector<Item> items;
};

struct PreservedZone {
  bNode *input_node = nullptr;
  bNode *output_node = nullptr;
};

/** Source feeding a linked input socket, used for node deduplication. */
struct CanonicalSource {
  /** Upstream node, resolved to its merge representative if it is scheduled for merging. */
  const bNode *node = nullptr;
  int output_socket_index = 0;

  uint64_t hash() const
  {
    return get_default_hash(this->node, this->output_socket_index);
  }

  bool operator==(const CanonicalSource &other) const = default;
};

/**
 * When a repeat zone is preserved, the corresponding #RepeatZoneComputeContext will use this
 * iteration. It should be a value that is not a valid iteration index. This allows optionally
 * inlining the repeat zone later without reusing the same context for different values.
 */
constexpr int preserved_repeat_zone_iteration = -1;

class ShaderNodesInliner {
 private:
  /** Cache for intermediate values used during the inline process. */
  ResourceScope scope_;
  /** The original tree the has to be inlined. */
  const bNodeTree &src_tree_;
  /** The tree where the inlined nodes will be added. */
  bNodeTree &dst_tree_;
  /** Parameters passed in by the caller. */
  InlineShaderNodeTreeParams &params_;
  /** Simplifies building the all the compute contexts for nodes in zones and groups. */
  bke::ComputeContextCache compute_context_cache_;
  /**
   * Stores compute context of the direct parent of each zone. In most cases, this is just the
   * parent compute context directly, except for closures.
   */
  Map<const ComputeContext *, const ComputeContext *> parent_zone_contexts_;
  /** Stores the computed value for each socket. The final value for each socket may be constant */
  Map<SocketInContext, SocketValue> value_by_socket_;
  /**
   * Remember zone nodes that have been copied to the destination so that they can be connected
   * again in the end.
   */
  Map<NodeInContext, PreservedZone> copied_zone_by_zone_output_node_;
  /** Sockets that still have to be evaluated. */
  Stack<SocketInContext> scheduled_sockets_stack_;
  /** Knows how to compute between different data types. */
  const bke::DataTypeConversions &data_type_conversions_;
  /** This is used to generate unique names and ids. */
  int dst_node_counter_ = 0;

  struct FailedToInlineRepeatZone {
    const ComputeContext *parent_ctx = nullptr;
    int output_node_id = 0;

    friend bool operator==(const FailedToInlineRepeatZone &a,
                           const FailedToInlineRepeatZone &b) = default;

    uint64_t hash() const
    {
      return get_default_hash(this->parent_ctx, this->output_node_id);
    }
  };

  /**
   * Sometimes the inliner first attempts to preserve a repeat zone without knowing whether it
   * will succeed. In the general case (with passed in bundles and closures) that cannot be
   * determined in advance with 100% certainty. Since preserved repeat zones are an important
   * optimization, it's not enough to only have them when we can "prove" beforehand that it will
   * work. This proof might not be possible or expensive in some cases where preserving the repeat
   * zone would be possible.
   *
   * To solve this, the inliner can "backtrack" an earlier decision to preserve a repeat zone.
   * Basically, when it notices later that there is a specific error in the preserved repeat zone,
   * it can switch to inlining it instead.
   *
   * The backtracking is not perfect currently, it could leave behind some nodes in the generated
   * tree, but those are not connected to the final output. Those could still be removed in a
   * separate pass.
   */
  Set<FailedToInlineRepeatZone> repeat_zones_to_force_inline_;

  /**
   * Contains the compute contexts which #schedule_side_effect_nodes_in_context has handled
   * already.
   */
  Set<const ComputeContext *> handled_side_effect_contexts_;

  /**
   * When error messages are first created, they are only "pending". That is because
   * sometimes an error is produced by a node in a repeat zone before it was inlined. Later when
   * the zone is inlined, the error might not happen anymore in which case the error should be
   * discarded.
   */
  struct PendingError {
    NodeInContext node;
    std::string message;
    NodeWarningType type;
  };
  Vector<PendingError> pending_errors_;

  /**
   * Built-in closures for curve mappings and color ramps are implemented by temporarily building
   * a fake closure that contains the corresponding node. This allows using the already existing
   * code to constant-fold the closure or to flatten it.
   */
  Map<const ColorBand *, const bke::bNodeTreeZone *> color_ramp_closure_zones_;
  Map<const CurveMapping *, const bke::bNodeTreeZone *> curve_mapping_closure_zones_;

 public:
  ShaderNodesInliner(const bNodeTree &src_tree,
                     bNodeTree &dst_tree,
                     InlineShaderNodeTreeParams &params)
      : src_tree_(src_tree),
        dst_tree_(dst_tree),
        params_(params),
        data_type_conversions_(bke::get_implicit_type_conversions())
  {
  }

  bool do_inline()
  {
    src_tree_.ensure_topology_cache();
    if (src_tree_.has_available_link_cycle()) {
      return false;
    }

    const Vector<SocketInContext> final_output_sockets = this->find_final_output_sockets();

    /* Evaluation starts at the final output sockets which will request the evaluation of whether
     * sockets are linked to them. */
    for (const SocketInContext &socket : final_output_sockets) {
      this->schedule_socket(socket);
    }

    this->schedule_side_effect_nodes_in_context(src_tree_, nullptr, nullptr);
    /* Final outputs may be in nested groups, so schedule side effect nodes for these too. */
    for (const SocketInContext &socket : final_output_sockets) {
      this->schedule_side_effect_nodes_in_context(socket->owner_tree(), nullptr, socket.context);
    }

    /* Evaluate until all scheduled sockets have a value. While evaluating a single socket, it may
     * either end up having a value, or request more other sockets that need to be evaluated first.
     *
     * This uses an explicit stack instead of recursion to avoid stack overflows which can easily
     * happen when there are long chains of nodes (or e.g. repeat zones with many iterations). */
    while (!scheduled_sockets_stack_.is_empty()) {
      const SocketInContext socket = scheduled_sockets_stack_.peek();
      const int old_stack_size = scheduled_sockets_stack_.size();

      this->handle_socket(socket);

      if (scheduled_sockets_stack_.size() == old_stack_size) {
        /* No additional dependencies were pushed, so this socket is fully handled and can be
         * popped from the stack. */
        BLI_assert(socket == scheduled_sockets_stack_.peek());
        scheduled_sockets_stack_.pop();
      }
    }

    /* Create actual output nodes. */
    Map<NodeInContext, bNode *> final_output_nodes;
    for (const SocketInContext &socket : final_output_sockets) {
      const NodeInContext src_node = socket.owner_node();
      bNode *copied_node = final_output_nodes.lookup_or_add_cb(src_node, [&]() {
        Map<const bNodeSocket *, bNodeSocket *> socket_map;
        bNode *copied_node = bke::node_copy_with_mapping(&dst_tree_,
                                                         *src_node.node,
                                                         this->node_copy_flag(),
                                                         std::nullopt,
                                                         this->get_next_node_identifier(),
                                                         socket_map);
        copied_node->parent = nullptr;
        return copied_node;
      });
      bNodeSocket *copied_socket = static_cast<bNodeSocket *>(
          BLI_findlink(&copied_node->inputs, socket.socket->index()));
      this->set_input_socket_value(
          src_node, *copied_node, *copied_socket, value_by_socket_.lookup(socket), socket.socket);
    }

    this->restore_zones_in_output_tree();
    this->deduplicate_nodes();
    this->position_nodes_in_output_tree();
    this->flush_pending_errors();
    return true;
  }

  Vector<SocketInContext> find_final_output_sockets()
  {
    Vector<TreeInContext> trees;
    this->find_trees_potentially_containing_shader_outputs_recursive(nullptr, src_tree_, trees);

    auto get_engine_target = [](const bNode *output_node) {
      if (STR_ELEM(output_node->idname,
                   "ShaderNodeOutputMaterial",
                   "ShaderNodeOutputLight",
                   "ShaderNodeOutputWorld"))
      {
        return NodeShaderOutputTarget(output_node->custom1);
      }
      return SHD_OUTPUT_ALL;
    };

    Vector<SocketInContext> output_sockets;
    auto add_output_type = [&](const UString output_type) {
      for (const TreeInContext &tree : trees) {
        const bke::bNodeTreeZones &zones = *tree->zones();
        for (const bNode *node : tree->nodes_by_type(output_type)) {
          if (!ELEM(get_engine_target(node), SHD_OUTPUT_ALL, params_.target_engine_)) {
            continue;
          }
          const bke::bNodeTreeZone *zone = zones.get_zone_by_node(node->identifier);
          if (zone) {
            this->report_error({tree.context, node},
                               TIP_("Output node must not be in zone"),
                               NodeWarningType::Error);
            continue;
          }
          for (const bNodeSocket *socket : node->input_sockets()) {
            output_sockets.append({tree.context, socket});
          }
        }
      }
    };

    /* owner_id can be null for DefaultSurfaceNodeTree. */
    ID_Type tree_type = src_tree_.owner_id ? src_tree_.owner_id->id_type() : ID_MA;

    switch (tree_type) {
      case ID_MA:
        add_output_type("ShaderNodeOutputMaterial"_ustr);
        add_output_type("ShaderNodeOutputLight"_ustr);
        add_output_type("ShaderNodeOutputAOV"_ustr);
        break;
      case ID_WO:
        add_output_type("ShaderNodeOutputWorld"_ustr);
        add_output_type("ShaderNodeOutputAOV"_ustr);
        break;
      case ID_LA:
        add_output_type("ShaderNodeOutputLight"_ustr);
        break;
      case ID_LS:
        add_output_type("ShaderNodeOutputLineStyle"_ustr);
        break;
      default:
        BLI_assert_unreachable();
    }

    return output_sockets;
  }

  void find_trees_potentially_containing_shader_outputs_recursive(const ComputeContext *context,
                                                                  const bNodeTree &tree,
                                                                  Vector<TreeInContext> &r_trees)
  {
    const bke::bNodeTreeZones *zones = tree.zones();
    if (!zones) {
      return;
    }
    if (tree.has_available_link_cycle()) {
      return;
    }
    r_trees.append({context, &tree});
    for (const bNode *group_node : tree.group_nodes()) {
      if (group_node->is_muted()) {
        continue;
      }
      const bNodeTree *group = id_cast<const bNodeTree *>(group_node->id);
      if (!group || ID_MISSING(&group->id)) {
        continue;
      }
      group->ensure_topology_cache();
      const bke::bNodeTreeZone *zone = zones->get_zone_by_node(group_node->identifier);
      if (zone) {
        /* Node groups in zones are ignored. */
        continue;
      }
      const ComputeContext &group_context = compute_context_cache_.for_group_node(
          context, group_node->identifier, &tree);
      this->find_trees_potentially_containing_shader_outputs_recursive(
          &group_context, *group, r_trees);
    }
  }

  void handle_socket(const SocketInContext &socket)
  {
    if (!socket->is_available()) {
      return;
    }
    if (value_by_socket_.contains(socket)) {
      /* The socket already has a value, so there is nothing to do. */
      return;
    }
    if (socket->is_input()) {
      this->handle_input_socket(socket);
    }
    else {
      this->handle_output_socket(socket);
    }
  }

  bool should_use_link(const bNodeLink &link) const
  {
    return link.is_used() && (link.flag & NODE_LINK_VALID) &&
           !this->socket_is_ignored(*link.fromsock);
  }

  void handle_input_socket(const SocketInContext &socket)
  {
    if (socket->is_multi_input()) {
      this->handle_multi_input_socket(socket);
      return;
    }

    const bNodeLink *used_link = nullptr;
    for (const bNodeLink *link : socket->directly_linked_links()) {
      if (!this->should_use_link(*link) || link->fromnode == nullptr ||
          link->fromnode->is_undefined())
      {
        continue;
      }
      used_link = link;
    }
    if (!used_link) {
      /* If there is no link on the input, use the value of the socket directly. */
      if (this->input_socket_may_have_dangling_value(socket)) {
        this->store_socket_value(socket, {DanglingValue{}});
      }
      else {
        this->store_socket_value(socket, {InputSocketValue{socket.socket}});
      }
      return;
    }

    const ComputeContext *from_context = this->get_link_source_context(*used_link, socket);
    const SocketInContext origin_socket = {from_context, used_link->fromsock};
    if (const auto *value = value_by_socket_.lookup_ptr(origin_socket)) {
      if (std::holds_alternative<DanglingValue>(value->value)) {
        if (this->input_socket_may_have_dangling_value(socket)) {
          this->store_socket_value(socket, {DanglingValue{}});
        }
        else {
          /* If the input value is dangling, use the value of the socket itself. */
          this->store_socket_value(socket, {InputSocketValue{socket.socket}});
        }
        return;
      }
      /* If the socket linked to the input has a value already, copy that value to the current
       * socket, potentially with an implicit conversion. */
      this->store_socket_value(socket,
                               this->handle_implicit_conversion(*value,
                                                                *used_link->fromsock->typeinfo,
                                                                *used_link->tosock->typeinfo));
      return;
    }
    /* If the origin socket does not have a value yet, only schedule it for evaluation for now. */
    this->schedule_socket(origin_socket);
  }

  void handle_multi_input_socket(const SocketInContext &socket)
  {
    bool all_links_ready = true;
    Vector<SocketValue, 0> values;
    for (const bNodeLink *link : socket->directly_linked_links()) {
      if (!this->should_use_link(*link)) {
        continue;
      }
      const ComputeContext *from_context = this->get_link_source_context(*link, socket);
      const SocketInContext origin_socket = {from_context, link->fromsock};
      const SocketValue *value = value_by_socket_.lookup_ptr(origin_socket);
      if (!value) {
        this->schedule_socket(origin_socket);
        all_links_ready = false;
        continue;
      }
      values.append(*value);
    }
    if (!all_links_ready) {
      return;
    }
    this->store_socket_value(socket, {MultiInputValue{std::move(values)}});
  }

  /**
   * Generally, input values of a node should never be dangling because otherwise the node can't be
   * evaluated. However, if a node is never evaluated anyway, then its inputs can be dangling. This
   * allows the dangling-state to be properly forwarded through the node.
   */
  bool input_socket_may_have_dangling_value(const SocketInContext &socket)
  {
    BLI_assert(socket->is_input());
    const NodeInContext node = socket.owner_node();
    return node->is_reroute() || node->is_muted();
  }

  const ComputeContext *get_link_source_context(const bNodeLink &link,
                                                const SocketInContext &to_socket)
  {
    const bNodeTree &tree = to_socket->owner_tree();
    const bke::bNodeTreeZones *zones = tree.zones();
    if (!zones) {
      return nullptr;
    }
    const bke::bNodeTreeZone *to_zone = zones->get_zone_by_socket(*to_socket);
    const bke::bNodeTreeZone *from_zone = zones->get_zone_by_socket(*link.fromsock);
    const ComputeContext *context = to_socket.context;
    for (const bke::bNodeTreeZone *zone = to_zone; zone != from_zone; zone = zone->parent_zone) {
      context = parent_zone_contexts_.lookup(context);
    }
    return context;
  }

  void handle_output_socket(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    if (node->is_reroute()) {
      this->handle_output_socket__reroute(socket);
      return;
    }
    if (node->is_muted()) {
      if (!this->handle_output_socket__internal_links(socket)) {
        /* The output socket does not have a corresponding input, so the value is ignored. */
        this->store_socket_value_dangling(socket);
      }
      return;
    }
    if (node->is_group()) {
      this->handle_output_socket__group(socket);
      return;
    }
    if (node->is_group_input()) {
      this->handle_output_socket__group_input(socket);
      return;
    }
    if (node->is_type("GeometryNodeRepeatOutput"_ustr)) {
      if (this->should_preserve_repeat_zone_node(node.context, *node)) {
        this->handle_output_socket__preserved_repeat_output(socket);
        return;
      }
      this->handle_output_socket__repeat_output(socket);
      return;
    }
    if (node->is_type("GeometryNodeRepeatInput"_ustr)) {
      const auto *context = dynamic_cast<const bke::RepeatZoneComputeContext *>(socket.context);
      if (!context) {
        /* This socket is expected to be in the repeat zone, so it should have a context. */
        this->store_socket_value_fallback(socket);
        return;
      }
      if (context->iteration() == preserved_repeat_zone_iteration) {
        this->handle_output_socket__preserved_repeat_input(socket);
        return;
      }
      this->handle_output_socket__repeat_input(socket);
      return;
    }
    if (node->is_type("NodeClosureOutput"_ustr)) {
      this->handle_output_socket__closure_output(socket);
      return;
    }
    if (node->is_type("NodeClosureInput"_ustr)) {
      this->handle_output_socket__closure_input(socket);
      return;
    }
    if (node->is_type("NodeEvaluateClosure"_ustr)) {
      this->handle_output_socket__evaluate_closure(socket);
      return;
    }
    if (node->is_type("NodeCombineBundle"_ustr)) {
      this->handle_output_socket__combine_bundle(socket);
      return;
    }
    if (node->is_type("NodeSeparateBundle"_ustr)) {
      this->handle_output_socket__separate_bundle(socket);
      return;
    }
    if (node->is_type("GeometryNodeMenuSwitch"_ustr)) {
      this->handle_output_socket__menu_switch(socket);
      return;
    }
    if (node->is_type("GeometryNodeIndexSwitch"_ustr)) {
      this->handle_output_socket__index_switch(socket);
      return;
    }
    if (node->is_type("GeometryNodeSwitch"_ustr)) {
      this->handle_output_socket__switch(socket);
      return;
    }
    if (node->is_type("FunctionNodeInputMenu"_ustr)) {
      this->handle_output_socket__input_menu(socket);
      return;
    }
    if (node->is_type("NodeJoinBundle"_ustr)) {
      this->handle_output_socket__join_bundle(socket);
      return;
    }
    if (node->is_type("NodeImplicitConversion"_ustr)) {
      this->handle_output_socket__implicit_conversion(socket);
      return;
    }
    if (node->is_type("GeometryNodeWarning"_ustr)) {
      this->handle_output_socket__warning(socket);
      return;
    }
    if (node->is_type("NodeEnableOutput"_ustr)) {
      this->handle_output_socket__enable_output(socket);
      return;
    }
    this->handle_output_socket__eval(socket);
  }

  void handle_output_socket__reroute(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const SocketInContext input_socket = node.input_socket(0);
    this->forward_value_or_schedule(socket, input_socket);
  }

  /* Returns whether the socket was handled. */
  [[nodiscard]] bool handle_output_socket__internal_links(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    for (const bNodeInternalLink &internal_link : node->internal_links()) {
      if (internal_link.out == socket.socket) {
        const SocketInContext src_socket = {socket.context, internal_link.in};
        if (src_socket->is_multi_input()) {
          const bNodeLink *src_link = nullptr;
          for (const bNodeLink *link : src_socket->directly_linked_links()) {
            if (this->should_use_link(*link)) {
              src_link = link;
              break;
            }
          }
          if (!src_link) {
            return false;
          }
          const ComputeContext *from_context = this->get_link_source_context(*src_link,
                                                                             src_socket);
          const SocketInContext origin_socket = {from_context, src_link->fromsock};
          this->forward_value_or_schedule(socket, origin_socket);
          return true;
        }
        if (const SocketValue *value = value_by_socket_.lookup_ptr(src_socket)) {
          /* Pass the value of the internally linked input socket, with an implicit conversion if
           * necessary. */
          this->store_socket_value(socket,
                                   this->handle_implicit_conversion(*value,
                                                                    *internal_link.in->typeinfo,
                                                                    *internal_link.out->typeinfo));
          return true;
        }
        this->schedule_socket(src_socket);
        return true;
      }
    }
    return false;
  }

  void handle_output_socket__group(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const bNodeTree *group = reinterpret_cast<const bNodeTree *>(node->id);
    if (!group || ID_MISSING(&group->id)) {
      this->store_socket_value_fallback(socket);
      return;
    }
    if (socket.context && socket.context->parents_num() >= U.nodes_stack_limit) {
      this->store_socket_value_fallback(socket);
      this->report_error(node,
                         TIP_("Nodes stack limit reached (too many levels of nested nodes)"),
                         NodeWarningType::Error);
      return;
    }
    group->ensure_interface_cache();
    group->ensure_topology_cache();
    const bNode *group_output_node = group->group_output_node();
    if (!group_output_node) {
      this->store_socket_value_fallback(socket);
      return;
    }
    /* Get the value of an output of a group node by evaluating the corresponding output of the
     * node group. Since this socket is in a different tree, the compute context is different. */
    const ComputeContext &group_compute_context = compute_context_cache_.for_group_node(
        socket.context, node->identifier, &node->owner_tree());
    const SocketInContext group_output_socket_ctx = {
        &group_compute_context, &group_output_node->input_socket(socket->index())};
    this->schedule_side_effect_nodes_in_context(*group, nullptr, &group_compute_context);
    this->forward_value_or_schedule(socket, group_output_socket_ctx);
  }

  void handle_output_socket__group_input(const SocketInContext &socket)
  {
    if (const auto *group_node_compute_context =
            dynamic_cast<const bke::GroupNodeComputeContext *>(socket.context))
    {
      /* Get the value of a group input from the corresponding input socket of the parent group
       * node. */
      const ComputeContext *parent_compute_context = group_node_compute_context->parent();
      const bNode *group_node = group_node_compute_context->node();
      BLI_assert(group_node);
      const bNodeSocket &group_node_input = group_node->input_socket(socket->index());
      const SocketInContext group_input_socket_ctx = {parent_compute_context, &group_node_input};
      this->forward_value_or_schedule(socket, group_input_socket_ctx);
      return;
    }
    this->store_socket_value_fallback(socket);
  }

  /**
   * Returns whether the given repeat zone should be preserved, which is an important optimization
   * for render engines that support it (currently only EEVEE).
   *
   * \note A repeat zone may first be preserved and can later change to be inlined anyway if it
   * failed. Also see #repeat_zones_to_force_inline_.
   */
  bool should_preserve_repeat_zone_node(const ComputeContext *outer_ctx,
                                        const bNode &repeat_zone_node) const
  {
    BLI_assert(repeat_zone_node.is_type("GeometryNodeRepeatOutput"_ustr) ||
               repeat_zone_node.is_type("GeometryNodeRepeatInput"_ustr));
    if (!params_.allow_preserving_repeat_zones) {
      return false;
    }
    const bNodeTree &tree = repeat_zone_node.owner_tree();
    const bke::bNodeTreeZones *zones = tree.zones();
    if (!zones) {
      return false;
    }
    const bke::bNodeTreeZone *zone = zones->get_zone_by_node(repeat_zone_node.identifier);
    if (!zone) {
      return false;
    }
    const bNode *repeat_zone_input_node = zone->input_node();
    const bNode *repeat_zone_output_node = zone->output_node();
    if (!repeat_zone_input_node || !repeat_zone_output_node) {
      return false;
    }
    if (repeat_zones_to_force_inline_.contains({outer_ctx, *zone->output_node_id})) {
      return false;
    }
    const auto &storage = *static_cast<const NodeGeometryRepeatOutput *>(
        repeat_zone_output_node->storage);
    for (const int i : IndexRange(storage.items_num)) {
      const NodeRepeatItem &item = storage.items[i];
      if (!ELEM(item.socket_type, SOCK_INT, SOCK_FLOAT, SOCK_BOOLEAN, SOCK_RGBA, SOCK_VECTOR)) {
        /* Repeat zones with more special types have to be inlined. */
        return false;
      }
    }
    return true;
  }

  bool is_inliner_evaluation_node(const bNode &node) const
  {
    const UString idname = node.typeinfo->idname;
    return ELEM(idname,
                "FunctionNodeFindInString"_ustr,
                "FunctionNodeFormatString"_ustr,
                "FunctionNodeInputSpecialCharacters"_ustr,
                "FunctionNodeInputString"_ustr,
                "FunctionNodeMatchString"_ustr,
                "FunctionNodeReplaceString"_ustr,
                "FunctionNodeReverseString"_ustr,
                "FunctionNodeSetStringCase"_ustr,
                "FunctionNodeSliceString"_ustr,
                "FunctionNodeStringLength"_ustr,
                "FunctionNodeStringToValue"_ustr,
                "FunctionNodeTrimString"_ustr,
                "FunctionNodeValueToString"_ustr);
  }

  void handle_output_socket__repeat_output(const SocketInContext &socket)
  {
    const bNode &repeat_output_node = socket->owner_node();
    const bNodeTree &tree = socket->owner_tree();

    const bke::bNodeTreeZones *zones = tree.zones();
    if (!zones) {
      this->store_socket_value_fallback(socket);
      return;
    }
    const bke::bNodeTreeZone *zone = zones->get_zone_by_node(repeat_output_node.identifier);
    if (!zone) {
      this->store_socket_value_fallback(socket);
      return;
    }
    const NodeInContext repeat_input_node = {socket.context, zone->input_node()};
    const SocketInContext iterations_input = repeat_input_node.input_socket(0);
    const SocketValue *iterations_socket_value = value_by_socket_.lookup_ptr(iterations_input);
    if (!iterations_socket_value) {
      /* The number of iterations is not known yet, so only schedule that socket for now. */
      this->schedule_socket(iterations_input);
      return;
    }
    const std::optional<PrimitiveSocketValue> iterations_value_opt =
        iterations_socket_value->to_primitive(*iterations_input->typeinfo);
    if (!iterations_value_opt) {
      this->report_required_constant_input_or_backtrack(
          repeat_input_node, TIP_("Iterations input has to be a constant value"));
    }
    const int iterations = iterations_value_opt.has_value() ?
                               std::get<int>(iterations_value_opt->value) :
                               0;
    if (iterations <= 0) {
      /* If the number of iterations is zero, the values are copied directly from the repeat input
       * node. */
      const SocketInContext origin_socket = repeat_input_node.input_socket(1 + socket->index());
      this->forward_value_or_schedule(socket, origin_socket);
      return;
    }
    /* Otherwise, the value is copied from the output of the last iteration. */
    const ComputeContext &last_iteration_context = compute_context_cache_.for_repeat_zone(
        socket.context, repeat_output_node, iterations - 1);
    parent_zone_contexts_.add(&last_iteration_context, socket.context);
    this->schedule_side_effect_nodes_in_context(tree, zone, &last_iteration_context);
    const SocketInContext origin_socket = {&last_iteration_context,
                                           &repeat_output_node.input_socket(socket->index())};
    this->forward_value_or_schedule(socket, origin_socket);
  }

  void handle_output_socket__preserved_repeat_output(const SocketInContext &socket)
  {
    const bNodeTree &tree = socket->owner_tree();
    const NodeInContext repeat_output_node = socket.owner_node();
    const bke::bNodeTreeZones &zones = *tree.zones();
    const bke::bNodeTreeZone &zone = *zones.get_zone_by_node(repeat_output_node->identifier);
    const bNode &repeat_input_node = *zone.input_node();

    const ComputeContext *out_context = socket.context;
    const ComputeContext &in_context = compute_context_cache_.for_repeat_zone(
        socket.context, repeat_output_node->identifier, preserved_repeat_zone_iteration);
    parent_zone_contexts_.add(&in_context, out_context);

    /* Scheduling side effect nodes last will make sure that they are evaluated before other nodes
     * in the repeat zone. This is important for back-tracking the decision to preserve the repeat
     * zone in case e.g. the warning node is used. Otherwise, the side effect nodes may only be
     * evaluated when the repeat zone is completely done, at which point it is too late to
     * back-track. */
    BLI_SCOPED_DEFER(
        [&]() { this->schedule_side_effect_nodes_in_context(tree, &zone, &in_context); });

    const EnsureInputsResult ensured_inputs = this->ensure_node_inputs(
        {&in_context, &socket->owner_node()});
    if (ensured_inputs.has_missing_inputs) {
      /* The node can only be evaluated if all inputs values are known. */
      return;
    }
    const NodeInContext node = socket.owner_node();
    bNode &copied_node = this->handle_output_socket__eval_copy_node(
        *node, &in_context, out_context);
    PreservedZone &preserved_zone = copied_zone_by_zone_output_node_.lookup_or_add_default(
        repeat_output_node);
    preserved_zone.output_node = &copied_node;
    /* Ensure that the repeat input node is created as well. */
    this->schedule_socket({&in_context, &repeat_input_node.output_socket(0)});
  }

  void handle_output_socket__preserved_repeat_input(const SocketInContext &socket)
  {
    const ComputeContext &out_context = *socket.context;
    const ComputeContext *in_context = out_context.parent();
    BLI_assert(dynamic_cast<const bke::RepeatZoneComputeContext &>(out_context).iteration() ==
               preserved_repeat_zone_iteration);

    const EnsureInputsResult ensured_inputs = this->ensure_node_inputs(
        {in_context, &socket->owner_node()});
    if (ensured_inputs.has_missing_inputs) {
      /* The node can only be evaluated if all inputs values are known. */
      return;
    }
    const bNodeTree &tree = socket->owner_tree();
    const NodeInContext node = socket.owner_node();
    bNode &copied_node = this->handle_output_socket__eval_copy_node(
        *node, in_context, &out_context);
    const auto &storage = *static_cast<const NodeGeometryRepeatInput *>(node->storage);
    const NodeInContext repeat_output_node{in_context, tree.node_by_id(storage.output_node_id)};
    PreservedZone &preserved_zone = copied_zone_by_zone_output_node_.lookup_or_add_default(
        repeat_output_node);
    preserved_zone.input_node = &copied_node;
  }

  void handle_output_socket__repeat_input(const SocketInContext &socket)
  {
    const bNodeTree &tree = socket->owner_tree();
    const bNode &repeat_input_node = socket->owner_node();
    const auto *repeat_zone_context = dynamic_cast<const bke::RepeatZoneComputeContext *>(
        socket.context);
    if (!repeat_zone_context) {
      this->store_socket_value_fallback(socket);
      return;
    }
    /* The index of the current iteration comes from the context. */
    const int iteration = repeat_zone_context->iteration();

    if (socket->index() == 0) {
      /* The first output is the current iteration index. */
      this->store_socket_value_primitive(socket, iteration);
      return;
    }

    if (iteration == 0) {
      /* In the first iteration, the values are copied from the corresponding input socket. */
      const SocketInContext origin_socket = {repeat_zone_context->parent(),
                                             &repeat_input_node.input_socket(socket->index())};
      this->forward_value_or_schedule(socket, origin_socket);
      return;
    }
    /* For later iterations, the values are copied from the corresponding output of the previous
     * iteration. */
    const bke::bNodeTreeZones &zones = *tree.zones();
    const bke::bNodeTreeZone &zone = *zones.get_zone_by_node(repeat_input_node.identifier);
    const bNode &repeat_output_node = *repeat_input_node.owner_tree().node_by_id(
        repeat_zone_context->output_node_id());
    const int previous_iteration = iteration - 1;
    const ComputeContext &previous_iteration_context = compute_context_cache_.for_repeat_zone(
        repeat_zone_context->parent(), repeat_output_node, previous_iteration);
    parent_zone_contexts_.add(&previous_iteration_context, repeat_zone_context->parent());
    this->schedule_side_effect_nodes_in_context(tree, &zone, &previous_iteration_context);
    const SocketInContext origin_socket = {&previous_iteration_context,
                                           &repeat_output_node.input_socket(socket->index() - 1)};
    this->forward_value_or_schedule(socket, origin_socket);
  }

  void handle_output_socket__closure_output(const SocketInContext &socket)
  {
    const bNode &node = socket->owner_node();
    const bke::bNodeTreeZones *zones = node.owner_tree().zones();
    if (!zones) {
      this->store_socket_value_fallback(socket);
      return;
    }
    const bke::bNodeTreeZone *zone = zones->get_zone_by_node(node.identifier);
    if (!zone) {
      this->store_socket_value_fallback(socket);
      return;
    }
    /* Just store a reference to the closure. */
    this->store_socket_value(socket, {ClosureValue{ClosureZoneValue{zone, socket.context}}});
  }

  void handle_output_socket__evaluate_closure(const SocketInContext &socket)
  {
    const NodeInContext evaluate_closure_node = socket.owner_node();
    const SocketInContext closure_input_socket = evaluate_closure_node.input_socket(0);
    const SocketValue *closure_input_value = value_by_socket_.lookup_ptr(closure_input_socket);
    if (!closure_input_value) {
      /* The closure to evaluate is not known yet, so schedule the closure input before it can be
       * evaluated. */
      this->schedule_socket(closure_input_socket);
      return;
    }
    const std::optional<ClosureValue> closure_value = closure_input_value->to_closure();
    if (!closure_value.has_value()) {
      /* If the closure is null, the node behaves as if it is muted. */
      if (!this->handle_output_socket__internal_links(socket)) {
        this->store_socket_value_fallback(socket);
      }
      return;
    }
    if (socket.context && socket.context->parents_num() >= U.nodes_stack_limit) {
      this->store_socket_value_fallback(socket);
      this->report_error(evaluate_closure_node,
                         TIP_("Nodes stack limit reached (too many levels of nested nodes)"),
                         NodeWarningType::Error);
      return;
    }

    std::visit(
        [&]<typename T>(const T &closure) {
          if constexpr (std::is_same_v<T, ClosureZoneValue>) {
            this->handle_output_socket__evaluate_closure__closure_zone(socket, closure);
          }
          else if constexpr (std::is_same_v<T, ColorRampClosureValue>) {
            const bke::bNodeTreeZone &zone = this->get_color_ramp_closure_zone(
                *closure.color_ramp);
            this->handle_output_socket__evaluate_closure__closure_zone(
                socket, ClosureZoneValue{&zone, nullptr});
          }
          else if constexpr (std::is_same_v<T, CurveMappingClosureValue>) {
            const bke::bNodeTreeZone &zone = this->get_curve_mapping_closure_zone(
                *closure.curve_mapping, closure.type);
            this->handle_output_socket__evaluate_closure__closure_zone(
                socket, ClosureZoneValue{&zone, nullptr});
          }
          else {
            BLI_assert_unreachable_static_t(T);
          }
        },
        closure_value->value);
  }

  void handle_output_socket__evaluate_closure__closure_zone(const SocketInContext &socket,
                                                            const ClosureZoneValue &closure)
  {
    const NodeInContext evaluate_closure_node = socket.owner_node();
    const auto *evaluate_closure_storage = static_cast<const NodeEvaluateClosure *>(
        evaluate_closure_node->storage);
    const bNode &closure_output_node = *closure.zone->output_node();
    const auto &closure_storage = *static_cast<const NodeClosureOutput *>(
        closure_output_node.storage);
    const StringRef key = evaluate_closure_storage->output_items.items[socket->index()].name;

    const bNodeTree &closure_tree = closure_output_node.owner_tree();
    const ClosureSourceLocation closure_source_location{
        &closure_tree,
        closure_output_node.identifier,
        closure.closure_creation_context ? closure.closure_creation_context->hash() :
                                           ComputeContextHash{},
        closure.closure_creation_context};
    const bke::EvaluateClosureComputeContext &closure_eval_context =
        compute_context_cache_.for_evaluate_closure(socket.context,
                                                    evaluate_closure_node->identifier,
                                                    &socket->owner_tree(),
                                                    closure_source_location);
    parent_zone_contexts_.add(&closure_eval_context, closure.closure_creation_context);
    this->schedule_side_effect_nodes_in_context(closure_tree, closure.zone, &closure_eval_context);

    for (const int i : IndexRange(closure_storage.output_items.items_num)) {
      const NodeClosureOutputItem &item = closure_storage.output_items.items[i];
      if (key != item.name) {
        continue;
      }
      /* Get the value of the output by evaluating the corresponding output in the closure zone. */
      const SocketInContext origin_socket = {&closure_eval_context,
                                             &closure_output_node.input_socket(i)};
      this->forward_value_or_schedule(socket, origin_socket);
      return;
    }
    this->store_socket_value_fallback(socket);
  }

  const bke::bNodeTreeZone &get_color_ramp_closure_zone(const ColorBand &color_ramp)
  {
    return *color_ramp_closure_zones_.lookup_or_add_cb(&color_ramp, [&]() {
      const BuiltinClosureTree closure_tree = build_color_ramp_closure_tree(color_ramp,
                                                                            NTREE_SHADER);
      scope_.add_destruct_call([tree = closure_tree.tree]() { BKE_id_free(nullptr, &tree->id); });
      return closure_tree.zone;
    });
  }

  const bke::bNodeTreeZone &get_curve_mapping_closure_zone(const CurveMapping &curve_mapping,
                                                           const ClosureSocketValueType type)
  {
    return *curve_mapping_closure_zones_.lookup_or_add_cb(&curve_mapping, [&]() {
      const BuiltinClosureTree closure_tree = build_curve_mapping_closure_tree(
          curve_mapping, type, NTREE_SHADER);
      scope_.add_destruct_call([tree = closure_tree.tree]() { BKE_id_free(nullptr, &tree->id); });
      return closure_tree.zone;
    });
  }

  void handle_output_socket__closure_input(const SocketInContext &socket)
  {
    const bNode &closure_input_node = socket->owner_node();
    const auto *closure_eval_context = dynamic_cast<const bke::EvaluateClosureComputeContext *>(
        socket.context);
    if (!closure_eval_context) {
      this->store_socket_value_fallback(socket);
      return;
    }
    const bNode &closure_output_node = *closure_input_node.owner_tree().node_by_id(
        closure_eval_context->closure_source_location()->closure_output_node_id);
    const NodeInContext closure_eval_node = {closure_eval_context->parent(),
                                             closure_eval_context->node()};

    const auto &closure_storage = *static_cast<const NodeClosureOutput *>(
        closure_output_node.storage);
    const auto &eval_closure_storage = *static_cast<const NodeEvaluateClosure *>(
        closure_eval_node->storage);

    const StringRef key = closure_storage.input_items.items[socket->index()].name;
    for (const int i : IndexRange(eval_closure_storage.input_items.items_num)) {
      const NodeEvaluateClosureInputItem &item = eval_closure_storage.input_items.items[i];
      if (key != item.name) {
        continue;
      }
      /* The input of a closure zone gets its value from the corresponding input of the Evaluate
       * Closure node that evaluates it. */
      const SocketInContext origin_socket = closure_eval_node.input_socket(i + 1);
      this->forward_value_or_schedule(socket, origin_socket);
      return;
    }
    this->store_socket_value_fallback(socket);
  }

  void handle_output_socket__combine_bundle(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeCombineBundle *>(node->storage);

    bool all_inputs_available = true;
    for (const bNodeSocket *input_socket : node->input_sockets()) {
      const SocketInContext input_socket_ctx = {socket.context, input_socket};
      if (!value_by_socket_.lookup_ptr(input_socket_ctx)) {
        this->schedule_socket(input_socket_ctx);
        all_inputs_available = false;
      }
    }
    if (!all_inputs_available) {
      /* Can't create the bundle yet. Wait until all inputs are available. */
      return;
    }
    /* Build the actual bundle socket value from the input values. */
    auto bundle_value = std::make_shared<BundleSocketValue>();
    for (const int i : IndexRange(storage.items_num)) {
      const SocketInContext input_socket = node.input_socket(i);
      const NodeCombineBundleItem &item = storage.items[i];
      const StringRef key = item.name;
      const auto &socket_value = value_by_socket_.lookup(input_socket);
      bundle_value->items.append({key, socket_value, input_socket->typeinfo});
    }
    this->store_socket_value(socket, {bundle_value});
  }

  void handle_output_socket__separate_bundle(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeSeparateBundle *>(node->storage);

    const SocketInContext input_socket = node.input_socket(0);
    const SocketValue *socket_value = value_by_socket_.lookup_ptr(input_socket);
    if (!socket_value) {
      /* The input bundle is not known yet, so schedule it for now. */
      this->schedule_socket(input_socket);
      return;
    }
    const auto *bundle_value_ptr = std::get_if<BundleSocketValuePtr>(&socket_value->value);
    if (!bundle_value_ptr) {
      /* The bundle is empty. Use the fallback value. */
      this->store_socket_value_fallback(socket);
      return;
    }
    const BundleSocketValue &bundle_value = **bundle_value_ptr;

    const StringRef key = storage.items[socket->index()].name;
    for (const BundleSocketValue::Item &item : bundle_value.items) {
      if (key != item.key) {
        continue;
      }
      /* Extract the value from the bundle. */
      const SocketValue converted_value = this->handle_implicit_conversion(
          item.value, *item.socket_type, *socket->typeinfo);
      this->store_socket_value(socket, converted_value);
      return;
    }
    /* The bundle does not contain the requested key, so use the fallback value. */
    this->store_socket_value_fallback(socket);
  }

  void handle_output_socket__join_bundle(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const SocketInContext input_socket = node.input_socket(0);
    const SocketValue *socket_value = value_by_socket_.lookup_ptr(input_socket);
    if (!socket_value) {
      /* The input bundles are not known yet, so schedule them for now. */
      this->schedule_socket(input_socket);
      return;
    }
    const auto &multi_input_value = *std::get_if<MultiInputValue>(&socket_value->value);
    if (multi_input_value.values.is_empty()) {
      /* The input is empty, so use the fallback value. */
      this->store_socket_value_fallback(socket);
      return;
    }

    Set<StringRef> existing_keys;
    auto joined_bundle = std::make_shared<BundleSocketValue>();
    for (const SocketValue &value : multi_input_value.values) {
      const auto *bundle_value = std::get_if<BundleSocketValuePtr>(&value.value);
      if (!bundle_value || !*bundle_value) {
        /* Ignore invalid values. */
        continue;
      }
      for (const BundleSocketValue::Item &item : (*bundle_value)->items) {
        if (existing_keys.add(item.key)) {
          joined_bundle->items.append(item);
        }
      }
    }
    this->store_socket_value(socket, {BundleSocketValuePtr{joined_bundle}});
  }

  void handle_output_socket__menu_switch(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeMenuSwitch *>(node->storage);

    const SocketInContext menu_input = node.input_socket(0);
    const SocketValue *menu_socket_value = value_by_socket_.lookup_ptr(menu_input);
    if (!menu_socket_value) {
      /* The menu value is not known yet, so schedule it for now. */
      this->schedule_socket(menu_input);
      return;
    }

    const std::optional<PrimitiveSocketValue> menu_value_opt = menu_socket_value->to_primitive(
        *menu_input->typeinfo);
    if (!menu_value_opt) {
      /* This limitation may be lifted in the future. Menu Switch nodes could be supported natively
       * by render engines or we convert them to a bunch of mix nodes. */
      this->store_socket_value_fallback(socket);
      this->report_required_constant_input_or_backtrack(
          node, TIP_("Menu value has to be a constant value"));
      return;
    }
    const MenuValue menu_value = std::get<MenuValue>(menu_value_opt->value);
    /* Find the selected item index. */
    std::optional<int> selected_index;
    for (const int item_i : IndexRange(storage.enum_definition.items_num)) {
      const NodeEnumItem &item = storage.enum_definition.items_array[item_i];
      if (MenuValue(item.identifier) == menu_value) {
        selected_index = item_i;
        break;
      }
    }
    if (!selected_index.has_value()) {
      /* The input value does not exist in the menu. */
      this->store_socket_value_fallback(socket);
      return;
    }
    if (socket->index() == 0) {
      /* Handle forwarding the selected value. */
      this->forward_value_or_schedule(socket, node.input_socket(*selected_index + 1));
      return;
    }
    /* Set the value of the mask output. */
    const bool is_selected = selected_index == socket->index() - 1;
    this->store_socket_value_primitive(socket, is_selected);
  }

  struct MixNodeInfo {
    bNode *node = nullptr;
    bNodeSocket *factor_in = nullptr;
    bNodeSocket *a_in = nullptr;
    bNodeSocket *b_in = nullptr;
    bNodeSocket *result_out = nullptr;
  };

  MixNodeInfo create_mix_node(const eNodeSocketDatatype socket_type)
  {
    MixNodeInfo mix;
    switch (socket_type) {
      case SOCK_FLOAT:
      case SOCK_VECTOR:
      case SOCK_RGBA: {
        /* The ShaderNodeMix node uses different socket identifiers based on the data type, so find
         * the correct socket based on the name instead. */
        auto find_socket_by_name =
            [](bNode &node, const eNodeSocketInOut in_out, const StringRef name) -> bNodeSocket * {
          for (bNodeSocket &socket : in_out == SOCK_IN ? node.inputs : node.outputs) {
            if (socket.is_available()) {
              if (socket.name == name) {
                return &socket;
              }
            }
          }
          BLI_assert_unreachable();
          return nullptr;
        };

        mix.node = this->add_node("ShaderNodeMix"_ustr);
        auto &mix_storage = *static_cast<NodeShaderMix *>(mix.node->storage);
        mix_storage.data_type = socket_type;
        mix_storage.clamp_result = false;
        /* Use clamping of the mix node to avoid the need for a separate clamp node. */
        mix_storage.clamp_factor = true;
        /* This makes the right sockets for the given data type available. */
        mix.node->typeinfo->updatefunc(&dst_tree_, mix.node);
        mix.factor_in = find_socket_by_name(*mix.node, SOCK_IN, "Factor");
        mix.a_in = find_socket_by_name(*mix.node, SOCK_IN, "A");
        mix.b_in = find_socket_by_name(*mix.node, SOCK_IN, "B");
        mix.result_out = find_socket_by_name(*mix.node, SOCK_OUT, "Result");
        break;
      }
      case SOCK_SHADER: {
        mix.node = this->add_node("ShaderNodeMixShader"_ustr);
        mix.factor_in = mix.node->inputs.first();
        mix.a_in = mix.factor_in->next;
        mix.b_in = mix.a_in->next;
        mix.result_out = mix.node->outputs.first();
        break;
      }
      default: {
        BLI_assert_unreachable();
      }
    }
    return mix;
  }

  /**
   * Returns the socket type that's used internally to emulate switch nodes. Not all types are
   * natively supported by render engines.
   */
  std::optional<eNodeSocketDatatype> get_internal_mix_socket_type(
      const eNodeSocketDatatype socket_type) const
  {
    switch (socket_type) {
      case SOCK_FLOAT:
      case SOCK_INT:
      case SOCK_BOOLEAN:
        return SOCK_FLOAT;
      case SOCK_VECTOR:
        return SOCK_VECTOR;
      case SOCK_RGBA:
        return SOCK_RGBA;
      case SOCK_SHADER:
        return SOCK_SHADER;
      default:
        return std::nullopt;
    }
  }

  void handle_output_socket__index_switch(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeIndexSwitch *>(node->storage);

    if (storage.items_num == 0) {
      this->store_socket_value_fallback(socket);
      return;
    }

    const SocketInContext index_input = node.input_socket(0);
    const SocketValue *index_input_value = value_by_socket_.lookup_ptr(index_input);
    if (!index_input_value) {
      /* The index is not known yet, so schedule it for now. */
      this->schedule_socket(index_input);
      return;
    }

    if (const std::optional<PrimitiveSocketValue> primitive_index_value_opt =
            index_input_value->to_primitive(*index_input->typeinfo))
    {
      const int index = std::get<int>(primitive_index_value_opt->value);
      if (index < 0 || index >= storage.items_num) {
        this->store_socket_value_fallback(socket);
        this->report_error(node,
                           fmt::format("{}: {}", TIP_("Index out of range"), index),
                           NodeWarningType::Error);
        return;
      }
      this->forward_value_or_schedule(socket, node.input_socket(index + 1));
      return;
    }

    /* If the index is not a constant value, we imitate the index switch node using a chain of
     * mix nodes. This allows renderers using the Index Switch node with rendering backends which
     * don't support it natively. */
    const std::optional<eNodeSocketDatatype> internal_mix_type =
        this->get_internal_mix_socket_type(storage.data_type);
    if (!internal_mix_type) {
      this->report_required_constant_input_or_backtrack(
          node, TIP_("Index must be a constant value for this data type"));
      this->store_socket_value_fallback(socket);
      return;
    }

    const EnsureInputsResult ensured_inputs = this->ensure_node_inputs(node);
    if (ensured_inputs.has_missing_inputs) {
      /* Wait until all inputs values are available. */
      return;
    }

    /* Use a truncate node to turn the input value into an int. */
    bNode &truncate_math_node = *this->add_node("ShaderNodeMath"_ustr);
    truncate_math_node.custom1 = NODE_MATH_TRUNC;
    truncate_math_node.typeinfo->updatefunc(&dst_tree_, &truncate_math_node);
    bNodeSocket &truncate_input = *truncate_math_node.inputs.first();
    bNodeSocket &truncate_output = *truncate_math_node.outputs.first();
    this->set_input_socket_value(node, truncate_math_node, truncate_input, *index_input_value);

    bNode *prev_mix = nullptr;
    bNodeSocket *prev_mix_result = nullptr;
    for (const int i : IndexRange(storage.items_num + 1)) {
      /* Use a math node to turn the index into a factor for the mix node. */
      const int index_to_factor_offset = 1 - i;

      bNode *factor_node = nullptr;
      bNodeSocket *factor_out = nullptr;
      if (index_to_factor_offset == 0) {
        /* No need to add an extra math node here that just computes +0. */
        factor_node = &truncate_math_node;
        factor_out = &truncate_output;
      }
      else {
        bNode &add_math_node = *this->add_node("ShaderNodeMath"_ustr);
        add_math_node.custom1 = NODE_MATH_ADD;
        add_math_node.typeinfo->updatefunc(&dst_tree_, &add_math_node);
        bNodeSocket &add_in_1 = *add_math_node.inputs.first();
        bNodeSocket &add_in_2 = *add_in_1.next;
        bke::node_add_link(
            dst_tree_, truncate_math_node, truncate_output, add_math_node, add_in_1);
        static_cast<bNodeSocketValueFloat *>(add_in_2.default_value)->value =
            index_to_factor_offset;
        factor_node = &add_math_node;
        factor_out = add_math_node.outputs.first();
      }

      const MixNodeInfo mix = this->create_mix_node(*internal_mix_type);
      bke::node_add_link(dst_tree_, *factor_node, *factor_out, *mix.node, *mix.factor_in);
      if (i == 0) {
        this->set_input_socket_value(node, *mix.node, *mix.a_in, {FallbackValue{}});
      }
      else {
        bke::node_add_link(dst_tree_, *prev_mix, *prev_mix_result, *mix.node, *mix.a_in);
      }
      if (i < storage.items_num) {
        const SocketInContext input_socket = node.input_socket(i + 1);
        const SocketValue &input_value = value_by_socket_.lookup(input_socket);
        const SocketValue converted_value = this->handle_implicit_conversion(
            input_value, *input_socket->typeinfo, *mix.b_in->typeinfo);
        this->set_input_socket_value(node, *mix.node, *mix.b_in, converted_value);
      }
      else {
        this->set_input_socket_value(node, *mix.node, *mix.b_in, {FallbackValue{}});
      }

      prev_mix = mix.node;
      prev_mix_result = mix.result_out;
    }

    this->store_socket_value(socket, {LinkedSocketValue{prev_mix, prev_mix_result}});
  }

  void handle_output_socket__switch(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeSwitch *>(node->storage);

    const SocketInContext switch_input = node.input_socket(0);
    const SocketValue *switch_input_value = value_by_socket_.lookup_ptr(switch_input);
    if (!switch_input_value) {
      /* The switch condition is not known yet, so schedule it for now. */
      this->schedule_socket(switch_input);
      return;
    }

    if (const std::optional<PrimitiveSocketValue> primitive_switch_value_opt =
            switch_input_value->to_primitive(*switch_input->typeinfo))
    {
      const bool condition = std::get<bool>(primitive_switch_value_opt->value);
      this->forward_value_or_schedule(socket, node.input_socket(condition ? 2 : 1));
      return;
    }

    /* If the switch condition is not a constant value, imitate the Switch node using a mix node.
     * This allows using the Switch node with rendering backends which don't support it natively.
     */
    const std::optional<eNodeSocketDatatype> internal_mix_type =
        this->get_internal_mix_socket_type(storage.input_type);
    if (!internal_mix_type) {
      this->report_required_constant_input_or_backtrack(
          node, TIP_("Switch must be a constant value for this data type"));
      this->store_socket_value_fallback(socket);
      return;
    }

    const EnsureInputsResult ensured_inputs = this->ensure_node_inputs(node);
    if (ensured_inputs.has_missing_inputs) {
      /* Wait until all inputs values are available. */
      return;
    }

    const MixNodeInfo mix = this->create_mix_node(*internal_mix_type);
    this->set_input_socket_value(node,
                                 *mix.node,
                                 *mix.factor_in,
                                 this->handle_implicit_conversion(*switch_input_value,
                                                                  *switch_input->typeinfo,
                                                                  *mix.factor_in->typeinfo));

    const SocketInContext false_input = node.input_socket(1);
    const SocketInContext true_input = node.input_socket(2);
    const SocketValue &false_value = value_by_socket_.lookup(false_input);
    const SocketValue &true_value = value_by_socket_.lookup(true_input);
    this->set_input_socket_value(node,
                                 *mix.node,
                                 *mix.a_in,
                                 this->handle_implicit_conversion(
                                     false_value, *false_input->typeinfo, *mix.a_in->typeinfo));
    this->set_input_socket_value(
        node,
        *mix.node,
        *mix.b_in,
        this->handle_implicit_conversion(true_value, *true_input->typeinfo, *mix.b_in->typeinfo));

    this->store_socket_value(socket, {LinkedSocketValue{mix.node, mix.result_out}});
  }

  void handle_output_socket__input_menu(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const auto &storage = *static_cast<const NodeInputMenu *>(node->storage);
    SocketInContext output_socket = node.output_socket(0);
    this->store_socket_value(output_socket,
                             {PrimitiveSocketValue::from_value(
                                 {output_socket->typeinfo->base_cpp_type, &storage.value})});
  }

  void handle_output_socket__implicit_conversion(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();

    const SocketInContext input_socket = node.input_socket(0);
    const SocketValue *socket_value = value_by_socket_.lookup_ptr(input_socket);
    if (!socket_value) {
      /* The input bundle is not known yet, so schedule it for now. */
      this->schedule_socket(input_socket);
      return;
    }
    const SocketValue converted_value = this->handle_implicit_conversion(
        *socket_value, *socket->typeinfo, *socket->typeinfo);
    this->store_socket_value(socket, converted_value);
  }

  void handle_output_socket__warning(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();

    const SocketInContext show_input_socket = node.input_socket(0);
    const SocketValue *show_value = value_by_socket_.lookup_ptr(show_input_socket);
    if (!show_value) {
      /* Wait until the value is available. */
      this->schedule_socket(show_input_socket);
      return;
    }
    const std::optional<PrimitiveSocketValue> primitive_show = show_value->to_primitive(
        *show_input_socket->typeinfo);
    if (!primitive_show) {
      /* Don't use #report_required_constant_input_or_backtrack here because we don't want to break
       * a preserved repeat zone just because of a warning node. This could cause significant
       * slowdowns even if the warning is not triggered. */
      this->report_error(
          node, TIP_("Warnings only work when inputs are constant values"), NodeWarningType::Info);
      this->store_socket_value_fallback(socket);
      return;
    }
    const bool show = std::get<bool>(primitive_show->value);
    if (show) {
      const SocketInContext message_socket = node.input_socket(1);
      const SocketValue *message_value = value_by_socket_.lookup_ptr(message_socket);
      if (!message_value) {
        /* Wait until the value is available. */
        this->schedule_socket(message_socket);
        return;
      }
      if (const std::optional<PrimitiveSocketValue> primitive_message =
              message_value->to_primitive(*message_socket->typeinfo))
      {
        const NodeWarningType type = NodeWarningType(node->custom1);
        const StringRef message = std::get<std::string>(primitive_message->value);
        this->report_error(node, message, type);
      }
      else {
        this->report_error(node,
                           TIP_("Warnings only work when inputs are constant values"),
                           NodeWarningType::Info);
      }
    }
    this->forward_value_or_schedule(socket, show_input_socket);
  }

  void handle_output_socket__enable_output(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const SocketInContext enable_socket = node.input_socket(0);
    const SocketInContext value_input_socket = node.input_socket(1);

    const SocketValue *enable_value = value_by_socket_.lookup_ptr(enable_socket);
    if (!enable_value) {
      /* Wait until the value is available. */
      this->schedule_socket(enable_socket);
      return;
    }
    const std::optional<PrimitiveSocketValue> enable_primitive = enable_value->to_primitive(
        *enable_socket->typeinfo);
    if (enable_primitive.has_value()) {
      const bool enable = std::get<bool>(enable_primitive->value);
      if (enable) {
        this->forward_value_or_schedule(socket, value_input_socket);
        return;
      }
      this->store_socket_value_fallback(socket);
      return;
    }
    const std::optional<eNodeSocketDatatype> internal_mix_type =
        this->get_internal_mix_socket_type(value_input_socket->type);
    if (!internal_mix_type) {
      this->report_required_constant_input_or_backtrack(
          node, TIP_("Enable input must be a constant value for this data type"));
      this->store_socket_value_fallback(socket);
      return;
    }
    const SocketValue *value = value_by_socket_.lookup_ptr(value_input_socket);
    if (!value) {
      /* Wait until the value is available. */
      this->schedule_socket(value_input_socket);
      return;
    }
    const MixNodeInfo mix = this->create_mix_node(*internal_mix_type);
    this->set_input_socket_value(node,
                                 *mix.node,
                                 *mix.factor_in,
                                 this->handle_implicit_conversion(*enable_value,
                                                                  *enable_socket->typeinfo,
                                                                  *mix.factor_in->typeinfo));
    this->set_input_socket_value(node, *mix.node, *mix.a_in, {FallbackValue{}});
    this->set_input_socket_value(node,
                                 *mix.node,
                                 *mix.b_in,
                                 this->handle_implicit_conversion(
                                     *value, *value_input_socket->typeinfo, *mix.b_in->typeinfo));
    this->store_socket_value(socket, {LinkedSocketValue{mix.node, mix.result_out}});
  }

  /**
   * In some compute contexts, there may be nodes which need to be evaluated even if they are not
   * connected to the output. Currently, this is only relevant for warning nodes. However, this
   * could e.g. also be used for viewers in the future like in Geometry Nodes.
   */
  void schedule_side_effect_nodes_in_context(const bNodeTree &tree,
                                             const bke::bNodeTreeZone *zone,
                                             const ComputeContext *context)
  {
    if (!handled_side_effect_contexts_.add(context)) {
      return;
    }
    const bke::bNodeTreeZones *zones = tree.zones();
    if (!zones) {
      return;
    }
    /* Schedule warning nodes in this compute context. */
    for (const bNode *warning_node : tree.nodes_by_type("GeometryNodeWarning"_ustr)) {
      if (warning_node->is_muted()) {
        continue;
      }
      const bke::bNodeTreeZone *warning_zone = zones->get_zone_by_node(warning_node->identifier);
      if (warning_zone == zone) {
        SocketInContext warning_output_socket{context, &warning_node->output_socket(0)};
        if (!warning_output_socket->is_directly_linked()) {
          /* Evaluate the warning node in this context even if it's not otherwise used. */
          this->schedule_socket(warning_output_socket);
        }
      }
    }
  }

  /**
   * Evaluate a node to compute the value of the given output socket. This may also compute all the
   * other outputs of the node.
   */
  void handle_output_socket__eval(const SocketInContext &socket)
  {
    const NodeInContext node = socket.owner_node();
    const EnsureInputsResult ensured_inputs = this->ensure_node_inputs(node);
    if (ensured_inputs.has_missing_inputs) {
      /* The node can only be evaluated if all inputs values are known. */
      return;
    }
    const bke::bNodeType &node_type = *node->typeinfo;
    if (node_type.build_multi_function && ensured_inputs.all_inputs_primitive) {
      /* Do constant folding. */
      this->handle_output_socket__eval_multi_function(node);
      return;
    }
    /* Check if this node is supported by the renderer. If not, either try inlining it harder to
     * eliminate the node, or report an error and skip it. */
    if (this->is_inliner_evaluation_node(*node)) {
      this->report_required_constant_input_or_backtrack(
          node, TIP_("Node requires constant input values"));
      this->store_socket_value_fallback(socket);
      return;
    }
    if (this->try_short_circuit(node)) {
      return;
    }
    /* The node can't be constant-folded. So copy it to the destination tree instead. */
    this->handle_output_socket__eval_copy_node(*node, node.context, node.context);
  }

  [[nodiscard]] bool try_short_circuit(const NodeInContext &node)
  {
    if (node->is_type("FunctionNodeBooleanMath"_ustr)) {
      return this->try_short_circuit__boolean_math(node);
    }
    if (node->is_type("ShaderNodeMath"_ustr)) {
      return this->try_short_circuit__float_math(node);
    }
    if (node->is_type("FunctionNodeIntegerMath"_ustr)) {
      return this->try_short_circuit__integer_math(node);
    }
    if (node->is_type("ShaderNodeVectorMath"_ustr)) {
      return this->try_short_circuit__vector_math(node);
    }
    if (node->is_type("ShaderNodeMixShader"_ustr)) {
      return this->try_short_circuit__mix_shader(node);
    }
    return false;
  }

  [[nodiscard]] bool try_short_circuit__boolean_math(const NodeInContext &node)
  {
    const auto op = NodeBooleanMathOperation(node->custom1);
    const SocketInContext output_socket = node.output_socket(0);

    switch (op) {
      case NODE_BOOLEAN_MATH_AND: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == false || b == false) {
          this->store_socket_value_primitive(output_socket, false);
          return true;
        }
        if (a == true) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean_001"_ustr));
          return true;
        }
        if (b == true) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean"_ustr));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_OR: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == true || b == true) {
          this->store_socket_value_primitive(output_socket, true);
          return true;
        }
        if (a == false) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean_001"_ustr));
          return true;
        }
        if (b == false) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean"_ustr));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_NAND: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == false || b == false) {
          this->store_socket_value_primitive(output_socket, true);
          return true;
        }
        if (a == true) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean_001"_ustr)));
          return true;
        }
        if (b == true) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean"_ustr)));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_NOR: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == true || b == true) {
          this->store_socket_value_primitive(output_socket, false);
          return true;
        }
        if (a == false) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean_001"_ustr)));
          return true;
        }
        if (b == false) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean"_ustr)));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_IMPLY: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == false || b == true) {
          this->store_socket_value_primitive(output_socket, true);
          return true;
        }
        if (a == true) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean_001"_ustr));
          return true;
        }
        if (b == false) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean"_ustr)));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_NIMPLY: {
        const std::optional<bool> a = this->try_get_input<bool>(node, "Boolean"_ustr);
        const std::optional<bool> b = this->try_get_input<bool>(node, "Boolean_001"_ustr);
        if (a == false || b == true) {
          this->store_socket_value_primitive(output_socket, false);
          return true;
        }
        if (a == true) {
          this->store_socket_value(
              output_socket,
              this->invert_bool_value(node, this->get_input_value(node, "Boolean_001"_ustr)));
          return true;
        }
        if (b == false) {
          this->store_socket_value(output_socket, this->get_input_value(node, "Boolean"_ustr));
          return true;
        }
        break;
      }
      case NODE_BOOLEAN_MATH_XNOR:
      case NODE_BOOLEAN_MATH_XOR:
      case NODE_BOOLEAN_MATH_NOT:
        break;
    }

    return false;
  }

  SocketValue invert_bool_value(const NodeInContext &node, const SocketValue &value)
  {
    static bke::bNodeSocketType &bool_type = *bke::node_socket_type_find_static(SOCK_BOOLEAN);
    if (const std::optional<PrimitiveSocketValue> primitive = value.to_primitive(bool_type)) {
      return {PrimitiveSocketValue{!std::get<bool>(primitive->value)}};
    }
    bNode *not_node = this->add_node("FunctionNodeBooleanMath"_ustr);
    not_node->custom1 = NODE_BOOLEAN_MATH_NOT;
    /* Remove the second input that only exists for binary operations. */
    update_node_declaration_and_sockets(dst_tree_, *not_node);
    this->set_input_socket_value(node, *not_node, *not_node->inputs.first(), value);
    return {LinkedSocketValue{not_node, not_node->outputs.first()}};
  }

  [[nodiscard]] bool try_short_circuit__float_math(const NodeInContext &node)
  {
    const SocketInContext output_socket = node.output_socket(0);
    const auto op = NodeMathOperation(node->custom1);

    switch (op) {
      case NODE_MATH_MULTIPLY:
      case NODE_MATH_DIVIDE: {
        const std::optional<float> a = this->try_get_input<float>(node, "Value"_ustr);
        const std::optional<float> b = this->try_get_input<float>(node, "Value_001"_ustr);
        if (a == 0.0f || b == 0.0f) {
          this->store_socket_value_primitive(output_socket, 0.0f);
          return true;
        }
        break;
      }
      default:
        break;
    }

    return false;
  }

  [[nodiscard]] bool try_short_circuit__integer_math(const NodeInContext &node)
  {
    const SocketInContext output_socket = node.output_socket(0);
    const auto op = NodeIntegerMathOperation(node->custom1);

    switch (op) {
      case NODE_INTEGER_MATH_MULTIPLY:
      case NODE_INTEGER_MATH_DIVIDE: {
        const std::optional<int> a = this->try_get_input<int>(node, "Value"_ustr);
        const std::optional<int> b = this->try_get_input<int>(node, "Value_001"_ustr);
        if (a == 0 || b == 0) {
          this->store_socket_value_primitive(output_socket, 0);
          return true;
        }
        break;
      }
      default:
        break;
    }

    return false;
  }

  [[nodiscard]] bool try_short_circuit__vector_math(const NodeInContext &node)
  {
    const auto op = NodeVectorMathOperation(node->custom1);

    auto output_socket = [&](const UString identifier) -> SocketInContext {
      return {node.context, node->output_by_identifier(identifier)};
    };

    switch (op) {
      case NODE_VECTOR_MATH_MULTIPLY:
      case NODE_VECTOR_MATH_DIVIDE:
      case NODE_VECTOR_MATH_CROSS_PRODUCT: {
        const std::optional<float3> a = this->try_get_input<float3>(node, "Vector"_ustr);
        const std::optional<float3> b = this->try_get_input<float3>(node, "Vector_001"_ustr);
        if (a == float3(0.0f) || b == float3(0.0f)) {
          this->store_socket_value_primitive(output_socket("Vector"_ustr), float3(0.0f));
          return true;
        }
        break;
      }
      case NODE_VECTOR_MATH_DOT_PRODUCT: {
        const std::optional<float3> a = this->try_get_input<float3>(node, "Vector"_ustr);
        const std::optional<float3> b = this->try_get_input<float3>(node, "Vector_001"_ustr);
        if (a == float3(0.0f) || b == float3(0.0f)) {
          this->store_socket_value_primitive(output_socket("Value"_ustr), 0.0f);
          return true;
        }
        break;
      }
      case NODE_VECTOR_MATH_SCALE: {
        const std::optional<float3> a = this->try_get_input<float3>(node, "Vector"_ustr);
        const std::optional<float> scale = this->try_get_input<float>(node, "Scale"_ustr);
        if (a == float3(0.0f) || scale == 0.0f) {
          this->store_socket_value_primitive(output_socket("Vector"_ustr), float3(0.0f));
          return true;
        }
        break;
      }
      default:
        break;
    }

    return false;
  }

  [[nodiscard]] bool try_short_circuit__mix_shader(const NodeInContext &node)
  {
    const SocketInContext output_socket = node.output_socket(0);
    const std::optional<float> factor = this->try_get_input<float>(node, "Fac"_ustr);
    if (factor == 0.0f) {
      this->store_socket_value(output_socket, this->get_input_value(node, "Shader"_ustr));
      return true;
    }
    if (factor == 1.0f) {
      this->store_socket_value(output_socket, this->get_input_value(node, "Shader_001"_ustr));
      return true;
    }
    return false;
  }

  template<typename T>
  std::optional<T> try_get_input(const NodeInContext &node, const bNodeSocket &socket)
  {
    const SocketValue &value = this->get_input_value(node, socket);
    if (const std::optional<PrimitiveSocketValue> primitive = value.to_primitive(*socket.typeinfo))
    {
      return std::get<T>(primitive->value);
    }
    return std::nullopt;
  }

  template<typename T>
  std::optional<T> try_get_input(const NodeInContext &node, const UString identifier)
  {
    return this->try_get_input<T>(node, *node->input_by_identifier(identifier));
  }

  SocketValue get_input_value(const NodeInContext &node, const bNodeSocket &socket)
  {
    return value_by_socket_.lookup({node.context, &socket});
  }

  SocketValue get_input_value(const NodeInContext &node, const UString identifier)
  {
    return this->get_input_value(node, *node->input_by_identifier(identifier));
  }

  /**
   * Can be called when an input socket that only supports constant values got a non-constant one.
   * This may either be caused by an issue in the original tree, or because a repeat-zone has been
   * attempted to preserve that can't be preserved. In the latter case, no error is reported yet.
   * Instead, the repeat zone is force-inlined which generally either fixes the issue or makes it
   * obvious that the issue is in fact in the original tree (and then this function will be called
   * again and the error is actually reported).
   */
  void report_required_constant_input_or_backtrack(const NodeInContext node,
                                                   const StringRef message)
  {
    /* Before reporting an error, attempt to inline a surrounding repeat zone. */
    for (const ComputeContext *ctx = node.context; ctx; ctx = ctx->parent()) {
      if (const auto *repeat_zone_ctx = dynamic_cast<const bke::RepeatZoneComputeContext *>(ctx)) {
        if (repeat_zone_ctx->iteration() == preserved_repeat_zone_iteration) {
          repeat_zones_to_force_inline_.add(
              {repeat_zone_ctx->parent(), repeat_zone_ctx->output_node_id()});
          return;
        }
      }
    }
    this->report_error(node, message, NodeWarningType::Error);
  }

  struct EnsureInputsResult {
    bool has_missing_inputs = false;
    bool all_inputs_primitive = false;
  };

  EnsureInputsResult ensure_node_inputs(const NodeInContext &node)
  {
    EnsureInputsResult result;
    result.has_missing_inputs = false;
    result.all_inputs_primitive = true;
    for (const bNodeSocket *input_socket : node->input_sockets()) {
      if (this->socket_is_ignored(*input_socket)) {
        continue;
      }
      const SocketInContext input_socket_ctx = {node.context, input_socket};
      const SocketValue *value = value_by_socket_.lookup_ptr(input_socket_ctx);
      if (!value) {
        this->schedule_socket(input_socket_ctx);
        result.has_missing_inputs = true;
        continue;
      }
      if (!value->to_primitive(*input_socket->typeinfo)) {
        result.all_inputs_primitive = false;
      }
    }
    return result;
  }

  void handle_output_socket__eval_multi_function(const NodeInContext &node)
  {
    NodeMultiFunctionBuilder builder{*node.node, node->owner_tree()};
    node->typeinfo->build_multi_function(builder);
    const mf::MultiFunction &fn = builder.function();
    mf::ContextBuilder context;
    ShaderNodesMultiFunctionUserData user_data;
    context.user_data(&user_data);
    IndexMask mask(1);
    mf::ParamsBuilder params{fn, &mask};

    /* Prepare inputs to the multi-function evaluation. */
    for (const bNodeSocket *input_socket : node->input_sockets()) {
      if (this->socket_is_ignored(*input_socket)) {
        continue;
      }
      const SocketInContext input_socket_ctx = {node.context, input_socket};
      const PrimitiveSocketValue value =
          *value_by_socket_.lookup(input_socket_ctx).to_primitive(*input_socket->typeinfo);
      params.add_readonly_single_input(
          GVArray::from_single(*input_socket->typeinfo->base_cpp_type, 1, value.buffer()));
    }

    /* Prepare output buffers. */
    Vector<void *> output_values;
    for (const bNodeSocket *output_socket : node->output_sockets()) {
      if (this->socket_is_ignored(*output_socket)) {
        continue;
      }
      void *value = scope_.allocate_owned(*output_socket->typeinfo->base_cpp_type);
      output_values.append(value);
      params.add_uninitialized_single_output(
          GMutableSpan(output_socket->typeinfo->base_cpp_type, value, 1));
    }

    fn.call(mask, params, context);

    /* Store constant-folded values for the output sockets. */
    int current_output_i = 0;
    for (const bNodeSocket *output_socket : node->output_sockets()) {
      if (this->socket_is_ignored(*output_socket)) {
        continue;
      }
      const void *value = output_values[current_output_i++];
      this->store_socket_value(
          {node.context, output_socket},
          {PrimitiveSocketValue::from_value({output_socket->typeinfo->base_cpp_type, value})});
    }

    for (const NodeWarning &warning : user_data.warnings) {
      this->report_error(node, warning.message, warning.type);
    }
  }

  bNode &handle_output_socket__eval_copy_node(const bNode &node,
                                              const ComputeContext *in_context,
                                              const ComputeContext *out_context)
  {
    Map<const bNodeSocket *, bNodeSocket *> socket_map;
    /* We generate our own identifier and name here to get unique values without having to scan all
     * already existing nodes. */
    const int identifier = this->get_next_node_identifier();
    const std::string unique_name = fmt::format("{}_{}", identifier, node.name);
    bNode &copied_node = *bke::node_copy_with_mapping(
        &dst_tree_,
        node,
        this->node_copy_flag(),
        unique_name.size() < sizeof(bNode::name) ? std::make_optional<StringRefNull>(unique_name) :
                                                   std::nullopt,
        identifier,
        socket_map);

    /* Clear the parent frame pointer, because it does not exist in the destination tree. */
    copied_node.parent = nullptr;

    /* Setup input sockets for the copied node. */
    for (const bNodeSocket *src_input_socket : node.input_sockets()) {
      if (this->socket_is_ignored(*src_input_socket)) {
        continue;
      }
      bNodeSocket &dst_input_socket = *socket_map.lookup(src_input_socket);
      const SocketInContext input_socket_ctx = {in_context, src_input_socket};
      const SocketValue &value = value_by_socket_.lookup(input_socket_ctx);
      this->set_input_socket_value(
          {in_context, &node}, copied_node, dst_input_socket, value, src_input_socket);
    }
    for (const bNodeSocket *src_output_socket : node.output_sockets()) {
      if (this->socket_is_ignored(*src_output_socket)) {
        continue;
      }
      bNodeSocket &dst_output_socket = *socket_map.lookup(src_output_socket);
      const SocketInContext output_socket_ctx = {out_context, src_output_socket};
      this->store_socket_value(output_socket_ctx,
                               {LinkedSocketValue{&copied_node, &dst_output_socket}});
    }
    return copied_node;
  }

  /** Converts the given socket value if necessary. */
  SocketValue handle_implicit_conversion(const SocketValue &src_value,
                                         const bke::bNodeSocketType &from_socket_type,
                                         const bke::bNodeSocketType &to_socket_type)
  {
    if (from_socket_type.type == to_socket_type.type) {
      return src_value;
    }
    if (const auto *input_socket_value = std::get_if<InputSocketValue>(&src_value.value)) {
      if (const std::optional<LinkedSocketValue> link = this->try_link_default_input(
              socket_default_input_type(NTREE_SHADER, *input_socket_value->socket)))
      {
        return this->handle_implicit_conversion({*link}, from_socket_type, to_socket_type);
      }
    }
    if (std::get_if<LinkedSocketValue>(&src_value.value)) {
      if (to_socket_type.type == SOCK_BOOLEAN) {
        if (ELEM(from_socket_type.type, SOCK_FLOAT, SOCK_INT, SOCK_RGBA)) {
          /* The same to-bool conversion happens to work for integer and color sockets too. */
          return {this->insert_float_to_bool_conversion(src_value)};
        }
        if (from_socket_type.type == SOCK_VECTOR) {
          return {this->insert_vector_to_bool_conversion(src_value)};
        }
      }
      return src_value;
    }
    if (std::get_if<DanglingValue>(&src_value.value)) {
      return src_value;
    }
    const std::optional<PrimitiveSocketValue> src_primitive_value = src_value.to_primitive(
        from_socket_type);
    if (src_primitive_value && to_socket_type.base_cpp_type) {
      if (data_type_conversions_.is_convertible(*from_socket_type.base_cpp_type,
                                                *to_socket_type.base_cpp_type))
      {
        const void *src_buffer = src_primitive_value->buffer();
        BUFFER_FOR_CPP_TYPE_VALUE(*to_socket_type.base_cpp_type, dst_buffer);
        data_type_conversions_.convert_to_uninitialized(*from_socket_type.base_cpp_type,
                                                        *to_socket_type.base_cpp_type,
                                                        src_buffer,
                                                        dst_buffer);
        return {
            PrimitiveSocketValue::from_value(GPointer{to_socket_type.base_cpp_type, dst_buffer})};
      }
    }
    if (src_primitive_value && to_socket_type.type == SOCK_SHADER) {
      const CPPType &from_cpp_type = *from_socket_type.base_cpp_type;
      const CPPType &to_cpp_type = CPPType::get<ColorGeometry4f>();
      if (from_cpp_type == to_cpp_type ||
          data_type_conversions_.is_convertible(from_cpp_type, to_cpp_type))
      {
        /* Insert a Color node when converting a primitive value to a shader. */
        bNode *color_node = this->add_node("ShaderNodeRGB"_ustr);
        const void *src_buffer = src_primitive_value->buffer();
        ColorGeometry4f color;
        data_type_conversions_.convert_to_uninitialized(
            from_cpp_type, to_cpp_type, src_buffer, &color);
        bNodeSocket *output_socket = color_node->outputs.first();
        auto *socket_storage = static_cast<bNodeSocketValueRGBA *>(output_socket->default_value);
        copy_v3_v3(socket_storage->value, color);
        socket_storage->value[3] = 1.0f;
        return {LinkedSocketValue{color_node, output_socket}};
      }
    }

    return SocketValue{FallbackValue{}};
  }

  /**
   * By convention the float->bool conversion uses x > 0. Also see #float_to_bool.
   * This is done explicitly by the inliner because the individual render engines don't necessarily
   * support booleans natively and thus also don't do the conversion explicitly.
   */
  LinkedSocketValue insert_float_to_bool_conversion(const SocketValue &src_value)
  {
    bNode &math_node = *this->add_node("ShaderNodeMath"_ustr);
    math_node.custom1 = NODE_MATH_GREATER_THAN;
    math_node.typeinfo->updatefunc(&dst_tree_, &math_node);
    bNodeSocket &value_in = *math_node.inputs.first();
    bNodeSocket &threshold_in = *value_in.next;
    bNodeSocket &value_out = *math_node.outputs.first();
    this->set_input_socket_value({}, math_node, value_in, src_value);
    static_cast<bNodeSocketValueFloat *>(threshold_in.default_value)->value = 0.0f;
    return {&math_node, &value_out};
  }

  /** This mimics #float3_to_bool. */
  LinkedSocketValue insert_vector_to_bool_conversion(const SocketValue &src_value)
  {
    bNode &length_node = *this->add_node("ShaderNodeVectorMath"_ustr);
    length_node.custom1 = NODE_VECTOR_MATH_LENGTH;
    length_node.typeinfo->updatefunc(&dst_tree_, &length_node);
    bNodeSocket &vector_in = *length_node.inputs.first();
    bNodeSocket &length_out = *bke::node_find_socket(length_node, SOCK_OUT, "Value"_ustr);
    this->set_input_socket_value({}, length_node, vector_in, src_value);
    return this->insert_float_to_bool_conversion({LinkedSocketValue{&length_node, &length_out}});
  }

  void set_input_socket_value(const NodeInContext &original_node,
                              bNode &dst_node,
                              bNodeSocket &dst_socket,
                              const SocketValue &value,
                              const bNodeSocket *original_socket = nullptr)
  {
    BLI_assert(dst_socket.is_input());
    /* Note we get the default input type from the original socket rather than
     * rebuilding the declaration for the destination node, as that can remove
     * sockets we still hold pointers to. */
    const NodeDefaultInputType dst_default_input = socket_default_input_type(
        NTREE_SHADER, original_socket ? *original_socket : dst_socket);
    const bool dst_is_auto = dst_default_input != NODE_DEFAULT_INPUT_VALUE;
    if (const auto *input_socket_value = std::get_if<InputSocketValue>(&value.value)) {
      const NodeDefaultInputType src_default_input = socket_default_input_type(
          NTREE_SHADER, *input_socket_value->socket);
      if (dst_is_auto && ELEM(src_default_input, NODE_DEFAULT_INPUT_AUTO, dst_default_input)) {
        /* Don't add a value or link, so the destination socket behaves as unlinked. */
        return;
      }
      /* The destination socket would use another value when unlinked, so link the
       * default input explicitly. For example a normal passed to a Mix node. */
      if (const std::optional<LinkedSocketValue> link = this->try_link_default_input(
              src_default_input))
      {
        this->set_input_socket_value(
            original_node, dst_node, dst_socket, {*link}, original_socket);
        return;
      }
    }
    if (const std::optional<PrimitiveSocketValue> primitive_value = value.to_primitive(
            *dst_socket.typeinfo))
    {
      if (dst_is_auto) {
        /* Can't store the primitive value directly on the socket. So create a new input node and
         * link it instead. */
        const NodeAndSocket node_and_socket = this->try_primitive_value_to_output_socket(
            *primitive_value);
        if (!node_and_socket.socket) {
          /* There is no input node for this value type, so store it on the socket after all. */
          this->set_primitive_value_on_socket(dst_socket, *primitive_value);
        }
        else if (dst_tree_.typeinfo->validate_link(node_and_socket.socket->typeinfo->type,
                                                   dst_socket.typeinfo->type))
        {
          bke::node_add_link(
              dst_tree_, *node_and_socket.node, *node_and_socket.socket, dst_node, dst_socket);
        }
      }
      else {
        this->set_primitive_value_on_socket(dst_socket, *primitive_value);
      }
      return;
    }
    if (!params_.allow_preserving_repeat_zones) {
      const bool is_iterations_input = dst_node.inputs.first_ == &dst_socket &&
                                       dst_node.is_type("GeometryNodeRepeatInput"_ustr);
      if (is_iterations_input) {
        this->report_error(original_node,
                           TIP_("Iterations input has to be a constant value"),
                           NodeWarningType::Error);
        this->set_primitive_value_on_socket(dst_socket, PrimitiveSocketValue{0});
        return;
      }
    }
    if (std::get_if<InputSocketValue>(&value.value)) {
      /* Cases were the input has a primitive value are handled above. */
      return;
    }
    if (std::get_if<FallbackValue>(&value.value)) {
      /* Cases were the input has a primitive fallback value are handled above. */
      return;
    }
    if (std::get_if<DanglingValue>(&value.value)) {
      /* Input sockets should never have a dangling value, because they are replaced by the socket
       * value in #handle_input_socket. */
      BLI_assert_unreachable();
      return;
    }
    if (std::get_if<BundleSocketValuePtr>(&value.value)) {
      /* This type can't be assigned to a socket. The bundle has to be separated first. */
      BLI_assert_unreachable();
      return;
    }
    if (std::get_if<ClosureValue>(&value.value)) {
      /* This type can't be assigned to a socket. One has to evaluate a closure. */
      BLI_assert_unreachable();
      return;
    }
    if (std::get_if<MultiInputValue>(&value.value)) {
      /* This type can't be assigned to a socket. */
      BLI_assert_unreachable();
      return;
    }
    if (const auto *src_socket_value = std::get_if<LinkedSocketValue>(&value.value)) {
      if (dst_tree_.typeinfo->validate_link(src_socket_value->socket->typeinfo->type,
                                            dst_socket.typeinfo->type))
      {
        bke::node_add_link(
            dst_tree_, *src_socket_value->node, *src_socket_value->socket, dst_node, dst_socket);
      }
      return;
    }
    BLI_assert_unreachable();
  }

  /** Add a node that outputs the value of a shader default input type (if there is one). */
  std::optional<LinkedSocketValue> try_link_default_input(const NodeDefaultInputType type)
  {
    const std::optional<ShaderDefaultInputSource> source = shader_default_input_source(type);
    if (!source) {
      return std::nullopt;
    }
    bNode *node = this->add_node(source->node_idname);
    bNodeSocket *socket = bke::node_find_socket(*node, SOCK_OUT, source->socket_identifier);
    BLI_assert(socket);
    return LinkedSocketValue{node, socket};
  }

  NodeAndSocket try_primitive_value_to_output_socket(const PrimitiveSocketValue &value)
  {
    if (const float *value_float = std::get_if<float>(&value.value)) {
      bNode *node = this->add_node("ShaderNodeValue"_ustr);
      bNodeSocket *socket = node->outputs.first();
      socket->default_value_typed<bNodeSocketValueFloat>()->value = *value_float;
      return {node, socket};
    }
    if (const int *value_int = std::get_if<int>(&value.value)) {
      bNode *node = this->add_node("FunctionNodeInputInt"_ustr);
      auto &storage = *static_cast<NodeInputInt *>(node->storage);
      storage.integer = *value_int;
      return {node, node->outputs.first()};
    }
    if (const bool *value_bool = std::get_if<bool>(&value.value)) {
      bNode *node = this->add_node("FunctionNodeInputBool"_ustr);
      auto &storage = *static_cast<NodeInputBool *>(node->storage);
      storage.boolean = int(*value_bool);
      return {node, node->outputs.first()};
    }
    if (const float3 *value_float3 = std::get_if<float3>(&value.value)) {
      bNode *node = this->add_node("FunctionNodeInputVector"_ustr);
      auto &storage = *static_cast<NodeInputVector *>(node->storage);
      copy_v3_v3(storage.vector, *value_float3);
      storage.dimensions = 3;
      return {node, node->outputs.first()};
    }
    if (const ColorGeometry4f *value_color = std::get_if<ColorGeometry4f>(&value.value)) {
      bNode *node = this->add_node("ShaderNodeRGB"_ustr);
      bNodeSocket *output_socket = node->outputs.first();
      auto *socket_storage = static_cast<bNodeSocketValueRGBA *>(output_socket->default_value);
      copy_v3_v3(socket_storage->value, *value_color);
      socket_storage->value[3] = 1.0f;
      return {node, output_socket};
    }
    if (std::get_if<std::string>(&value.value) || std::get_if<MenuValue>(&value.value)) {
      /* There is no node that outputs these values in the destination tree. */
      return {};
    }
    BLI_assert_unreachable();
    return {};
  }

  bNode *add_node(const UString idname)
  {
    return bke::node_add_node(nullptr, dst_tree_, idname, this->get_next_node_identifier());
  }

  int get_next_node_identifier()
  {
    return ++dst_node_counter_;
  }

  void set_primitive_value_on_socket(bNodeSocket &socket, const PrimitiveSocketValue &value)
  {
    switch (socket.type) {
      case SOCK_FLOAT: {
        socket.default_value_typed<bNodeSocketValueFloat>()->value = std::get<float>(value.value);
        break;
      }
      case SOCK_INT: {
        socket.default_value_typed<bNodeSocketValueInt>()->value = std::get<int>(value.value);
        break;
      }
      case SOCK_BOOLEAN: {
        socket.default_value_typed<bNodeSocketValueBoolean>()->value = std::get<bool>(value.value);
        break;
      }
      case SOCK_VECTOR: {
        copy_v3_v3(socket.default_value_typed<bNodeSocketValueVector>()->value,
                   std::get<float3>(value.value));
        break;
      }
      case SOCK_RGBA: {
        copy_v4_v4(socket.default_value_typed<bNodeSocketValueRGBA>()->value,
                   std::get<ColorGeometry4f>(value.value));
        break;
      }
      case SOCK_MENU: {
        socket.default_value_typed<bNodeSocketValueMenu>()->value =
            std::get<nodes::MenuValue>(value.value).value;
        break;
      }
      case SOCK_STRING: {
        STRNCPY_UTF8(socket.default_value_typed<bNodeSocketValueString>()->value,
                     std::get<std::string>(value.value).c_str());
        break;
      }
      default: {
        BLI_assert_unreachable();
        break;
      }
    }
  }

  void restore_zones_in_output_tree()
  {
    for (const PreservedZone &copied_zone : copied_zone_by_zone_output_node_.values()) {
      if (!copied_zone.input_node || !copied_zone.output_node) {
        continue;
      }
      const bke::bNodeZoneType *zone_type = bke::zone_type_by_node_type(
          copied_zone.input_node->type_legacy);
      if (!zone_type) {
        continue;
      }
      int &output_id = zone_type->get_corresponding_output_id(*copied_zone.input_node);
      output_id = copied_zone.output_node->identifier;
    }
  }

  /* Collects the canonical sources feeding an input. Sources are mapped through `replacements`
   * because links are only rewired at the end of the pass. An upstream node may already be
   * scheduled for merging but still be the `fromnode` of a link. Using its canonical
   * representative lets inputs from merged-but-equivalent nodes compare equal. */
  void collect_input_sources(const Map<bNode *, bNode *> &replacements,
                             const bNodeSocket &input,
                             Vector<CanonicalSource> &r_sources)
  {
    for (const bNodeLink *link : input.directly_linked_links()) {
      if (!link->is_used() || link->fromnode == nullptr) {
        continue;
      }
      r_sources.append(
          {replacements.lookup_default(link->fromnode, link->fromnode), link->fromsock->index()});
    }
  }

  bool nodes_can_be_merged(const Map<bNode *, bNode *> &replacements,
                           const bNode &node_a,
                           const bNode &node_b)
  {
    if (node_a.typeinfo != node_b.typeinfo) {
      return false;
    }
    if (!node_a.typeinfo->deduplicate_equal(node_a, node_b)) {
      return false;
    }

    /* Compare input sockets. Either both need to be linked to the same source(s), or both need
     * to be unlinked with the same constant value. */
    const Span<const bNodeSocket *> a_inputs = node_a.input_sockets();
    const Span<const bNodeSocket *> b_inputs = node_b.input_sockets();
    if (a_inputs.size() != b_inputs.size()) {
      return false;
    }
    Vector<CanonicalSource> sources_a;
    Vector<CanonicalSource> sources_b;
    for (const int i : a_inputs.index_range()) {
      const bNodeSocket &sa = *a_inputs[i];
      const bNodeSocket &sb = *b_inputs[i];
      sources_a.clear();
      sources_b.clear();
      const bool is_ignored = this->socket_is_ignored(sa);
      if (sa.typeinfo != sb.typeinfo || is_ignored != this->socket_is_ignored(sb)) {
        return false;
      }
      if (is_ignored) {
        continue;
      }
      this->collect_input_sources(replacements, sa, sources_a);
      this->collect_input_sources(replacements, sb, sources_b);
      if (sources_a.size() != sources_b.size()) {
        return false;
      }
      if (sources_a.is_empty()) {
        if (!sa.typeinfo->default_value_equal || !sa.typeinfo->default_value_equal(sa, sb)) {
          return false;
        }
      }
      else if (sources_a.as_span() != sources_b.as_span()) {
        return false;
      }
    }

    /* Compare output socket values. Some nodes (e.g. Value/RGB input nodes) store their
     * constant on the output socket rather than an input. */
    const Span<const bNodeSocket *> a_outputs = node_a.output_sockets();
    const Span<const bNodeSocket *> b_outputs = node_b.output_sockets();
    if (a_outputs.size() != b_outputs.size()) {
      return false;
    }
    for (const int i : a_outputs.index_range()) {
      const bNodeSocket &sa = *a_outputs[i];
      const bNodeSocket &sb = *b_outputs[i];
      const bool is_ignored = this->socket_is_ignored(sa);
      if (sa.typeinfo != sb.typeinfo || is_ignored != this->socket_is_ignored(sb)) {
        return false;
      }
      if (is_ignored) {
        continue;
      }
      if (!sa.typeinfo->default_value_equal || !sa.typeinfo->default_value_equal(sa, sb)) {
        return false;
      }
    }
    return true;
  }

  uint64_t node_deduplication_hash(const Map<bNode *, bNode *> &replacements, const bNode &node)
  {
    uint64_t hash = get_default_hash(node.typeinfo,
                                     node.typeinfo->deduplicate_hash(node),
                                     node.input_sockets().size(),
                                     node.output_sockets().size());
    Vector<CanonicalSource> sources;
    for (const bNodeSocket *input : node.input_sockets()) {
      const bool is_ignored = this->socket_is_ignored(*input);
      hash = get_default_hash(hash, is_ignored);
      if (is_ignored) {
        continue;
      }
      sources.clear();
      this->collect_input_sources(replacements, *input, sources);
      hash = get_default_hash(hash, sources.size());
      if (sources.is_empty()) {
        hash = get_default_hash(hash,
                                input->typeinfo->default_value_hash,
                                input->typeinfo->default_value_hash(*input));
      }
      else {
        for (const CanonicalSource &source : sources) {
          hash = get_default_hash(hash, source);
        }
      }
    }
    for (const bNodeSocket *output : node.output_sockets()) {
      const bool is_ignored = this->socket_is_ignored(*output);
      hash = get_default_hash(hash, is_ignored);
      if (!is_ignored) {
        hash = get_default_hash(hash,
                                output->typeinfo->default_value_hash,
                                output->typeinfo->default_value_hash(*output));
      }
    }
    return hash;
  }

  void deduplicate_nodes()
  {
    dst_tree_.ensure_topology_cache();

    /* Nodes that are part of a preserved zone must not be merged, because their identity is
     * referenced elsewhere (e.g., the zone input node stores the output node identifier). */
    Set<const bNode *> excluded_nodes;
    for (const PreservedZone &zone : copied_zone_by_zone_output_node_.values()) {
      if (zone.input_node) {
        excluded_nodes.add(zone.input_node);
      }
      if (zone.output_node) {
        excluded_nodes.add(zone.output_node);
      }
    }

    /* Maps a merged node to the equivalent node it was merged into. */
    Map<bNode *, bNode *> replacements;
    /* Candidate nodes that other nodes may still be merged into, grouped by node hash. */
    Map<uint64_t, Vector<bNode *>> candidates_by_hash;

    for (bNode *node : dst_tree_.toposort_left_to_right()) {
      if (excluded_nodes.contains(node) || node->is_muted()) {
        continue;
      }
      if (!node->typeinfo->deduplicate_equal || !node->typeinfo->deduplicate_hash) {
        continue;
      }
      bool has_uncomparable_socket = false;
      for (const bNodeSocket *socket : node->input_sockets()) {
        if (this->socket_is_ignored(*socket)) {
          continue;
        }
        if (!socket->typeinfo->default_value_equal || !socket->typeinfo->default_value_hash) {
          has_uncomparable_socket = true;
          break;
        }
      }
      if (!has_uncomparable_socket) {
        for (const bNodeSocket *socket : node->output_sockets()) {
          if (this->socket_is_ignored(*socket)) {
            continue;
          }
          if (!socket->typeinfo->default_value_equal || !socket->typeinfo->default_value_hash) {
            has_uncomparable_socket = true;
            break;
          }
        }
      }
      if (has_uncomparable_socket) {
        continue;
      }
      /* Only deduplicate nodes that are actually used, so that, e.g., multiple output nodes are
       * not merged together. */
      bool has_output_links = false;
      for (const bNodeSocket *output_socket : node->output_sockets()) {
        if (!output_socket->directly_linked_links().is_empty()) {
          has_output_links = true;
          break;
        }
      }
      if (!has_output_links) {
        continue;
      }

      const uint64_t hash = this->node_deduplication_hash(replacements, *node);
      Vector<bNode *> &candidates = candidates_by_hash.lookup_or_add_default(hash);
      bNode *merge_candidate = nullptr;
      for (bNode *other : candidates) {
        if (nodes_can_be_merged(replacements, *node, *other)) {
          merge_candidate = other;
          break;
        }
      }
      if (merge_candidate) {
        replacements.add_new(node, merge_candidate);
      }
      else {
        candidates.append(node);
      }
    }

    if (replacements.is_empty()) {
      return;
    }
    CLOG_INFO(&LOG, "Deduplicated %d nodes", int(replacements.size()));

    /* Move links from merged nodes to the equivalent output of their canonical node. */
    for (bNodeLink &link : dst_tree_.links) {
      bNode *const *canonical = replacements.lookup_ptr(link.fromnode);
      if (!canonical) {
        continue;
      }
      link.fromsock = &(*canonical)->output_socket(link.fromsock->index());
      link.fromnode = *canonical;
    }
    BKE_ntree_update_tag_link_changed(&dst_tree_);

    /* Finally remove the merged nodes and their remaining (input) links. */
    const bool do_id_user = !(dst_tree_.id.tag & ID_TAG_NO_MAIN);
    Vector<bNode *> merged_nodes;
    merged_nodes.reserve(replacements.size());
    for (bNode *merged_node : replacements.keys()) {
      merged_nodes.append(merged_node);
    }
    bke::nodes_remove(dst_tree_, merged_nodes, do_id_user);
  }

  void position_nodes_in_output_tree()
  {
    bNodeTree &tree = dst_tree_;
    tree.ensure_topology_cache();

    Map<int, int> num_by_depth;
    Map<bNode *, int> depth_by_node;

    /* Simple algorithm that does a very rough layout of the generated tree. This does not produce
     * great results generally, but is usually good enough when debugging smaller node trees. */
    for (bNode *node : tree.toposort_right_to_left()) {
      int depth = 0;
      for (bNodeSocket *socket : node->output_sockets()) {
        for (bNodeSocket *target : socket->directly_linked_sockets()) {
          depth = std::max(depth, depth_by_node.lookup(&target->owner_node()) + 1);
        }
      }
      depth_by_node.add_new(node, depth);
      const int index_at_depth = num_by_depth.lookup_or_add(depth, 0)++;
      node->location[0] = 200 - depth * 200;
      node->location[1] = -index_at_depth * 300;
    }
  }

  /**
   * Utility to that copies the value of the origin socket to the current socket. If the origin
   * value does not exist yet, the origin socket is only scheduled.
   */
  void forward_value_or_schedule(const SocketInContext &socket, const SocketInContext &origin)
  {
    if (const SocketValue *value = value_by_socket_.lookup_ptr(origin)) {
      if (socket->type == origin->type) {
        this->store_socket_value(socket, *value);
        return;
      }
      this->store_socket_value(
          socket, this->handle_implicit_conversion(*value, *origin->typeinfo, *socket->typeinfo));
      return;
    }
    this->schedule_socket(origin);
  }

  template<typename T> void store_socket_value_primitive(const SocketInContext &socket, T value)
  {
    value_by_socket_.add_new(socket, {PrimitiveSocketValue{value}});
  }

  void store_socket_value(const SocketInContext &socket, SocketValue value)
  {
    value_by_socket_.add_new(socket, std::move(value));
  }

  void store_socket_value_fallback(const SocketInContext &socket)
  {
    value_by_socket_.add_new(socket, {FallbackValue{}});
  }

  void store_socket_value_dangling(const SocketInContext &socket)
  {
    value_by_socket_.add_new(socket, {DanglingValue{}});
  }

  void schedule_socket(const SocketInContext &socket)
  {
    scheduled_sockets_stack_.push(socket);
  }

  int node_copy_flag() const
  {
    const bool use_refcounting = !(dst_tree_.id.tag & ID_TAG_NO_MAIN);
    return use_refcounting ? 0 : LIB_ID_CREATE_NO_USER_REFCOUNT;
  }

  bool socket_is_ignored(const bNodeSocket &socket) const
  {
    return !socket.is_available() || socket.typeinfo->idname == "NodeSocketVirtual"_ustr;
  }

  void report_error(const NodeInContext &node, const StringRef message, const NodeWarningType type)
  {
    pending_errors_.append({node, message, type});
  }

  void flush_pending_errors()
  {
    for (const PendingError &pending_error : pending_errors_) {
      /* Skip errors which are not relevant anymore because the node which created them is not
       * used. */
      if (this->is_in_force_inlined_repeat_zone(pending_error.node.context)) {
        continue;
      }
      this->flush_pending_error(pending_error);
    }
    pending_errors_.clear();
  }

  void flush_pending_error(const PendingError &pending_error)
  {
    Vector<NodeInContext> nodes;
    nodes.append(pending_error.node);
    for (const ComputeContext *context = pending_error.node.context; context;
         context = context->parent())
    {
      if (!warning_is_propagated(nodes.last()->warning_propagation, pending_error.type)) {
        break;
      }
      if (const auto *group_context = dynamic_cast<const bke::GroupNodeComputeContext *>(context))
      {
        nodes.append({context->parent(), group_context->node()});
      }
    }
    for (const NodeInContext &node : nodes) {
      params_.r_error_messages.append({&*node, pending_error.message, pending_error.type});
    }
  }

  bool is_in_force_inlined_repeat_zone(const ComputeContext *context) const
  {
    for (const ComputeContext *ctx = context; ctx; ctx = ctx->parent()) {
      const auto *repeat_zone_ctx = dynamic_cast<const bke::RepeatZoneComputeContext *>(ctx);
      if (!repeat_zone_ctx || repeat_zone_ctx->iteration() != preserved_repeat_zone_iteration) {
        continue;
      }
      if (repeat_zones_to_force_inline_.contains(
              {repeat_zone_ctx->parent(), repeat_zone_ctx->output_node_id()}))
      {
        return true;
      }
    }
    return false;
  }
};

}  // namespace

bool inline_shader_node_tree(const bNodeTree &src_tree,
                             bNodeTree &dst_tree,
                             InlineShaderNodeTreeParams &params)
{
  ShaderNodesInliner inliner(src_tree, dst_tree, params);

  if (inliner.do_inline()) {
    /* Update deprecated bNodeSocket.link pointers because some code still depends on it. */
    for (bNode &node : dst_tree.nodes) {
      for (bNodeSocket &sock : node.inputs) {
        sock.link = nullptr;
      }
      for (bNodeSocket &sock : node.outputs) {
        sock.link = nullptr;
      }
    }
    for (bNodeLink &link : dst_tree.links) {
      link.tosock->link = &link;
      BLI_assert(dst_tree.typeinfo->validate_link(link.fromsock->typeinfo->type,
                                                  link.tosock->typeinfo->type));
      link.flag |= NODE_LINK_VALID;
    }
    return true;
  }

  return false;
}

}  // namespace blender::nodes
