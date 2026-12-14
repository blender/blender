/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include <string>

#include "BLI_assert.hh"
#include "BLI_math_euler.hh"
#include "BLI_math_vector_types.hh"

#include "DNA_node_types.h"

#include "BKE_node.hh"
#include "BKE_node_runtime.hh"

#include "NOD_geometry_nodes_bundle.hh"

#include "COM_operation.hh"
#include "COM_result.hh"
#include "COM_single_value_node_input_operation.hh"
#include "COM_utilities.hh"

namespace blender::compositor {

const StringRef SingleValueNodeInputOperation::output_identifier_ = StringRef("Output");

SingleValueNodeInputOperation::SingleValueNodeInputOperation(Context &context,
                                                             const bNodeSocket &input_socket,
                                                             const ComputeContext &compute_context)
    : Operation(context), input_socket_(input_socket), compute_context_(compute_context)
{
  this->populate_result(get_node_socket_result_type(&input_socket));
}

void SingleValueNodeInputOperation::execute()
{
  Result &result = this->get_result();
  result.allocate_single_value();

  switch (input_socket_.type) {
    case SOCK_FLOAT: {
      const float value = input_socket_.default_value_typed<bNodeSocketValueFloat>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_INT: {
      const int value = input_socket_.default_value_typed<bNodeSocketValueInt>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_BOOLEAN: {
      const bool value = input_socket_.default_value_typed<bNodeSocketValueBoolean>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_VECTOR: {
      switch (input_socket_.default_value_typed<bNodeSocketValueVector>()->dimensions) {
        case 2: {
          const float2 value = input_socket_.default_value_typed<bNodeSocketValueVector>()->value;
          result.set_single_value(value);
          break;
        }
        case 3: {
          const float3 value = input_socket_.default_value_typed<bNodeSocketValueVector>()->value;
          result.set_single_value(value);
          break;
        }
        case 4: {
          const float4 value = input_socket_.default_value_typed<bNodeSocketValueVector>()->value;
          result.set_single_value(value);
          break;
        }
        default:
          BLI_assert_unreachable();
          break;
      }
      break;
    }
    case SOCK_INT_VECTOR: {
      switch (input_socket_.default_value_typed<bNodeSocketValueIntVector>()->dimensions) {
        case 2: {
          const int2 value = input_socket_.default_value_typed<bNodeSocketValueIntVector>()->value;
          result.set_single_value(value);
          break;
        }
        case 3: {
          const int3 value = input_socket_.default_value_typed<bNodeSocketValueIntVector>()->value;
          result.set_single_value(value);
          break;
        }
        default:
          BLI_assert_unreachable();
          break;
      }
      break;
    }
    case SOCK_RGBA: {
      const Color value = input_socket_.default_value_typed<bNodeSocketValueRGBA>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_MATRIX: {
      result.set_single_value(float4x4::identity());
      break;
    }
    case SOCK_MENU: {
      const int32_t value = input_socket_.default_value_typed<bNodeSocketValueMenu>()->value;
      result.set_single_value(nodes::MenuValue(value));
      break;
    }
    case SOCK_STRING: {
      const std::string value = input_socket_.default_value_typed<bNodeSocketValueString>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_ROTATION: {
      const bNodeSocketValueRotation *rotation =
          input_socket_.default_value_typed<bNodeSocketValueRotation>();
      const math::EulerXYZ euler(float3(rotation->value_euler));
      const math::Quaternion value = math::to_quaternion(euler);
      result.set_single_value(value);
      break;
    }
    case SOCK_OBJECT: {
      Object *value = input_socket_.default_value_typed<bNodeSocketValueObject>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_IMAGE: {
      Image *value = input_socket_.default_value_typed<bNodeSocketValueImage>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_FONT: {
      VFont *value = input_socket_.default_value_typed<bNodeSocketValueFont>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_SCENE: {
      Scene *value = input_socket_.default_value_typed<bNodeSocketValueScene>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_TEXT_ID: {
      Text *value = input_socket_.default_value_typed<bNodeSocketValueText>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_MASK: {
      Mask *value = input_socket_.default_value_typed<bNodeSocketValueMask>()->value;
      result.set_single_value(value);
      break;
    }
    case SOCK_BUNDLE: {
      result.set_single_value(nodes::Bundle::create());
      break;
    }
    case SOCK_CLOSURE: {
      result.set_single_value(Closure::create_builtin(
          *input_socket_.default_value_typed<bNodeSocketValueClosure>(), compute_context_));
      break;
    }
    case SOCK_CUSTOM:
    case SOCK_DYNAMIC:
      /* An undefined socket, its value does not matter. */
      break;
    default:
      break;
  }
}

Result &SingleValueNodeInputOperation::get_result()
{
  return Operation::get_result(output_identifier_);
}

void SingleValueNodeInputOperation::populate_result(const ResultType type)
{
  Operation::populate_result(output_identifier_, type);
}

}  // namespace blender::compositor
