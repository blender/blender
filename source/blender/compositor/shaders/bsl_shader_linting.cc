/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/**
 * Compile shader files as C++ inside one compilation unit to lint syntax and get IDE integration.
 */

#include "compositor_bilateral_blur.bsl.hh"           /* IWYU pragma: export */
#include "compositor_bokeh_blur.bsl.hh"               /* IWYU pragma: export */
#include "compositor_bokeh_blur_variable_size.bsl.hh" /* IWYU pragma: export */
#include "compositor_bokeh_image.bsl.hh"              /* IWYU pragma: export */
#include "compositor_box_mask.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_compute_preview.bsl.hh"          /* IWYU pragma: export */
// #include "compositor_convert.glsl"
#include "compositor_crop_alpha.bsl.hh"                           /* IWYU pragma: export */
#include "compositor_crop_image.bsl.hh"                           /* IWYU pragma: export */
#include "compositor_cryptomatte_image.bsl.hh"                    /* IWYU pragma: export */
#include "compositor_cryptomatte_matte.bsl.hh"                    /* IWYU pragma: export */
#include "compositor_cryptomatte_pick.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_defocus_blur.bsl.hh"                         /* IWYU pragma: export */
#include "compositor_defocus_radius_from_depth.bsl.hh"            /* IWYU pragma: export */
#include "compositor_defocus_radius_from_scale.bsl.hh"            /* IWYU pragma: export */
#include "compositor_deriche_gaussian_blur.bsl.hh"                /* IWYU pragma: export */
#include "compositor_deriche_gaussian_blur_sum.bsl.hh"            /* IWYU pragma: export */
#include "compositor_despeckle.bsl.hh"                            /* IWYU pragma: export */
#include "compositor_directional_blur.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_displace.bsl.hh"                             /* IWYU pragma: export */
#include "compositor_displace_anisotropic.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_double_edge_mask_compute_boundary.bsl.hh"    /* IWYU pragma: export */
#include "compositor_double_edge_mask_compute_gradient.bsl.hh"    /* IWYU pragma: export */
#include "compositor_downsampled_gaussian_downsample.bsl.hh"      /* IWYU pragma: export */
#include "compositor_downsampled_gaussian_filter.bsl.hh"          /* IWYU pragma: export */
#include "compositor_downsampled_gaussian_reconstruct.bsl.hh"     /* IWYU pragma: export */
#include "compositor_ellipse_mask.bsl.hh"                         /* IWYU pragma: export */
#include "compositor_filter.bsl.hh"                               /* IWYU pragma: export */
#include "compositor_filter_edge.bsl.hh"                          /* IWYU pragma: export */
#include "compositor_flip.bsl.hh"                                 /* IWYU pragma: export */
#include "compositor_gamma_correct.bsl.hh"                        /* IWYU pragma: export */
#include "compositor_glare_bloom_downsample.bsl.hh"               /* IWYU pragma: export */
#include "compositor_glare_bloom_upsample.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_glare_ghost_accumulate.bsl.hh"               /* IWYU pragma: export */
#include "compositor_glare_ghost_base.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_glare_highlights.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_glare_kernel_downsample.bsl.hh"              /* IWYU pragma: export */
#include "compositor_glare_mix.bsl.hh"                            /* IWYU pragma: export */
#include "compositor_glare_simple_star_anti_diagonal_pass.bsl.hh" /* IWYU pragma: export */
#include "compositor_glare_simple_star_diagonal_pass.bsl.hh"      /* IWYU pragma: export */
#include "compositor_glare_simple_star_horizontal_pass.bsl.hh"    /* IWYU pragma: export */
#include "compositor_glare_simple_star_vertical_pass.bsl.hh"      /* IWYU pragma: export */
#include "compositor_glare_streaks_accumulate.bsl.hh"             /* IWYU pragma: export */
#include "compositor_glare_streaks_filter.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_glare_sun_beams.bsl.hh"                      /* IWYU pragma: export */
#include "compositor_glare_write_glare_output.bsl.hh"             /* IWYU pragma: export */
#include "compositor_glare_write_highlights_output.bsl.hh"        /* IWYU pragma: export */
#include "compositor_id_mask.bsl.hh"                              /* IWYU pragma: export */
#include "compositor_image_coordinates_normalized.bsl.hh"         /* IWYU pragma: export */
#include "compositor_image_coordinates_pixel.bsl.hh"              /* IWYU pragma: export */
#include "compositor_image_coordinates_uniform.bsl.hh"            /* IWYU pragma: export */
#include "compositor_inpaint_compute_boundary.bsl.hh"             /* IWYU pragma: export */
#include "compositor_inpaint_compute_region.bsl.hh"               /* IWYU pragma: export */
#include "compositor_inpaint_fill_region.bsl.hh"                  /* IWYU pragma: export */
#include "compositor_jump_flooding.bsl.hh"                        /* IWYU pragma: export */
#include "compositor_keying_compute_image.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_keying_compute_matte.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_keying_extract_chroma.bsl.hh"                /* IWYU pragma: export */
#include "compositor_keying_replace_chroma.bsl.hh"                /* IWYU pragma: export */
#include "compositor_keying_screen.bsl.hh"                        /* IWYU pragma: export */
#include "compositor_keying_tweak_matte.bsl.hh"                   /* IWYU pragma: export */
#include "compositor_kuwahara_anisotropic.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_kuwahara_anisotropic_compute_structure_tensor.bsl.hh" /* IWYU pragma: export */
#include "compositor_kuwahara_classic.bsl.hh"                       /* IWYU pragma: export */
#include "compositor_lens_distortion_horizontal.bsl.hh"             /* IWYU pragma: export */
#include "compositor_lens_distortion_radial.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_map_uv.bsl.hh"                                 /* IWYU pragma: export */
#include "compositor_map_uv_anisotropic.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_mask_to_sdf_compute_boundary.bsl.hh"           /* IWYU pragma: export */
#include "compositor_mask_to_sdf_compute_distance.bsl.hh"           /* IWYU pragma: export */
#include "compositor_morphological_blur.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_morphological_distance.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_morphological_distance_feather.bsl.hh"         /* IWYU pragma: export */
#include "compositor_morphological_distance_threshold.bsl.hh"       /* IWYU pragma: export */
#include "compositor_morphological_distance_threshold_seeds.bsl.hh" /* IWYU pragma: export */
#include "compositor_morphological_step.bsl.hh"                     /* IWYU pragma: export */
#include "compositor_motion_blur.bsl.hh"                            /* IWYU pragma: export */
#include "compositor_motion_blur_max_velocity_dilate.bsl.hh"        /* IWYU pragma: export */
#include "compositor_movie_distortion.bsl.hh"                       /* IWYU pragma: export */
#include "compositor_normalize.bsl.hh"                              /* IWYU pragma: export */
// #include "compositor_ocio_processor.glsl"
#include "compositor_pad.bsl.hh"                             /* IWYU pragma: export */
#include "compositor_parallel_reduction.bsl.hh"              /* IWYU pragma: export */
#include "compositor_pixelate.bsl.hh"                        /* IWYU pragma: export */
#include "compositor_plane_deform.bsl.hh"                    /* IWYU pragma: export */
#include "compositor_plane_deform_anisotropic.bsl.hh"        /* IWYU pragma: export */
#include "compositor_plane_deform_mask.bsl.hh"               /* IWYU pragma: export */
#include "compositor_plane_deform_motion_blur.bsl.hh"        /* IWYU pragma: export */
#include "compositor_plane_deform_motion_blur_mask.bsl.hh"   /* IWYU pragma: export */
#include "compositor_premultiply_alpha.bsl.hh"               /* IWYU pragma: export */
#include "compositor_realize_on_domain.bsl.hh"               /* IWYU pragma: export */
#include "compositor_relative_to_pixel_float.bsl.hh"         /* IWYU pragma: export */
#include "compositor_relative_to_pixel_per_dimension.bsl.hh" /* IWYU pragma: export */
#include "compositor_relative_to_pixel_vector.bsl.hh"        /* IWYU pragma: export */
#include "compositor_sample_pixel.bsl.hh"                    /* IWYU pragma: export */
#include "compositor_scale_variable.bsl.hh"                  /* IWYU pragma: export */
// #include "compositor_shader_operation.glsl"
// #include "compositor_smaa_blending_weight_calculation.glsl"
// #include "compositor_smaa_edge_detection.glsl"
// #include "compositor_smaa_neighborhood_blending.glsl"
#include "compositor_split.bsl.hh"                                     /* IWYU pragma: export */
#include "compositor_summed_area_table_compute_complete_blocks.bsl.hh" /* IWYU pragma: export */
#include "compositor_summed_area_table_compute_complete_x_prologues.bsl.hh" /* IWYU pragma: export */
#include "compositor_summed_area_table_compute_complete_y_prologues.bsl.hh" /* IWYU pragma: export */
#include "compositor_summed_area_table_compute_incomplete_prologues.bsl.hh" /* IWYU pragma: export */
#include "compositor_symmetric_blur.bsl.hh"                         /* IWYU pragma: export */
#include "compositor_symmetric_blur_variable_size.bsl.hh"           /* IWYU pragma: export */
#include "compositor_symmetric_separable_blur.bsl.hh"               /* IWYU pragma: export */
#include "compositor_symmetric_separable_blur_variable_size.bsl.hh" /* IWYU pragma: export */
#include "compositor_tone_map_photoreceptor.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_tone_map_simple.bsl.hh"                        /* IWYU pragma: export */
#include "compositor_translate_wrapped.bsl.hh"                      /* IWYU pragma: export */
#include "compositor_van_vliet_gaussian_blur.bsl.hh"                /* IWYU pragma: export */
#include "compositor_van_vliet_gaussian_blur_sum.bsl.hh"            /* IWYU pragma: export */
#include "compositor_write_output.bsl.hh"                           /* IWYU pragma: export */
#include "compositor_z_combine_compute_mask.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_z_combine_from_mask_depth.bsl.hh"              /* IWYU pragma: export */
#include "compositor_z_combine_from_mask_image.bsl.hh"              /* IWYU pragma: export */
#include "compositor_z_combine_simple_depth.bsl.hh"                 /* IWYU pragma: export */
#include "compositor_z_combine_simple_image.bsl.hh"                 /* IWYU pragma: export */

