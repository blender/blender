/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <climits>
#include <cstdlib>

#include "BLT_translation.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh"

#include "DNA_text_types.h"

#include "WM_types.hh"

#ifdef RNA_RUNTIME

#  include "BLI_listbase.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"

#  include "BKE_text.h"

#  include "ED_text.hh"

namespace blender {

static void rna_Text_filepath_get(PointerRNA *ptr, char *value)
{
  const Text *text = static_cast<const Text *>(ptr->data);

  if (text->filepath) {
    strcpy(value, text->filepath);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_Text_filepath_length(PointerRNA *ptr)
{
  const Text *text = static_cast<const Text *>(ptr->data);
  return (text->filepath) ? strlen(text->filepath) : 0;
}

static void rna_Text_filepath_set(PointerRNA *ptr, const char *value)
{
  Text *text = static_cast<Text *>(ptr->data);

  if (text->filepath) {
    MEM_delete(text->filepath);
  }

  if (value[0]) {
    text->filepath = BLI_strdup(value);
  }
  else {
    text->filepath = nullptr;
  }
}

static bool rna_Text_modified_get(PointerRNA *ptr)
{
  const Text *text = static_cast<const Text *>(ptr->data);
  return BKE_text_file_modified_check(text) != 0;
}

static int rna_Text_current_line_index_get(PointerRNA *ptr)
{
  const Text *text = static_cast<const Text *>(ptr->data);
  return BLI_findindex(&text->lines, text->curl);
}

static void rna_Text_current_line_index_set(PointerRNA *ptr, int value)
{
  Text *text = static_cast<Text *>(ptr->data);
  TextLine *line = static_cast<TextLine *>(BLI_findlink(&text->lines, value));
  if (line == nullptr) {
    line = text->lines.last();
  }
  text->curl = line;
  text->curc = 0;
}

static int rna_Text_select_end_line_index_get(PointerRNA *ptr)
{
  const Text *text = static_cast<Text *>(ptr->data);
  return BLI_findindex(&text->lines, text->sell);
}

static void rna_Text_select_end_line_index_set(PointerRNA *ptr, int value)
{
  Text *text = static_cast<Text *>(ptr->data);
  TextLine *line = static_cast<TextLine *>(BLI_findlink(&text->lines, value));
  if (line == nullptr) {
    line = text->lines.last();
  }
  text->sell = line;
  text->selc = 0;
}

static int rna_Text_current_character_get(PointerRNA *ptr)
{
  const Text *text = static_cast<const Text *>(ptr->data);
  const TextLine *line = text->curl;
  return BLI_str_utf8_offset_to_index(line->line, line->len, text->curc);
}

static void rna_Text_current_character_set(PointerRNA *ptr, const int index)
{
  Text *text = static_cast<Text *>(ptr->data);
  TextLine *line = text->curl;
  text->curc = BLI_str_utf8_offset_from_index(line->line, line->len, index);
}

static int rna_Text_select_end_character_get(PointerRNA *ptr)
{
  Text *text = static_cast<Text *>(ptr->data);
  TextLine *line = text->sell;
  return BLI_str_utf8_offset_to_index(line->line, line->len, text->selc);
}

static void rna_Text_select_end_character_set(PointerRNA *ptr, const int index)
{
  Text *text = static_cast<Text *>(ptr->data);
  TextLine *line = text->sell;
  text->selc = BLI_str_utf8_offset_from_index(line->line, line->len, index);
}

static void rna_TextLine_body_get(PointerRNA *ptr, char *value)
{
  const TextLine *line = static_cast<const TextLine *>(ptr->data);

  if (line->line) {
    strcpy(value, line->line);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_TextLine_body_length(PointerRNA *ptr)
{
  const TextLine *line = static_cast<const TextLine *>(ptr->data);
  return line->len;
}

static void rna_TextLine_body_set(PointerRNA *ptr, const char *value)
{
  TextLine *line = static_cast<TextLine *>(ptr->data);
  size_t len = strlen(value);

  if (line->line) {
    MEM_delete(line->line);
  }

  line->line = MEM_new_array_uninitialized<char>(len + 1, "rna_text_body");
  line->len = int(len);
  memcpy(line->line, value, len + 1);

  MEM_SAFE_DELETE(line->format);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_text_line(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "TextLine");
  srna.label("Text Line").description("Line of text in a Text data-block");

  srna.add_string("body")
      .funcs("rna_TextLine_body_get", "rna_TextLine_body_length", "rna_TextLine_body_set")
      .label("Line")
      .description("Text in the line")
      .update(NC_TEXT | NA_EDITED)
      .translation_context(BLT_I18NCONTEXT_ID_TEXT);
}

static void rna_def_text(BlenderRNA *brna)
{

  static const EnumPropertyItem indentation_items[] = {
      {0, "TABS", 0, "Tabs", "Indent using tabs"},
      {TXT_TABSTOSPACES, "SPACES", 0, "Spaces", "Indent using spaces"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Text", "ID");
  srna.label("Text")
      .description("Text data-block referencing an external or packed text file")
      .icon(ICON_TEXT)
      .id_refcount(false);

  srna.add_string("filepath")
      .funcs("rna_Text_filepath_get", "rna_Text_filepath_length", "rna_Text_filepath_set")
      .label("File Path")
      .description("Filename of the text file");

  srna.add_bool("is_dirty")
      .sdna("flags", TXT_ISDIRTY)
      .editable(false)
      .label("Dirty")
      .description("Text file has been edited since last save");

  srna.add_bool("is_modified")
      .editable(false)
      .funcs("rna_Text_modified_get")
      .translation_context(BLT_I18NCONTEXT_ID_TEXT)
      .label("Modified")
      .description("Text file on disk is different than the one in memory");

  srna.add_bool("is_in_memory")
      .sdna("flags", TXT_ISMEM)
      .editable(false)
      .label("Memory")
      .description("Text file is in memory, without a corresponding file on disk");

  srna.add_bool("use_module")
      .sdna("flags", TXT_ISSCRIPT)
      .label("Register")
      .description("Run this text as a Python script on loading");

  srna.add_enum("indentation") /* as an enum */
      .sdna_bitflag("flags")
      .items(indentation_items)
      .translation_context(BLT_I18NCONTEXT_ID_TEXT)
      .label("Indentation")
      .description("Use tabs or spaces for indentation");

  srna.add_collection("lines")
      .struct_type("TextLine")
      .label("Lines")
      .description("Lines of text")
      .translation_context(BLT_I18NCONTEXT_ID_TEXT);

  srna.add_pointer("current_line")
      .never_null()
      .sdna("curl")
      .editable(false)
      .struct_type("TextLine")
      .label("Current Line")
      .description("Current line, and start line of selection if one exists");

  srna.add_int("current_character", PROP_UNSIGNED)
      .range(0, INT_MAX)
      .label("Current Character")
      .description(
          "Index of current character in current line, and also start index of "
          "character in selection if one exists")
      .funcs("rna_Text_current_character_get", "rna_Text_current_character_set")
      .update(NC_TEXT | ND_CURSOR);

  srna.add_int("current_line_index")
      .funcs("rna_Text_current_line_index_get", "rna_Text_current_line_index_set")
      .label("Current Line Index")
      .description("Index of current TextLine in TextLine collection")
      .update(NC_TEXT | ND_CURSOR);

  srna.add_pointer("select_end_line")
      .never_null()
      .sdna("sell")
      .editable(false)
      .struct_type("TextLine")
      .label("Selection End Line")
      .description("End line of selection");

  srna.add_int("select_end_line_index")
      .funcs("rna_Text_select_end_line_index_get", "rna_Text_select_end_line_index_set")
      .label("Select End Line Index")
      .description("Index of last TextLine in selection")
      .update(NC_TEXT | ND_CURSOR);

  srna.add_int("select_end_character", PROP_UNSIGNED)
      .range(0, INT_MAX)
      .label("Selection End Character")
      .description("Index of character after end of selection in the selection end line")
      .funcs("rna_Text_select_end_character_get", "rna_Text_select_end_character_set")
      .update(NC_TEXT | ND_CURSOR);

  RNA_api_text(srna);
}

void RNA_def_text(BlenderRNA *brna)
{
  rna_def_text_line(brna);
  rna_def_text(brna);
}

}  // namespace blender

#endif
