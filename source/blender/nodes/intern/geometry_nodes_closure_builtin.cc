/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup nodes
 */

#include "BLI_color_types.hh"
#include "BLI_math_vector_types.hh"

#include "BKE_colorband.hh"
#include "BKE_colortools.hh"
#include "BKE_node_socket_value.hh"

#include "DNA_node_types.h"

#include "NOD_geometry_nodes_closure.hh"
#include "NOD_geometry_nodes_closure_builtin.hh"

namespace blender::nodes {

using bke::SocketValueVariant;

class ClosureMultiFunctionForFloatCurve : public mf::MultiFunction {
 private:
  std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping_;

 public:
  ClosureMultiFunctionForFloatCurve(
      std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping)
      : curve_mapping_(std::move(curve_mapping))
  {
    static const mf::Signature signature = []() {
      mf::Signature signature;
      mf::SignatureBuilder builder{"Float Curve Closure", signature};
      builder.single_input<float>("Input");
      builder.single_output<float>("Output");
      return signature;
    }();
    this->set_signature(&signature);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    const VArray<float> &inputs = params.readonly_single_input<float>(0, "Input");
    MutableSpan<float> outputs = params.uninitialized_single_output<float>(1, "Output");

    mask.foreach_index([&](const int64_t i) {
      outputs[i] = BKE_curvemapping_evaluateF(curve_mapping_.get(), 0, inputs[i]);
    });
  }

  void hash_unique(UniqueHashBytes &hash) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(curve_mapping_.get());
  }
};

class ClosureMultiFunctionForVectorCurves : public mf::MultiFunction {
 private:
  std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping_;

 public:
  ClosureMultiFunctionForVectorCurves(
      std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping)
      : curve_mapping_(std::move(curve_mapping))
  {
    static const mf::Signature signature = []() {
      mf::Signature signature;
      mf::SignatureBuilder builder{"Vector Curves Closure", signature};
      builder.single_input<float3>("Input");
      builder.single_output<float3>("Output");
      return signature;
    }();
    this->set_signature(&signature);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    const VArray<float3> &inputs = params.readonly_single_input<float3>(0, "Input");
    MutableSpan<float3> outputs = params.uninitialized_single_output<float3>(1, "Output");

    mask.foreach_index([&](const int64_t i) {
      BKE_curvemapping_evaluate3F(curve_mapping_.get(), outputs[i], inputs[i]);
    });
  }

  void hash_unique(UniqueHashBytes &hash) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(curve_mapping_.get());
  }
};

class ClosureMultiFunctionForRGBCurves : public mf::MultiFunction {
 private:
  std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping_;

 public:
  ClosureMultiFunctionForRGBCurves(
      std::unique_ptr<CurveMapping, CurveMappingDeleter> curve_mapping)
      : curve_mapping_(std::move(curve_mapping))
  {
    static const mf::Signature signature = []() {
      mf::Signature signature;
      mf::SignatureBuilder builder{"RGB Curves Closure", signature};
      builder.single_input<ColorGeometry4f>("Input");
      builder.single_output<ColorGeometry4f>("Output");
      return signature;
    }();
    this->set_signature(&signature);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    const VArray<ColorGeometry4f> &inputs = params.readonly_single_input<ColorGeometry4f>(0,
                                                                                          "Input");
    MutableSpan<ColorGeometry4f> outputs = params.uninitialized_single_output<ColorGeometry4f>(
        1, "Output");

    mask.foreach_index([&](const int64_t i) {
      BKE_curvemapping_evaluateRGBF(curve_mapping_.get(), outputs[i], inputs[i]);
      outputs[i].a = inputs[i].a;
    });
  }

  void hash_unique(UniqueHashBytes &hash) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(curve_mapping_.get());
  }
};

class ClosureMultiFunctionForColorRamp : public mf::MultiFunction {
 private:
  std::unique_ptr<ColorBand, ColorRampDeleter> color_ramp_;

 public:
  ClosureMultiFunctionForColorRamp(std::unique_ptr<ColorBand, ColorRampDeleter> color_ramp)
      : color_ramp_(std::move(color_ramp))
  {
    static const mf::Signature signature = []() {
      mf::Signature signature;
      mf::SignatureBuilder builder{"Color Ramp Closure", signature};
      builder.single_input<float>("Input");
      builder.single_output<ColorGeometry4f>("Output");
      return signature;
    }();
    this->set_signature(&signature);
  }

  void call(const IndexMask &mask, mf::Params params, mf::Context /*context*/) const override
  {
    const VArray<float> &inputs = params.readonly_single_input<float>(0, "Input");
    MutableSpan<ColorGeometry4f> outputs = params.uninitialized_single_output<ColorGeometry4f>(
        1, "Output");

    mask.foreach_index([&](const int64_t i) {
      BKE_colorband_evaluate(color_ramp_.get(), inputs[i], outputs[i]);
    });
  }

  void hash_unique(UniqueHashBytes &hash) const override
  {
    static constexpr int8_t id = 0;
    hash.add(&id);
    hash.add(color_ramp_.get());
  }
};

/**
 * Makes a copy of the #CurveMapping to decouple the lifetime from the input.
 * This is important for closures that are stored for a longer period of time.
 */
static std::unique_ptr<CurveMapping, CurveMappingDeleter> copy_curve_mapping(
    const CurveMapping &curve_mapping)
{
  CurveMapping *copy = BKE_curvemapping_copy(&curve_mapping);
  BKE_curvemapping_init(copy);
  return std::unique_ptr<CurveMapping, CurveMappingDeleter>(copy);
}

static std::unique_ptr<ColorBand, ColorRampDeleter> copy_color_ramp(const ColorBand &color_ramp)
{
  return std::unique_ptr<ColorBand, ColorRampDeleter>(BKE_colorband_copy_or_null(&color_ramp));
}

ClosurePtr closure_from_float_curve_mapping(const CurveMapping &curve_mapping)
{
  return Closure::from_multi_function(
      ClosureSignature::from_builtin(ClosureSocketValueType::FloatCurve),
      std::make_shared<ClosureMultiFunctionForFloatCurve>(copy_curve_mapping(curve_mapping)),
      {SocketValueVariant(0.0f)},
      std::nullopt,
      {},
      {});
}

ClosurePtr closure_from_vector_curves_mapping(const CurveMapping &curve_mapping)
{
  return Closure::from_multi_function(
      ClosureSignature::from_builtin(ClosureSocketValueType::VectorCurves),
      std::make_shared<ClosureMultiFunctionForVectorCurves>(copy_curve_mapping(curve_mapping)),
      {SocketValueVariant(float3(0.0f))},
      std::nullopt,
      {},
      {});
}

ClosurePtr closure_from_rgb_curves_mapping(const CurveMapping &curve_mapping)
{
  return Closure::from_multi_function(
      ClosureSignature::from_builtin(ClosureSocketValueType::RGBCurves),
      std::make_shared<ClosureMultiFunctionForRGBCurves>(copy_curve_mapping(curve_mapping)),
      {SocketValueVariant(ColorGeometry4f(0.0f, 0.0f, 0.0f, 0.0f))},
      std::nullopt,
      {},
      {});
}

ClosurePtr closure_from_color_ramp(const ColorBand &color_ramp)
{
  return Closure::from_multi_function(
      ClosureSignature::from_builtin(ClosureSocketValueType::ColorRamp),
      std::make_shared<ClosureMultiFunctionForColorRamp>(copy_color_ramp(color_ramp)),
      {SocketValueVariant(0.0f)},
      std::nullopt,
      {},
      {});
}

}  // namespace blender::nodes
