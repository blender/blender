/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/**
 * Compile shader files as C++ inside one compilation unit to lint syntax and get IDE integration.
 */

#include "compositor_downsampled_gaussian_downsample.bsl.hh"  /* IWYU pragma: export */
#include "compositor_downsampled_gaussian_filter.bsl.hh"      /* IWYU pragma: export */
#include "compositor_downsampled_gaussian_reconstruct.bsl.hh" /* IWYU pragma: export */

#include "gpu_shader_compositor_alpha_over.bsl.hh"            /* IWYU pragma: export */
#include "gpu_shader_compositor_bright_contrast.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_channel_matte.bsl.hh"         /* IWYU pragma: export */
#include "gpu_shader_compositor_chroma_matte.bsl.hh"          /* IWYU pragma: export */
#include "gpu_shader_compositor_code_generation.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_color_balance.bsl.hh"         /* IWYU pragma: export */
#include "gpu_shader_compositor_color_correction.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_color_matte.bsl.hh"           /* IWYU pragma: export */
#include "gpu_shader_compositor_color_spill.bsl.hh"           /* IWYU pragma: export */
#include "gpu_shader_compositor_color_to_luminance.bsl.hh"    /* IWYU pragma: export */
#include "gpu_shader_compositor_convert_alpha.bsl.hh"         /* IWYU pragma: export */
#include "gpu_shader_compositor_difference_matte.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_distance_matte.bsl.hh"        /* IWYU pragma: export */
#include "gpu_shader_compositor_exposure.bsl.hh"              /* IWYU pragma: export */
#include "gpu_shader_compositor_hue_correct.bsl.hh"           /* IWYU pragma: export */
#include "gpu_shader_compositor_hue_saturation_value.bsl.hh"  /* IWYU pragma: export */
#include "gpu_shader_compositor_image_diagonals.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_implicit_conversion.bsl.hh"   /* IWYU pragma: export */
#include "gpu_shader_compositor_invert.bsl.hh"                /* IWYU pragma: export */
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"     /* IWYU pragma: export */
#include "gpu_shader_compositor_luminance_matte.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_map_value.bsl.hh"             /* IWYU pragma: export */
#include "gpu_shader_compositor_motion_blur_lib.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_posterize.bsl.hh"             /* IWYU pragma: export */
#include "gpu_shader_compositor_separate_combine.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_set_alpha.bsl.hh"             /* IWYU pragma: export */
#include "gpu_shader_compositor_set_value.bsl.hh"             /* IWYU pragma: export */
#include "gpu_shader_compositor_store_output.bsl.hh"          /* IWYU pragma: export */
#include "gpu_shader_compositor_summed_area_table_lib.bsl.hh" /* IWYU pragma: export */
#include "gpu_shader_compositor_texture_utilities.bsl.hh"     /* IWYU pragma: export */
#include "gpu_shader_compositor_type_conversion.bsl.hh"       /* IWYU pragma: export */

#include "gpu_shader_function_combine_matrix.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_function_invert_matrix.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_function_matrix_determinant.bsl.hh"  /* IWYU pragma: export */
#include "gpu_shader_function_matrix_multiply.bsl.hh"     /* IWYU pragma: export */
#include "gpu_shader_function_project_point.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_function_separate_matrix.bsl.hh"     /* IWYU pragma: export */
#include "gpu_shader_function_transform_direction.bsl.hh" /* IWYU pragma: export */
#include "gpu_shader_function_transform_point.bsl.hh"     /* IWYU pragma: export */
#include "gpu_shader_function_transpose_matrix.bsl.hh"    /* IWYU pragma: export */

void main() {}
