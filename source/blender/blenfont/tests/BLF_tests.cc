/* SPDX-FileCopyrightText: 2025 Blender Authors
 *
 * SPDX-License-Identifier: Apache-2.0 */

#include "MEM_guardedalloc.h"

#include "BLF_api.hh"

#include "BLI_fileops.hh"
#include "BLI_path_utils.hh"
#include "BLI_task.hh"

#include "BKE_gtest_base.hh"

#include "testing/testing.h"

namespace blender::tests {

static std::string font_path(std::string font_name)
{
  char path[FILE_MAX];
  BLI_path_join(path, tests::flags_test_asset_dir().c_str(), "blenfont", font_name.c_str());
  return std::string(path);
}

static int open_font(std::string font_name)
{
  BLF_init();
  return BLF_load(font_path(font_name).c_str());
}

static void close_font(int id)
{
  BLF_unload(id);
  BLF_exit();
}

class BlfLoadTest : public bke::BlenderGTestBase {};

TEST_F(BlfLoadTest, load)
{
  const int id = open_font("Ahem.ttf");
  EXPECT_TRUE(id != -1);
  close_font(id);
}

TEST_F(BlfLoadTest, font_is_loaded_id)
{
  const int id = open_font("Ahem.ttf");
  EXPECT_TRUE(BLF_is_loaded_id(id));
  close_font(id);
}

TEST_F(BlfLoadTest, load_shared)
{
  BLF_init();
  const std::string path = font_path("Ahem.ttf");
  const int id = BLF_load(path.c_str());
  EXPECT_EQ(BLF_load(path.c_str()), id);

  /* Stays loaded until the last reference is released. */
  EXPECT_FALSE(BLF_unload(id));
  EXPECT_TRUE(BLF_is_loaded_id(id));
  EXPECT_TRUE(BLF_unload(id));
  EXPECT_FALSE(BLF_is_loaded_id(id));
  BLF_exit();
}

TEST_F(BlfLoadTest, load_mem_shared)
{
  BLF_init();
  const std::optional<Vector<char>> data = BLI_file_read_binary_as_mem(
      font_path("Ahem.ttf").c_str(), 0);
  EXPECT_TRUE(data.has_value());
  const uchar *mem = reinterpret_cast<const uchar *>(data->data());

  /* Fonts are identified by memory pointer, not name. */
  const int id = BLF_load_mem("a", mem, int(data->size()));
  EXPECT_NE(id, -1);
  EXPECT_EQ(BLF_load_mem("b", mem, int(data->size())), id);
  EXPECT_FALSE(BLF_unload(id));
  EXPECT_TRUE(BLF_unload(id));
  EXPECT_FALSE(BLF_is_loaded_id(id));

  BLF_exit();
}

TEST_F(BlfLoadTest, display_name_from_file)
{
  std::string path = font_path("Ahem.ttf");
  const char *name = BLF_display_name_from_file(path.c_str());
  EXPECT_TRUE(STREQ(name, "Ahem Regular"));
  /* BLF_display_name result must be freed. */
  MEM_delete(name);
}

TEST_F(BlfLoadTest, display_name_from_id)
{
  const int id = open_font("Ahem.ttf");
  const char *name = BLF_display_name_from_id(id);
  EXPECT_TRUE(STREQ(name, "Ahem Regular"));
  /* BLF_display_name result must be freed. */
  MEM_delete(name);
  close_font(id);
}

TEST_F(BlfLoadTest, has_glyph)
{
  const int id = open_font("Ahem.ttf");
  const bool has_glyph = BLF_has_glyph(id, 0x0058); /* 'X' */
  EXPECT_TRUE(has_glyph);
  close_font(id);
}

class BlfMetricsTest : public bke::BlenderGTestBase {};

TEST_F(BlfMetricsTest, get_vfont_metrics)
{
  const int id = open_font("Ahem.ttf");
  float ascend_ratio = 0.0f;
  float em_ratio = 0.0f;
  float scale = 0.0f;
  const bool has_metrics = BLF_get_vfont_metrics(id, &ascend_ratio, &em_ratio, &scale);
  EXPECT_TRUE(has_metrics);
  EXPECT_TRUE(ascend_ratio == 0.8f);
  EXPECT_TRUE(em_ratio == 1.0f);
  EXPECT_TRUE(scale == 0.001f);
  close_font(id);
}

TEST_F(BlfMetricsTest, default_weight)
{
  const int id = open_font("Ahem.ttf");
  const int weight = BLF_default_weight(id);
  EXPECT_TRUE(weight == 400);
  close_font(id);
}

TEST_F(BlfMetricsTest, has_variable_weight)
{
  const int id = open_font("Roboto.ttf");
  const bool has_variable_weight = BLF_has_variable_weight(id);
  EXPECT_TRUE(has_variable_weight);
  close_font(id);
}

TEST_F(BlfMetricsTest, variable_weight)
{
  const int id = open_font("Roboto.ttf");
  const char sample[] = "MM";
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  style.weight = 300;
  const float width_thin = BLF_width(style, sample);
  style.weight = 600;
  const float width_wide = BLF_width(style, sample);
  EXPECT_TRUE(width_wide > width_thin);
  close_font(id);
}

class BlfDimensionsTest : public bke::BlenderGTestBase {};

TEST_F(BlfDimensionsTest, width_max)
{
  const int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const int width = BLF_metrics(style).max_advance;
  EXPECT_TRUE(width == 100.0f);
  close_font(id);
}

TEST_F(BlfDimensionsTest, height_max)
{
  const int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const int height = BLF_metrics(style).line_height;
  EXPECT_TRUE(height == 100.0f);
  close_font(id);
}

TEST_F(BlfDimensionsTest, descender)
{
  const int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const int descender = BLF_metrics(style).descender;
  EXPECT_TRUE(descender == -20);
  close_font(id);
}

TEST_F(BlfDimensionsTest, ascender)
{
  const int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const int ascender = BLF_metrics(style).ascender;
  EXPECT_TRUE(ascender == 80);
  close_font(id);
}

TEST_F(BlfDimensionsTest, fixed_width)
{
  /* Ahem does not have all the characters needed for calculation. */
  const int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const float width = BLF_metrics(style).fixed_width;
  EXPECT_TRUE(width == 56.0f);
  close_font(id);
}

TEST_F(BlfDimensionsTest, width_em)
{
  /* In this test font, 'X' is exactly one em wide. */
  const char sample[] = "XX";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const float width = BLF_width(style, sample);
  EXPECT_TRUE(width == 200.0f);
  close_font(id);
}

TEST_F(BlfDimensionsTest, height_em)
{
  /* In this test font, 'X' is exactly one em high. */
  const char sample[] = "X";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  const float width = BLF_height(style, sample);
  EXPECT_TRUE(width == 100.0f);
  close_font(id);
}

TEST_F(BlfDimensionsTest, advance)
{
  /* In this test font, 'X' has advance of exactly one em. */
  const char sample[] = "X";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 100.0f;
  int advance = 0;
  BLF_info_foreach_glyph(style, sample, [&](int index, size_t, int, int advance_x) {
    if (index == 0) {
      advance = advance_x;
    }
  });
  EXPECT_EQ(advance, 100);
  close_font(id);
}

class BlfWrappingMinimalTest : public bke::BlenderGTestBase {};

TEST_F(BlfWrappingMinimalTest, wrap_overflow_ascii)
{
  /* Do not break, even though over the wrap limit. */
  const char sample[] =
      "xxxxxxxxxxxxxxxxxxx!\"#$%&\'()*+,-./"
      "0123456789:;<=>?@ABCDEFGHIJKLMNOPQRSTUVWXYZ[\\]^_`abcdefghijklmnopqrstuvwxyz{|}~";
  /* Ahem does not contain all the characters included in above string. */
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(style, sample, int(float(width) * 0.05f));
  EXPECT_TRUE(wrapped.size() == 1);
  close_font(id);
}

TEST_F(BlfWrappingMinimalTest, wrap_space)
{
  /* Must break at the center spaces into two, one space trailing, one leading. */
  const char sample[] = "x xxxxxxxxxxxxxxxx  xxxxxxxxxxxxxxxxxxx ";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(style, sample, int(float(width) * 0.7f));
  EXPECT_TRUE(wrapped.size() == 2 && wrapped[0].back() == ' ' && wrapped[1].substr(0, 1) != " ");
  close_font(id);
}

TEST_F(BlfWrappingMinimalTest, wrap_linefeed)
{
  /* Must break on every line feed except at end of string. */
  const char sample[] = "x\nxxxxxxxxxxxxxxxx\n\nxxxxxxxxxxxxxxxxxxx\n";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(style, sample, int(float(width) * 0.7f));
  EXPECT_TRUE(wrapped.size() == 4 && wrapped[2].is_empty());
  close_font(id);
}

TEST_F(BlfWrappingMinimalTest, wrap_hardlimit)
{
  /* Must break at limit. */
  const char sample[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::HardLimit);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

class BlfWrappingPathTest : public bke::BlenderGTestBase {};

TEST_F(BlfWrappingPathTest, wrap_path_overflow_ascii)
{
  /* Do not break, even though over the wrap limit. */
  const char sample[] =
      "xxxxxxxxxxxxxxxxxxx!\"#$\'()*+,"
      "0123456789:;<>@ABCDEFGHIJKLMNOPQRSTUVWXYZ[]^`abcdefghijklmnopqrstuvwxyz{|}~";
  /* Ahem does not contain all the characters included in above string. */
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.05f), BLFWrapMode::Path);
  EXPECT_TRUE(wrapped.size() == 1);
  close_font(id);
}