#include "gpu_shader_compositor_alpha_over.bsl.hh"         /* IWYU pragma: export */
#include "gpu_shader_compositor_bright_contrast.bsl.hh"    /* IWYU pragma: export */
#include "gpu_shader_compositor_channel_matte.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_chroma_matte.bsl.hh"       /* IWYU pragma: export */
#include "gpu_shader_compositor_code_generation.bsl.hh"    /* IWYU pragma: export */
#include "gpu_shader_compositor_color_balance.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_color_correction.bsl.hh"   /* IWYU pragma: export */
#include "gpu_shader_compositor_color_matte.bsl.hh"        /* IWYU pragma: export */
#include "gpu_shader_compositor_color_spill.bsl.hh"        /* IWYU pragma: export */
#include "gpu_shader_compositor_color_to_luminance.bsl.hh" /* IWYU pragma: export */
#include "gpu_shader_compositor_convert_alpha.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_difference_matte.bsl.hh"   /* IWYU pragma: export */
#include "gpu_shader_compositor_distance_matte.bsl.hh"     /* IWYU pragma: export */
// #include "gpu_shader_compositor_eval.glsl"
#include "gpu_shader_compositor_exposure.bsl.hh"             /* IWYU pragma: export */
#include "gpu_shader_compositor_hue_correct.bsl.hh"          /* IWYU pragma: export */
#include "gpu_shader_compositor_hue_saturation_value.bsl.hh" /* IWYU pragma: export */
#include "gpu_shader_compositor_image_diagonals.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_implicit_conversion.bsl.hh"  /* IWYU pragma: export */
#include "gpu_shader_compositor_invert.bsl.hh"               /* IWYU pragma: export */
#include "gpu_shader_compositor_jump_flooding_lib.bsl.hh"    /* IWYU pragma: export */
#include "gpu_shader_compositor_luminance_matte.bsl.hh"      /* IWYU pragma: export */
#include "gpu_shader_compositor_map_value.bsl.hh"            /* IWYU pragma: export */
#include "gpu_shader_compositor_motion_blur_lib.bsl.hh"      /* IWYU pragma: export */
// #include "gpu_shader_compositor_nodetree_type.glsl"
// #include "gpu_shader_compositor_ocio_processor_lib.glsl"
#include "gpu_shader_compositor_posterize.bsl.hh"        /* IWYU pragma: export */
#include "gpu_shader_compositor_separate_combine.bsl.hh" /* IWYU pragma: export */
#include "gpu_shader_compositor_set_alpha.bsl.hh"        /* IWYU pragma: export */
#include "gpu_shader_compositor_set_value.bsl.hh"        /* IWYU pragma: export */
// #include "gpu_shader_compositor_store.glsl"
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
