/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_gtest_base.hh"
#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "BLI_function_ref.hh"
#include "BLI_listbase.hh"
#include "BLI_string.hh"

#include "DNA_object_types.h"

#include "MEM_guardedalloc.h"

#include "NOD_shader_nodes_inline.hh"

#include "testing/testing.h"

namespace blender::bke::tests {

class NodeRemovalTest : public BlenderGTestBase {};
class NodeDeduplicationTest : public BlenderGTestBase {};

TEST_F(NodeRemovalTest, LinksAndIndexing)
{
  bNodeTree *tree = node_tree_add_tree(nullptr, "Batch Removal", "ShaderNodeTree");
  bNode *source = node_add_node(nullptr, *tree, "ShaderNodeValue"_ustr);
  bNode *removed = node_add_node(nullptr, *tree, "ShaderNodeMath"_ustr);
  bNode *output = node_add_node(nullptr, *tree, "ShaderNodeOutputAOV"_ustr);
  bNode *frame = node_add_node(nullptr, *tree, "NodeFrame"_ustr);
  node_attach_node(*tree, *output, *frame);
  node_add_link(*tree, *source, *source->outputs.first(), *removed, *removed->inputs.first());
  node_add_link(*tree, *removed, *removed->outputs.first(), *output, *output->inputs.first());
  node_add_link(*tree, *source, *source->outputs.first(), *output, *output->inputs.last());
  tree->ensure_topology_cache();
  const int removed_id = removed->identifier;
  nodes_remove(*tree, {removed, frame, removed}, false);
  tree->ensure_topology_cache();
  EXPECT_EQ(tree->all_nodes().size(), 2);
  EXPECT_EQ(tree->all_nodes()[0], source);
  EXPECT_EQ(tree->all_nodes()[1], output);
  EXPECT_EQ(tree->node_by_id(removed_id), nullptr);
  EXPECT_EQ(tree->node_by_id(source->identifier), source);
  EXPECT_EQ(output->parent, nullptr);
  EXPECT_EQ(tree->links.count(), 1);
  EXPECT_EQ(tree->links.first()->fromnode, source);
  EXPECT_EQ(tree->links.first()->tonode, output);
  for (const int index : tree->all_nodes().index_range()) {
    EXPECT_EQ(tree->all_nodes()[index]->index(), index);
  }
  nodes_remove(*tree, {}, false);
  EXPECT_EQ(tree->all_nodes().size(), 2);
  nodes_remove(*tree, {source, output}, false);
  tree->ensure_topology_cache();
  EXPECT_TRUE(tree->all_nodes().is_empty());
  EXPECT_TRUE(tree->links.is_empty());
  node_tree_free_tree(*tree);
  MEM_delete(tree);
}

TEST_F(NodeRemovalTest, MultiInputOrder)
{
  bNodeTree *tree = node_tree_add_tree(nullptr, "Batch Removal", "GeometryNodeTree");
  bNode *join = node_add_node(nullptr, *tree, "GeometryNodeJoinGeometry"_ustr);
  Vector<bNode *> sources;
  Vector<bNodeLink *> links;
  for (const int index : IndexRange(4)) {
    bNode *source = node_add_node(nullptr, *tree, "GeometryNodeJoinGeometry"_ustr);
    sources.append(source);
    links.append(
        &node_add_link(*tree, *source, *source->outputs.first(), *join, *join->inputs.first()));
    links.last()->multi_input_sort_id = 3 - index;
  }
  nodes_remove(*tree, {sources[1], sources[3]}, false);
  tree->ensure_topology_cache();
  EXPECT_EQ(tree->links.count(), 2);
  EXPECT_EQ(links[0]->multi_input_sort_id, 1);
  EXPECT_EQ(links[2]->multi_input_sort_id, 0);
  EXPECT_EQ(join->inputs.first()->directly_linked_links().size(), 2);
  node_tree_free_tree(*tree);
  MEM_delete(tree);
}

TEST_F(NodeRemovalTest, IDUsers)
{
  for (const bool do_id_user : {false, true}) {
    bNodeTree *tree = node_tree_add_tree(nullptr, "Batch Removal", "GeometryNodeTree");
    bNode *group = node_add_node(nullptr, *tree, "GeometryNodeGroup"_ustr);
    bNode *object_info = node_add_node(nullptr, *tree, "GeometryNodeObjectInfo"_ustr);
    bNodeTree referenced_tree{};
    referenced_tree.id.us = 2;
    group->id = &referenced_tree.id;
    Object object{};
    object.id.us = 2;
    object_info->inputs.first()->default_value_typed<bNodeSocketValueObject>()->value = &object;
    nodes_remove(*tree, {group, object_info, group}, do_id_user);
    EXPECT_EQ(referenced_tree.id.us, do_id_user ? 1 : 2);
    EXPECT_EQ(object.id.us, do_id_user ? 1 : 2);
    node_tree_free_tree(*tree);
    MEM_delete(tree);
  }
}

TEST_F(NodeDeduplicationTest, UsesCanonicalSources)
{
  bNodeTree *source = node_tree_add_tree(nullptr, "Source", "ShaderNodeTree");
  bNodeTree *destination = node_tree_add_tree(nullptr, "Destination", "ShaderNodeTree");
  for (const int branch : IndexRange(3)) {
    bNode *coordinates = node_add_node(nullptr, *source, "ShaderNodeTexCoord"_ustr);
    bNode *math = node_add_node(nullptr, *source, "ShaderNodeMath"_ustr);
    bNode *output = node_add_node(nullptr, *source, "ShaderNodeOutputAOV"_ustr);
    math->custom1 = NODE_MATH_MULTIPLY;
    bNodeSocket *math_input = math->inputs.first();
    math_input->next->default_value_typed<bNodeSocketValueFloat>()->value = branch == 2 ? 3.0f :
                                                                                          2.0f;
    node_add_link(*source, *coordinates, *coordinates->outputs.first(), *math, *math_input);
    node_add_link(*source, *math, *math->outputs.first(), *output, *output->inputs.last());
  }
  for (bNodeLink &link : source->links) {
    link.flag |= NODE_LINK_VALID;
  }
  nodes::InlineShaderNodeTreeParams params;
  const bool success = nodes::inline_shader_node_tree(*source, *destination, params);
  EXPECT_TRUE(success);
  EXPECT_TRUE(params.r_error_messages.is_empty());
  destination->ensure_topology_cache();
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeTexCoord"_ustr).size(), 1);
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeMath"_ustr).size(), 2);
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeOutputAOV"_ustr).size(), 3);
  node_tree_free_tree(*source);
  node_tree_free_tree(*destination);
  MEM_delete(source);
  MEM_delete(destination);
}

TEST_F(NodeDeduplicationTest, BackgroundAndHoldoutNodes)
{
  auto test_node_type = [](const UString node_type) {
    bNodeTree *source = node_tree_add_tree(nullptr, "Source", "ShaderNodeTree");
    bNodeTree *destination = node_tree_add_tree(nullptr, "Destination", "ShaderNodeTree");
    bNode *first = node_add_node(nullptr, *source, node_type);
    bNode *second = node_add_node(nullptr, *source, node_type);
    bNode *add_shader = node_add_node(nullptr, *source, "ShaderNodeAddShader"_ustr);
    bNode *output = node_add_node(nullptr, *source, "ShaderNodeOutputMaterial"_ustr);
    node_add_link(
        *source, *first, *first->outputs.first(), *add_shader, *add_shader->inputs.first());
    node_add_link(*source,
                  *second,
                  *second->outputs.first(),
                  *add_shader,
                  *add_shader->inputs.first()->next);
    node_add_link(
        *source, *add_shader, *add_shader->outputs.first(), *output, *output->inputs.first());
    for (bNodeLink &link : source->links) {
      link.flag |= NODE_LINK_VALID;
    }
    nodes::InlineShaderNodeTreeParams params;
    EXPECT_TRUE(nodes::inline_shader_node_tree(*source, *destination, params));
    EXPECT_TRUE(params.r_error_messages.is_empty());
    destination->ensure_topology_cache();
    EXPECT_EQ(destination->nodes_by_type(node_type).size(), 1);
    node_tree_free_tree(*source);
    node_tree_free_tree(*destination);
    MEM_delete(source);
    MEM_delete(destination);
  };

  test_node_type("ShaderNodeBackground"_ustr);
  test_node_type("ShaderNodeHoldout"_ustr);
}

TEST_F(NodeDeduplicationTest, ShaderToRGBNodes)
{
  bNodeTree *source = node_tree_add_tree(nullptr, "Source", "ShaderNodeTree");
  bNodeTree *destination = node_tree_add_tree(nullptr, "Destination", "ShaderNodeTree");
  bNode *diffuse = node_add_node(nullptr, *source, "ShaderNodeBsdfDiffuse"_ustr);
  auto add_branch = [&]() {
    bNode *shader_to_rgb = node_add_node(nullptr, *source, "ShaderNodeShaderToRGB"_ustr);
    bNode *output = node_add_node(nullptr, *source, "ShaderNodeOutputAOV"_ustr);
    node_add_link(*source,
                  *diffuse,
                  *diffuse->outputs.first(),
                  *shader_to_rgb,
                  *shader_to_rgb->inputs.first());
    node_add_link(
        *source, *shader_to_rgb, *shader_to_rgb->outputs.first(), *output, *output->inputs.last());
  };
  add_branch();
  add_branch();
  for (bNodeLink &link : source->links) {
    link.flag |= NODE_LINK_VALID;
  }
  nodes::InlineShaderNodeTreeParams params;
  ASSERT_TRUE(nodes::inline_shader_node_tree(*source, *destination, params));
  EXPECT_TRUE(params.r_error_messages.is_empty());
  destination->ensure_topology_cache();
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeBsdfDiffuse"_ustr).size(), 1);
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeShaderToRGB"_ustr).size(), 1);
  EXPECT_EQ(destination->nodes_by_type("ShaderNodeOutputAOV"_ustr).size(), 2);
  node_tree_free_tree(*source);
  node_tree_free_tree(*destination);
  MEM_delete(source);
  MEM_delete(destination);
}

template<typename StorageT> static StorageT &storage_of(bNode &node)
{
  return *static_cast<StorageT *>(node.storage);
}

/**
 * Adds two nodes of the given type, each linked to its own AOV output, and returns the number of
 * nodes of that type that remain after inlining.
 */
static int64_t count_nodes_after_deduplication(
    const UString node_type, const FunctionRef<void(bNode &node_a, bNode &node_b)> configure)
{
  bNodeTree *source = node_tree_add_tree(nullptr, "Source", "ShaderNodeTree");
  bNodeTree *destination = node_tree_add_tree(nullptr, "Destination", "ShaderNodeTree");
  bNode *node_a = node_add_node(nullptr, *source, node_type);
  bNode *node_b = node_add_node(nullptr, *source, node_type);
  configure(*node_a, *node_b);
  for (bNode *node : {node_a, node_b}) {
    bNode *output = node_add_node(nullptr, *source, "ShaderNodeOutputAOV"_ustr);
    node_add_link(*source, *node, *node->outputs.first(), *output, *output->inputs.first());
  }
  for (bNodeLink &link : source->links) {
    link.flag |= NODE_LINK_VALID;
  }
  nodes::InlineShaderNodeTreeParams params;
  EXPECT_TRUE(nodes::inline_shader_node_tree(*source, *destination, params));
  EXPECT_TRUE(params.r_error_messages.is_empty());
  destination->ensure_topology_cache();
  const int64_t count = destination->nodes_by_type(node_type).size();
  node_tree_free_tree(*source);
  node_tree_free_tree(*destination);
  MEM_delete(source);
  MEM_delete(destination);
  return count;
}

TEST_F(NodeDeduplicationTest, AttributeNodes)
{
  const UString type = "ShaderNodeAttribute"_ustr;
  EXPECT_EQ(
      count_nodes_after_deduplication(type,
                                      [](bNode &a, bNode &b) {
                                        STRNCPY(storage_of<NodeShaderAttribute>(a).name, "attr");
                                        STRNCPY(storage_of<NodeShaderAttribute>(b).name, "attr");
                                      }),
      1);
  EXPECT_EQ(
      count_nodes_after_deduplication(type,
                                      [](bNode &a, bNode &b) {
                                        STRNCPY(storage_of<NodeShaderAttribute>(a).name, "attr");
                                        STRNCPY(storage_of<NodeShaderAttribute>(b).name, "other");
                                      }),
      2);
  EXPECT_EQ(count_nodes_after_deduplication(
                type,
                [](bNode & /*a*/, bNode &b) {
                  storage_of<NodeShaderAttribute>(b).type = SHD_ATTRIBUTE_OBJECT;
                }),
            2);
}

TEST_F(NodeDeduplicationTest, UVMapNodes)
{
  const UString type = "ShaderNodeUVMap"_ustr;
  EXPECT_EQ(count_nodes_after_deduplication(type,
                                            [](bNode &a, bNode &b) {
                                              STRNCPY(storage_of<NodeShaderUVMap>(a).uv_map, "UV");
                                              STRNCPY(storage_of<NodeShaderUVMap>(b).uv_map, "UV");
                                            }),
            1);
  EXPECT_EQ(count_nodes_after_deduplication(type,
                                            [](bNode &a, bNode &b) {
                                              STRNCPY(storage_of<NodeShaderUVMap>(a).uv_map, "UV");
                                              STRNCPY(storage_of<NodeShaderUVMap>(b).uv_map,
                                                      "Other");
                                            }),
            2);
  /* The "From Instancer" option is stored in `custom1`. */
  EXPECT_EQ(count_nodes_after_deduplication(type, [](bNode & /*a*/, bNode &b) { b.custom1 = 1; }),
            2);
}

TEST_F(NodeDeduplicationTest, ColorAttributeNodes)
{
  const UString type = "ShaderNodeVertexColor"_ustr;
  EXPECT_EQ(count_nodes_after_deduplication(
                type,
                [](bNode &a, bNode &b) {
                  STRNCPY(storage_of<NodeShaderVertexColor>(a).layer_name, "Col");
                  STRNCPY(storage_of<NodeShaderVertexColor>(b).layer_name, "Col");
                }),
            1);
  EXPECT_EQ(count_nodes_after_deduplication(
                type,
                [](bNode &a, bNode &b) {
                  STRNCPY(storage_of<NodeShaderVertexColor>(a).layer_name, "Col");
                  STRNCPY(storage_of<NodeShaderVertexColor>(b).layer_name, "Other");
                }),
            2);
}

TEST_F(NodeDeduplicationTest, TangentNodes)
{
  const UString type = "ShaderNodeTangent"_ustr;
  EXPECT_EQ(count_nodes_after_deduplication(type, [](bNode & /*a*/, bNode & /*b*/) {}), 1);
  EXPECT_EQ(
      count_nodes_after_deduplication(type,
                                      [](bNode & /*a*/, bNode &b) {
                                        storage_of<NodeShaderTangent>(b).axis = SHD_TANGENT_AXIS_X;
                                      }),
      2);
  EXPECT_EQ(count_nodes_after_deduplication(
                type,
                [](bNode & /*a*/, bNode &b) {
                  storage_of<NodeShaderTangent>(b).direction_type = SHD_TANGENT_UVMAP;
                }),
            2);
  EXPECT_EQ(count_nodes_after_deduplication(
                type,
                [](bNode &a, bNode &b) {
                  storage_of<NodeShaderTangent>(a).direction_type = SHD_TANGENT_UVMAP;
                  storage_of<NodeShaderTangent>(b).direction_type = SHD_TANGENT_UVMAP;
                  STRNCPY(storage_of<NodeShaderTangent>(b).uv_map, "Other");
                }),
            2);
}

TEST(NodeDeduplicationHash, FloatSocketIgnoresMetadataAndSignedZero)
{
  bNodeSocketValueFloat value_a{};
  bNodeSocketValueFloat value_b{};
  value_a.value = 0.0f;
  value_b.value = -0.0f;
  value_b.min = 10.0f;
  value_b.max = 20.0f;
  bNodeSocket socket_a{};
  bNodeSocket socket_b{};
  socket_a.type = socket_b.type = SOCK_FLOAT;
  socket_a.default_value = &value_a;
  socket_b.default_value = &value_b;
  ASSERT_TRUE(socket_default_value_equal(socket_a, socket_b));
  EXPECT_EQ(socket_default_value_hash(socket_a), socket_default_value_hash(socket_b));
  value_b.value = 1.0f;
  EXPECT_NE(socket_default_value_hash(socket_a), socket_default_value_hash(socket_b));
}

TEST(NodeDeduplicationHash, VectorSocketIgnoresUnusedComponents)
{
  bNodeSocketValueVector value_a{};
  bNodeSocketValueVector value_b{};
  value_a.dimensions = value_b.dimensions = 2;
  value_b.value[0] = -0.0f;
  value_b.value[2] = 42.0f;
  bNodeSocket socket_a{};
  bNodeSocket socket_b{};
  socket_a.type = socket_b.type = SOCK_VECTOR;
  socket_a.default_value = &value_a;
  socket_b.default_value = &value_b;
  ASSERT_TRUE(socket_default_value_equal(socket_a, socket_b));
  EXPECT_EQ(socket_default_value_hash(socket_a), socket_default_value_hash(socket_b));
  value_b.dimensions = 3;
  EXPECT_NE(socket_default_value_hash(socket_a), socket_default_value_hash(socket_b));
}

TEST(NodeDeduplicationHash, StorageOfUnknownTypeIsNotEqual)
{
  bNode node_a{};
  bNode node_b{};
  ASSERT_TRUE(node_storage_equal(node_a, node_b));
  EXPECT_EQ(node_storage_hash(node_a), node_storage_hash(node_b));
  node_a.storage = MEM_new<NodeInputInt>(__func__);
  node_b.storage = MEM_new<NodeInputInt>(__func__);
  static_cast<NodeInputInt *>(node_a.storage)->integer = 42;
  static_cast<NodeInputInt *>(node_b.storage)->integer = 42;
  /* Identical contents, but no storage comparison is implemented for this node type. */
  EXPECT_FALSE(node_storage_equal(node_a, node_b));
  MEM_delete(static_cast<NodeInputInt *>(node_a.storage));
  MEM_delete(static_cast<NodeInputInt *>(node_b.storage));
}

}  // namespace blender::bke::tests