TEST_F(BlfWrappingPathTest, wrap_path_space)
{
  /* Must break at the center space. */
  const char sample[] = "x xxxxxxxxxxxxxxxx xxxxxxxxxxxxxxxxxxx ";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Path);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingPathTest, wrap_path_separators_underscore)
{
  /* Must break at middle underscore. */
  int id = open_font("Roboto.ttf");
  /* Ahem does not contain all the characters included in tested string. */
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const char sample[] = "x_xx_xxxxxxxxxxxxx_xxxxxxxxxxxxxxxxxxx_";
  float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Path);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingPathTest, wrap_path_separators_slash)
{
  /* Wrap at backslash path separators. */
  int id = open_font("Roboto.ttf");
  /* Ahem does not contain all the characters included in tested string. */
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const char sample[] = "xxxxxxxxxx" SEP_STR "xxxxxxxxxxxxxxxxxxxxxx";
  float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Path);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingPathTest, wrap_path_hardlimit)
{
  /* Must break at limit. */
  const char sample[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Path | BLFWrapMode::HardLimit);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

class BlfWrappingTypographicalTest : public bke::BlenderGTestBase {};

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_thinspace)
{
  /* Must break at thinspace. */
  const char sample[] = "xxxxxxxxxxx xxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_backslash)
{
  /* Optional break at any backslash. */
  const char sample[] = "xxxxxxxxxxx\\xxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_underscore)
{
  /* Optional break at any underscore. */
  const char sample[] = "xxxxxxxxxxx_xxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_forward_slash)
{
  /* Do not break on solidus if previous is a number. */
  const char sample[] = "xxxxxxxxxxxxxx/xx3/xxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2 && wrapped[0].back() != '3');
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_dash)
{
  /* Do not break on dash, hyphen, em dash if previous is space. */
  const char sample[] = "xxxxxxxxxxxxxx-xx /xxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2 && wrapped[0].back() != ' ');
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_CJK)
{
  /* Do not break on dash, hyphen, em dash if previous is space. */
  const char sample[] =
      "xxxxxxxxxxxxxx"
      "断"
      "xxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_Tibetan)
{
  /* Do not break on dash, hyphen, em dash if previous is space. */
  const char sample[] =
      "xxxxxxxxxxxxxx"
      "།"
      "xxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(
      style, sample, int(float(width) * 0.7f), BLFWrapMode::Typographical);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingTypographicalTest, wrap_typographical_hardlimit)
{
  /* Must break at limit. */
  const char sample[] = "xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx";
  int id = open_font("Ahem.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 10.0f;
  const float width = BLF_width(style, sample);
  Vector<StringRef> wrapped = BLF_string_wrap(style,
                                              sample,
                                              int(float(width) * 0.7f),
                                              BLFWrapMode::Typographical | BLFWrapMode::HardLimit);
  EXPECT_TRUE(wrapped.size() == 2);
  close_font(id);
}

TEST_F(BlfWrappingMinimalTest, wrap_hardlimit_too_narrow_width)
{
  /* Must break for each character. */
  const char sample[] = "aeiouáéíóú ;'/./\n\n1234567890-=";
  int id = open_font("Ahem.ttf");
  const Vector<StringRef> expected_wrap = {
      "a", "e", "i", "o", "u", "á", "é", "í", "ó", "ú", " ", ";", "\'", "/", ".",
      "/", "",  "1", "2", "3", "4", "5", "6", "7", "8", "9", "0", "-",  "=",
  };
  for (float size : {0.1f, 1.0f, 5.0f, 10.0f}) {
    BLFStyle style;
    style.fontid = id;
    style.size = size;
    const Vector<StringRef> wrapped = BLF_string_wrap(style, sample, 0, BLFWrapMode::HardLimit);
    EXPECT_EQ(wrapped, expected_wrap);
  }
  close_font(id);
}

class BlfStatelessTest : public bke::BlenderGTestBase {};

static Array<uchar4> draw_buffer(const BLFStyle &style, const StringRef text)
{
  const int2 size(256, 64);
  Array<uchar4> pixels(size.x * size.y, uchar4(0));

  BLFBuffer buffer;
  buffer.byte_data = reinterpret_cast<uchar *>(pixels.data());
  buffer.size = size;

  BLFDrawParams params;
  params.position = float3(2.0f, 20.0f, 0.0f);
  BLF_draw_buffer(style, params, buffer, text);
  return pixels;
}

TEST_F(BlfStatelessTest, styles_independent)
{
  const int id = open_font("Roboto.ttf");
  BLFStyle style;
  style.fontid = id;
  style.size = 12.0f;
  const char sample[] = "Wavy Text";

  const float width = BLF_width(style, sample);
  const Array<uchar4> pixels = draw_buffer(style, sample);
  EXPECT_GT(width, 0.0f);
  EXPECT_TRUE(
      std::any_of(pixels.begin(), pixels.end(), [](const uchar4 &pixel) { return pixel.w > 0; }));

  /* Using other styles must not affect results. */
  BLFStyle style_other = style;
  style_other.size = 40.0f;
  style_other.weight = 700;
  style_other.flags = BLF_ITALIC | BLF_WORD_WRAP;
  style_other.wrap_width = 10;
  EXPECT_GT(BLF_width(style_other, sample), width);
  draw_buffer(style_other, sample);

  EXPECT_EQ(BLF_width(style, sample), width);
  EXPECT_TRUE(draw_buffer(style, sample).as_span() == pixels.as_span());
  close_font(id);
}

TEST_F(BlfStatelessTest, threaded)
{
  const int id = open_font("Roboto.ttf");
  const char sample[] = "AVAToWa 0123 fiÆ";
  const float sizes[] = {7.0f, 11.0f, 14.5f, 20.0f, 32.0f};
  const FontFlags flags[] = {BLF_NONE, BLF_BOLD | BLF_ITALIC, BLF_RENDER_SUBPIXELAA};

  Vector<BLFStyle> styles;
  for (const float size : sizes) {
    for (const FontFlags flag : flags) {
      BLFStyle style;
      style.fontid = id;
      style.size = size;
      style.flags = flag;
      styles.append(style);
    }
  }

  /* Single threaded reference. */
  Vector<Array<uchar4>> expected_pixels;
  Vector<float> expected_widths;
  for (const BLFStyle &style : styles) {
    expected_pixels.append(draw_buffer(style, sample));
    expected_widths.append(BLF_width(style, sample));
  }

  /* Fill the glyph caches concurrently. */
  BLF_cache_clear();

  std::atomic<int> mismatches = 0;
  threading::parallel_for(IndexRange(styles.size() * 20), 1, [&](const IndexRange range) {
    for (const int64_t i : range) {
      const int64_t style_index = i % styles.size();
      const BLFStyle &style = styles[style_index];
      if (draw_buffer(style, sample).as_span() != expected_pixels[style_index].as_span()) {
        mismatches++;
      }
      if (BLF_width(style, sample) != expected_widths[style_index]) {
        mismatches++;
      }
    }
  });

  EXPECT_EQ(mismatches, 0);
  close_font(id);
}

}  // namespace blender::tests
