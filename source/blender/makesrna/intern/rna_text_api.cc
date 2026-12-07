/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"

#include "rna_internal.hh" /* own include */

#ifdef RNA_RUNTIME

#  include "DNA_text_types.h"

#  include "BKE_text.h"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static void rna_Text_clear(Text *text)
{
  BKE_text_clear(text);
  WM_main_add_notifier(NC_TEXT | NA_EDITED, text);
}

static void rna_Text_write(Text *text, const char *str)
{
  BKE_text_write(text, str, strlen(str));
  WM_main_add_notifier(NC_TEXT | NA_EDITED, text);
}

static void rna_Text_from_string(Text *text, const char *str)
{
  BKE_text_clear(text);
  BKE_text_write(text, str, strlen(str));
}

static void rna_Text_as_string(Text *text, const char **result, int *r_result_len)
{
  size_t result_len;
  *result = txt_to_buf(text, &result_len);
  *r_result_len = result_len;
}

static void rna_Text_select_set(Text *text, int startl, int startc, int endl, int endc)
{
  txt_sel_set(text, startl, startc, endl, endc);
  WM_main_add_notifier(NC_TEXT | NA_EDITED, text);
}

static void rna_Text_cursor_set(Text *text, int line, int ch, bool select)
{
  txt_move_to(text, line, ch, select);
  WM_main_add_notifier(NC_TEXT | NA_EDITED, text);
}

}  // namespace blender

#else

namespace blender {

void RNA_api_text(rna::StructBuilder srna)
{
  rna::FunctionBuilder func = srna.add_function("clear", "rna_Text_clear");
  func.description("clear the text block");

  func = srna.add_function("write", "rna_Text_write");
  func.description("write text at the cursor location and advance to the end of the text block");
  func.add_string("text")
      .label("")
      .description("New text for this data-block")
      .default_value("Text")
      .required();

  func = srna.add_function("from_string", "rna_Text_from_string");
  func.description("Replace text with this string.");
  func.add_string("text").label("").default_value("Text").required();

  func = srna.add_function("as_string", "rna_Text_as_string");
  func.description("Return the text as a string");
  func.add_string("text").label("").default_value("Text").allocated().output();

  func = srna.add_function("is_syntax_highlight_supported",
                           "ED_text_is_syntax_highlight_supported");
  func.add_bool("is_syntax_highlight_supported").label("").function_return();
  func.description(
      "Returns True if the editor supports syntax highlighting "
      "for the current text data-block");

  func = srna.add_function("select_set", "rna_Text_select_set");
  func.description("Set selection range by line and character index");
  func.add_int("line_start").label("Start Line").range(INT_MIN, INT_MAX).required();
  func.add_int("char_start").label("Start Character").range(INT_MIN, INT_MAX).required();
  func.add_int("line_end").label("End Line").range(INT_MIN, INT_MAX).required();
  func.add_int("char_end").label("End Character").range(INT_MIN, INT_MAX).required();

  func = srna.add_function("cursor_set", "rna_Text_cursor_set");
  func.description("Set cursor by line and (optionally) character index");
  func.add_int("line").label("Line").range(0, INT_MAX).required();
  func.add_int("character").label("Character").range(0, INT_MAX);
  func.add_bool("select").label("").description("Select when moving the cursor");
}

}  // namespace blender

#endif
