/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include <fmt/format.h>

#  include "DNA_brush_types.h"

#  include "BLI_listbase.hh"
#  include "BLI_math_color_c.hh"

#  include "BKE_library.hh"
#  include "BKE_paint.hh"
#  include "BKE_report.hh"

namespace blender {

static PaletteColor *rna_Palette_color_new(Palette *palette)
{
  if (!ID_IS_EDITABLE(palette) || ID_IS_OVERRIDE_LIBRARY(palette)) {
    return nullptr;
  }

  PaletteColor *color = BKE_palette_color_add(palette);
  return color;
}

static void rna_Palette_color_remove(Palette *palette, ReportList *reports, PointerRNA *color_ptr)
{
  if (!ID_IS_EDITABLE(palette) || ID_IS_OVERRIDE_LIBRARY(palette)) {
    return;
  }

  PaletteColor *color = static_cast<PaletteColor *>(color_ptr->data);

  if (BLI_findindex(&palette->colors, color) == -1) {
    BKE_reportf(
        reports, RPT_ERROR, "Palette '%s' does not contain color given", palette->id.name + 2);
    return;
  }

  BKE_palette_color_remove(palette, color);

  color_ptr->invalidate();
}

static void rna_Palette_color_clear(Palette *palette)
{
  if (!ID_IS_EDITABLE(palette) || ID_IS_OVERRIDE_LIBRARY(palette)) {
    return;
  }

  BKE_palette_clear(palette);
}

static void rna_PaletteColor_color_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  /* For forward compatibility. */
  PaletteColor *color = static_cast<PaletteColor *>(ptr->data);
  BKE_palette_color_sync_legacy(color);
}

static PointerRNA rna_Palette_active_color_get(PointerRNA *ptr)
{
  Palette *palette = static_cast<Palette *>(ptr->data);
  PaletteColor *color;

  color = static_cast<PaletteColor *>(BLI_findlink(&palette->colors, palette->active_color));

  if (color) {
    return RNA_pointer_create_with_parent(*ptr, RNA_PaletteColor, color);
  }

  return {};
}

static void rna_Palette_active_color_set(PointerRNA *ptr,
                                         PointerRNA value,
                                         ReportList * /*reports*/)
{
  Palette *palette = static_cast<Palette *>(ptr->data);
  const PaletteColor *color = static_cast<const PaletteColor *>(value.data);

  /* -1 is ok for an unset index */
  if (color == nullptr) {
    palette->active_color = -1;
  }
  else {
    palette->active_color = BLI_findindex(&palette->colors, color);
  }
}

static std::optional<std::string> rna_PaletteColor_path(const PointerRNA *ptr)
{
  const Palette *palette = reinterpret_cast<Palette *>(ptr->owner_id);
  if (palette == nullptr) {
    return std::nullopt;
  }
  const PaletteColor *color = static_cast<const PaletteColor *>(ptr->data);
  const int index = BLI_findindex(&palette->colors, color);
  if (index == -1) {
    return std::nullopt;
  }
  return fmt::format("colors[{}]", index);
}

}  // namespace blender

#else

namespace blender {

/* palette.colors */
static void rna_def_palettecolors(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("PaletteColors");
  rna::StructBuilder srna = rna::add_struct(brna, "PaletteColors");
  srna.sdna("Palette").label("Palette Splines").description("Collection of palette colors");

  rna::FunctionBuilder func = srna.add_function("new", "rna_Palette_color_new");
  func.description("Add a new color to the palette");
  func.add_pointer("color")
      .struct_type("PaletteColor")
      .label("")
      .description("The newly created color")
      .function_return();

  func = srna.add_function("remove", "rna_Palette_color_remove");
  func.description("Remove a color from the palette").use_reports();
  func.add_pointer("color")
      .struct_type("PaletteColor")
      .label("")
      .description("The color to remove")
      .never_null()
      .required()
      .rna_pointer_ref();

  func = srna.add_function("clear", "rna_Palette_color_clear");
  func.description("Remove all colors from the palette");

  srna.add_pointer("active")
      .struct_type("PaletteColor")
      .funcs("rna_Palette_active_color_get", "rna_Palette_active_color_set")
      .editable()
      .label("Active Palette Color");
}

static void rna_def_palettecolor(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PaletteColor");
  srna.path_func("rna_PaletteColor_path").label("Palette Color");

  srna.add_float_array("color", 3, PROP_COLOR)
      .range(0.0, 1.0)
      .sdna("color")
      .library_editable()
      .label("Color")
      .update(NC_SCENE | ND_TOOLSETTINGS, "rna_PaletteColor_color_update");

  srna.add_float("strength")
      .range(0.0, 1.0)
      .sdna("value")
      .label("Value")
      .update(NC_SCENE | ND_TOOLSETTINGS);

  srna.add_float("weight").range(0.0, 1.0).sdna("value").label("Weight").update(NC_SCENE |
                                                                                ND_TOOLSETTINGS);
}

static void rna_def_palette(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "Palette", "ID");
  srna.label("Palette").icon(ICON_COLOR);

  prop = srna.add_collection("colors").struct_type("PaletteColor");
  rna_def_palettecolors(brna, prop);
}

void RNA_def_palette(BlenderRNA *brna)
{
  /* *** Non-Animated *** */
  RNA_define_animate_sdna(false);
  rna_def_palettecolor(brna);
  rna_def_palette(brna);
  RNA_define_animate_sdna(true);
}

}  // namespace blender

#endif
