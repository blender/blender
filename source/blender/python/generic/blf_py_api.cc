/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup pygen
 *
 * This file defines the `blf` module, used for drawing text to the GPU or image buffers.
 */

/* Future-proof, See https://docs.python.org/3/c-api/arg.html#strings-and-buffers */
#define PY_SSIZE_T_CLEAN

#include "blf_py_api.hh"

#include "py_capi_utils.hh"

#include <Python.h>

#include "../../blenfont/BLF_api.hh"

#include <algorithm>
#include <cmath>
#include <string>

#include "BLI_map.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_utildefines.hh"

#include "BKE_global.hh"

#include "DNA_userdef_types.h"

#include "../../imbuf/IMB_colormanagement.hh"
#include "../../imbuf/IMB_imbuf.hh"
#include "../../imbuf/IMB_imbuf_types.hh"

#include "python_compat.hh" /* IWYU pragma: keep. */

#include "python_utildefines.hh"

#include "imbuf_py_api.hh"

namespace blender {

/* -------------------------------------------------------------------- */
/** \name Font State
 *
 * The BLF API takes the style and drawing parameters as arguments, while this
 * module has functions to set them, stored per font ID.
 * \{ */

/** Options for #py_blf_enable, the values are part of the Python API. */
enum {
  PY_BLF_ROTATION = 1 << 0,
  PY_BLF_CLIPPING = 1 << 1,
  PY_BLF_SHADOW = 1 << 2,
  PY_BLF_ASPECT = 1 << 5,
  PY_BLF_WORD_WRAP = 1 << 6,
  PY_BLF_MONOCHROME = 1 << 7,
  PY_BLF_NO_FALLBACK = 1 << 19,
};

struct PyFontState {
  /** Options enabled with #py_blf_enable. */
  int options = 0;
  float size = 11.0f;
  float3 position = float3(0.0f);
  float aspect = 1.0f;
  float angle = 0.0f;
  float4 color = float4(1.0f);
  rcti clip_rect = {0, 0, 0, 0};
  int wrap_width = -1;
  FontShadowType shadow = FontShadowType::None;
  int2 shadow_offset = int2(0);
  float4 shadow_color = float4(0.0f, 0.0f, 0.0f, 1.0f);
  /** Bound with #py_blf_bind_imbuf. */
  std::optional<BLFBuffer> buffer;
};

/** Protected by the GIL. */
static Map<int, PyFontState> &py_font_states()
{
  static Map<int, PyFontState> states;
  return states;
}

static PyFontState &py_font_state(const int fontid)
{
  return py_font_states().lookup_or_add_cb(fontid, []() {
    PyFontState state;
    /* The UI scale is not initialized in background mode. */
    if (!G.background) {
      state.size *= UI_SCALE_FAC;
    }
    return state;
  });
}

/**
 * Font ID 0 is documented as the default font, which is the interface font.
 * BLF never assigns ID 0 to a loaded font, so this is unambiguous.
 */
static int py_blf_font_id(const int fontid)
{
  if (fontid == 0) {
    const int default_fontid = BLF_default_style().fontid;
    return (default_fontid != -1) ? default_fontid : BLF_builtin_font();
  }
  return fontid;
}

/** Font references held by #py_blf_load, so #py_blf_unload only releases those. */
struct PyFontRef {
  std::string filepath;
  int users = 0;
};

/** Protected by the GIL. */
static Map<int, PyFontRef> &py_font_refs()
{
  static Map<int, PyFontRef> refs;
  return refs;
}

/**
 * \param use_preferences: Use the interface text rendering preferences like hinting for the
 * interface font, for drawing in the interface. Not for drawing into images, which should not
 * depend on them. Fonts loaded by scripts never use them.
 */
static BLFStyle py_font_style(const int fontid, const bool use_preferences)
{
  const PyFontState &state = py_font_state(fontid);
  BLFStyle style;
  style.fontid = py_blf_font_id(fontid);
  style.size = state.size;
  if (use_preferences && fontid == 0) {
    style.flags = BLF_default_style().flags;
  }
  if (state.options & PY_BLF_MONOCHROME) {
    style.flags |= BLF_MONOCHROME;
  }
  if (state.options & PY_BLF_NO_FALLBACK) {
    style.flags |= BLF_NO_FALLBACK;
  }
  if (state.options & PY_BLF_WORD_WRAP) {
    style.flags |= BLF_WORD_WRAP;
  }
  style.wrap_width = state.wrap_width;
  return style;
}

static BLFDrawParams py_font_draw_params(const int fontid)
{
  const PyFontState &state = py_font_state(fontid);
  BLFDrawParams params;
  params.position = state.position;
  params.color = state.color;
  if (state.options & PY_BLF_ASPECT) {
    params.aspect = float3(state.aspect, state.aspect, 1.0f);
  }
  if (state.options & PY_BLF_ROTATION) {
    params.angle = state.angle;
  }
  if (state.options & PY_BLF_CLIPPING) {
    params.clip_rect = state.clip_rect;
  }
  if (state.options & PY_BLF_SHADOW) {
    /* Level zero is a shadow without blur. */
    params.shadow = (state.shadow == FontShadowType::None) ? FontShadowType::Sharp : state.shadow;
    params.shadow_offset = state.shadow_offset;
    params.shadow_color = state.shadow_color;
  }
  return params;
}

/** \} */

struct BPyBLFImBufContext {
  PyObject_HEAD /* Required Python macro. */
  PyObject *py_imbuf;

  int fontid;
  /**
   * The previously bound buffer (if any), restored on exit.
   * Null when the context is not entered.
   */
  std::optional<BLFBuffer> *buffer_prev;
};

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_position_doc,
    ".. function:: position(fontid, x, y, z)\n"
    "\n"
    "   Set the position for drawing text.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param x: X axis position to draw the text.\n"
    "   :type x: float\n"
    "   :param y: Y axis position to draw the text.\n"
    "   :type y: float\n"
    "   :param z: Z axis position to draw the text (typically 0).\n"
    "   :type z: float\n");
static PyObject *py_blf_position(PyObject * /*self*/, PyObject *args)
{
  int fontid;
  float x, y, z;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `x` */
                        "f" /* `y` */
                        "f" /* `z` */
                        ":blf.position",
                        &fontid,
                        &x,
                        &y,
                        &z))
  {
    return nullptr;
  }

  py_font_state(fontid).position = float3(x, y, z);

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_size_doc,
    ".. function:: size(fontid, size)\n"
    "\n"
    "   Set the size for drawing text.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param size: Point size of the font.\n"
    "   :type size: float\n");
static PyObject *py_blf_size(PyObject * /*self*/, PyObject *args)
{
  int fontid;
  float size;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `size` */
                        ":blf.size",
                        &fontid,
                        &size))
  {
    return nullptr;
  }

  /* Clamp to range supported by FreeType. */
  py_font_state(fontid).size = std::isnan(size) ? 0.0f : std::clamp(size, 0.0f, 65535.0f);

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_aspect_doc,
    ".. function:: aspect(fontid, aspect)\n"
    "\n"
    "   Set the aspect for drawing text.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param aspect: The aspect ratio for non-uniform scaling of text.\n"
    "   :type aspect: float\n");
static PyObject *py_blf_aspect(PyObject * /*self*/, PyObject *args)
{
  float aspect;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `aspect` */
                        ":blf.aspect",
                        &fontid,
                        &aspect))
  {
    return nullptr;
  }

  py_font_state(fontid).aspect = aspect;

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_color_doc,
    ".. function:: color(fontid, r, g, b, a)\n"
    "\n"
    "   Set the color for drawing text.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param r: Red channel 0.0 - 1.0.\n"
    "   :type r: float\n"
    "   :param g: Green channel 0.0 - 1.0.\n"
    "   :type g: float\n"
    "   :param b: Blue channel 0.0 - 1.0.\n"
    "   :type b: float\n"
    "   :param a: Alpha channel 0.0 - 1.0.\n"
    "   :type a: float\n");
static PyObject *py_blf_color(PyObject * /*self*/, PyObject *args)
{
  int fontid;
  float rgba[4];

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `r` */
                        "f" /* `g` */
                        "f" /* `b` */
                        "f" /* `a` */
                        ":blf.color",
                        &fontid,
                        &rgba[0],
                        &rgba[1],
                        &rgba[2],
                        &rgba[3]))
  {
    return nullptr;
  }

  py_font_state(fontid).color = float4(rgba);

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_draw_doc,
    ".. function:: draw(fontid, text)\n"
    "\n"
    "   Draw text in the current context.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param text: The text to draw.\n"
    "   :type text: str\n");
static PyObject *py_blf_draw(PyObject * /*self*/, PyObject *args)
{
  const char *text;
  Py_ssize_t text_length;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i"  /* `fontid` */
                        "s#" /* `text` */
                        ":blf.draw",
                        &fontid,
                        &text,
                        &text_length))
  {
    return nullptr;
  }

  BLF_draw(py_font_style(fontid, true), py_font_draw_params(fontid), StringRef(text, text_length));

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_draw_buffer_doc,
    ".. function:: draw_buffer(fontid, text)\n"
    "\n"
    "   Draw text into the image buffer bound via :func:`blf.bind_imbuf`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param text: The text to draw into the bound image buffer.\n"
    "   :type text: str\n");
static PyObject *py_blf_draw_buffer(PyObject * /*self*/, PyObject *args)
{
  const char *text;
  Py_ssize_t text_length;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i"  /* `fontid` */
                        "s#" /* `text` */
                        ":blf.draw_buffer",
                        &fontid,
                        &text,
                        &text_length))
  {
    return nullptr;
  }

  const PyFontState &state = py_font_state(fontid);
  if (state.buffer) {
    BLF_draw_buffer(py_font_style(fontid, false),
                    py_font_draw_params(fontid),
                    *state.buffer,
                    StringRef(text, text_length));
  }

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_dimensions_doc,
    ".. function:: dimensions(fontid, text)\n"
    "\n"
    "   Return the width and height of the text.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param text: The text to measure.\n"
    "   :type text: str\n"
    "   :return: The width and height of the text.\n"
    "   :rtype: tuple[float, float]\n");
static PyObject *py_blf_dimensions(PyObject * /*self*/, PyObject *args)
{
  const char *text;
  float width, height;
  PyObject *ret;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "s" /* `text` */
                        ":blf.dimensions",
                        &fontid,
                        &text))
  {
    return nullptr;
  }

  /* Measure for drawing into the bound image buffer, or the interface otherwise. */
  const bool use_preferences = !py_font_state(fontid).buffer.has_value();
  BLF_width_and_height(py_font_style(fontid, use_preferences), text, &width, &height);
  const PyFontState &state = py_font_state(fontid);
  if (state.options & PY_BLF_ASPECT) {
    width *= state.aspect;
    height *= state.aspect;
  }

  ret = PyTuple_New(2);
  PyTuple_SET_ITEMS(ret, PyFloat_FromDouble(width), PyFloat_FromDouble(height));
  return ret;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_clipping_doc,
    ".. function:: clipping(fontid, xmin, ymin, xmax, ymax)\n"
    "\n"
    "   Set the clipping, enable/disable using :data:`CLIPPING`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param xmin: Left edge of the clipping rectangle.\n"
    "   :type xmin: float\n"
    "   :param ymin: Bottom edge of the clipping rectangle.\n"
    "   :type ymin: float\n"
    "   :param xmax: Right edge of the clipping rectangle.\n"
    "   :type xmax: float\n"
    "   :param ymax: Top edge of the clipping rectangle.\n"
    "   :type ymax: float\n");
static PyObject *py_blf_clipping(PyObject * /*self*/, PyObject *args)
{
  float xmin, ymin, xmax, ymax;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `xmin` */
                        "f" /* `ymin` */
                        "f" /* `xmax` */
                        "f" /* `ymax` */
                        ":blf.clipping",
                        &fontid,
                        &xmin,
                        &ymin,
                        &xmax,
                        &ymax))
  {
    return nullptr;
  }

  py_font_state(fontid).clip_rect = rcti{int(xmin), int(xmax), int(ymin), int(ymax)};

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_word_wrap_doc,
    ".. function:: word_wrap(fontid, wrap_width)\n"
    "\n"
    "   Set the wrap width, enable/disable using :data:`WORD_WRAP`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param wrap_width: The width (in pixels) to wrap words at.\n"
    "   :type wrap_width: int\n");
static PyObject *py_blf_word_wrap(PyObject * /*self*/, PyObject *args)
{
  int wrap_width;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "i" /* `wrap_width` */
                        ":blf.word_wrap",
                        &fontid,
                        &wrap_width))
  {
    return nullptr;
  }

  py_font_state(fontid).wrap_width = wrap_width;

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_disable_doc,
    ".. function:: disable(fontid, option)\n"
    "\n"
    "   Disable a font drawing option.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param option: One of :data:`ROTATION`, :data:`CLIPPING`, "
    ":data:`SHADOW`, :data:`MONOCHROME` or :data:`WORD_WRAP`.\n"
    "   :type option: int\n");
static PyObject *py_blf_disable(PyObject * /*self*/, PyObject *args)
{
  int option, fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "i" /* `option` */
                        ":blf.disable",
                        &fontid,
                        &option))
  {
    return nullptr;
  }

  py_font_state(fontid).options &= ~option;

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_enable_doc,
    ".. function:: enable(fontid, option)\n"
    "\n"
    "   Enable a font drawing option.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param option: One of :data:`ROTATION`, :data:`CLIPPING`, "
    ":data:`SHADOW`, :data:`MONOCHROME` or :data:`WORD_WRAP`.\n"
    "   :type option: int\n");
static PyObject *py_blf_enable(PyObject * /*self*/, PyObject *args)
{
  int option, fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "i" /* `option` */
                        ":blf.enable",
                        &fontid,
                        &option))
  {
    return nullptr;
  }

  py_font_state(fontid).options |= option;

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_rotation_doc,
    ".. function:: rotation(fontid, angle)\n"
    "\n"
    "   Set the text rotation angle, enable/disable using :data:`ROTATION`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param angle: The angle for text drawing to use (in radians).\n"
    "   :type angle: float\n");
static PyObject *py_blf_rotation(PyObject * /*self*/, PyObject *args)
{
  float angle;
  int fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "f" /* `angle` */
                        ":blf.rotation",
                        &fontid,
                        &angle))
  {
    return nullptr;
  }

  py_font_state(fontid).angle = angle;

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_shadow_doc,
    ".. function:: shadow(fontid, level, r, g, b, a)\n"
    "\n"
    "   Shadow options, enable/disable using :data:`SHADOW`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param level: The shadow type: 0 for none, 3 for 3x3 blur, 5 for 5x5 blur "
    "or 6 for outline. Other values raise a :exc:`TypeError`.\n"
    "   :type level: int\n"
    "   :param r: Shadow color (red channel 0.0 - 1.0).\n"
    "   :type r: float\n"
    "   :param g: Shadow color (green channel 0.0 - 1.0).\n"
    "   :type g: float\n"
    "   :param b: Shadow color (blue channel 0.0 - 1.0).\n"
    "   :type b: float\n"
    "   :param a: Shadow color (alpha channel 0.0 - 1.0).\n"
    "   :type a: float\n");
static PyObject *py_blf_shadow(PyObject * /*self*/, PyObject *args)
{
  int level, fontid;
  float rgba[4];

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "i" /* `level` */
                        "f" /* `r` */
                        "f" /* `g` */
                        "f" /* `b` */
                        "f" /* `a` */
                        ":blf.shadow",
                        &fontid,
                        &level,
                        &rgba[0],
                        &rgba[1],
                        &rgba[2],
                        &rgba[3]))
  {
    return nullptr;
  }

  if (!ELEM(level, 0, 3, 5, 6)) {
    PyErr_SetString(PyExc_TypeError, "blf.shadow expected arg to be in (0, 3, 5, 6)");
    return nullptr;
  }

  PyFontState &state = py_font_state(fontid);
  state.shadow = FontShadowType(level);
  state.shadow_color = float4(rgba);

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_shadow_offset_doc,
    ".. function:: shadow_offset(fontid, x, y)\n"
    "\n"
    "   Set the offset for shadow text, enable/disable using :data:`SHADOW`.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param x: Horizontal shadow offset value in pixels.\n"
    "   :type x: int\n"
    "   :param y: Vertical shadow offset value in pixels.\n"
    "   :type y: int\n");
static PyObject *py_blf_shadow_offset(PyObject * /*self*/, PyObject *args)
{
  int x, y, fontid;

  if (!PyArg_ParseTuple(args,
                        "i" /* `fontid` */
                        "i" /* `x` */
                        "i" /* `y` */
                        ":blf.shadow_offset",
                        &fontid,
                        &x,
                        &y))
  {
    return nullptr;
  }

  py_font_state(fontid).shadow_offset = int2(x, y);

  Py_RETURN_NONE;
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_load_doc,
    ".. function:: load(filepath)\n"
    "\n"
    "   Load a new font.\n"
    "\n"
    "   :param filepath: The filepath of the font.\n"
    "   :type filepath: str | bytes\n"
    "   :return: The new font's fontid or -1 if there was an error.\n"
    "   :rtype: int\n");
static PyObject *py_blf_load(PyObject * /*self*/, PyObject *args)
{
  PyC_UnicodeAsBytesAndSize_Data filepath_data = {nullptr};
  if (!PyArg_ParseTuple(args,
                        "O&" /* `filepath` */
                        ":blf.load",
                        PyC_ParseUnicodeAsBytesAndSize,
                        &filepath_data))
  {
    return nullptr;
  }
  const int font_id = BLF_load(filepath_data.value);
  if (font_id != -1) {
    PyFontRef &ref = py_font_refs().lookup_or_add_default(font_id);
    if (ref.users == 0) {
      /* Not loaded by Python yet, start with default state. The ID may have been used
       * before by another font. */
      py_font_states().remove(font_id);
      ref.filepath = filepath_data.value;
    }
    ref.users++;
  }
  Py_XDECREF(filepath_data.value_coerce);

  return PyLong_FromLong(font_id);
}

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_unload_doc,
    ".. function:: unload(filepath)\n"
    "\n"
    "   Unload an existing font.\n"
    "\n"
    "   :param filepath: The filepath of the font.\n"
    "   :type filepath: str | bytes\n");
static PyObject *py_blf_unload(PyObject * /*self*/, PyObject *args)
{
  PyC_UnicodeAsBytesAndSize_Data filepath_data = {nullptr};
  if (!PyArg_ParseTuple(args,
                        "O&" /* `filepath` */
                        ":blf.unload",
                        PyC_ParseUnicodeAsBytesAndSize,
                        &filepath_data))
  {
    return nullptr;
  }

  /* Only release references taken by #py_blf_load, as other code relies on its own. */
  int font_id = -1;
  for (const auto item : py_font_refs().items()) {
    if (BLI_path_cmp(item.value.filepath.c_str(), filepath_data.value) == 0) {
      font_id = item.key;
      break;
    }
  }
  Py_XDECREF(filepath_data.value_coerce);

  if (font_id != -1) {
    BLF_unload(font_id);
    PyFontRef &ref = py_font_refs().lookup(font_id);
    if (--ref.users == 0) {
      py_font_refs().remove(font_id);
      py_font_states().remove(font_id);
    }
  }

  Py_RETURN_NONE;
}

/* -------------------------------------------------------------------- */
/** \name Image Buffer Access
 *
 * Context manager for #ImBuf.
 * \{ */

static PyObject *py_blf_bind_imbuf_enter(BPyBLFImBufContext *self)
{
  if (self->buffer_prev) [[unlikely]] {
    PyErr_SetString(PyExc_ValueError,
                    "BLFImBufContext.__enter__: unable to enter the same context more than once");
    return nullptr;
  }

  ImBuf *ibuf = BPy_ImBuf_FromPyObject(self->py_imbuf);
  if (ibuf == nullptr) {
    /* The error will have been set. */
    return nullptr;
  }
  if (!BLF_is_loaded_id(py_blf_font_id(self->fontid))) {
    PyErr_Format(PyExc_ValueError, "bind_imbuf: unknown fontid %d", self->fontid);
    return nullptr;
  }

  BLFBuffer buffer;
  buffer.float_data = ibuf->float_data_for_write();
  buffer.byte_data = ibuf->byte_data_for_write();
  buffer.size = int2(ibuf->x, ibuf->y);
  buffer.colorspace = ibuf->byte_buffer.colorspace;

  PyFontState &state = py_font_state(self->fontid);
  self->buffer_prev = MEM_new<std::optional<BLFBuffer>>(__func__, state.buffer);
  state.buffer = buffer;

  Py_RETURN_NONE;
}

static PyObject *py_blf_bind_imbuf_exit(BPyBLFImBufContext *self, PyObject * /*args*/)
{
  if (self->buffer_prev == nullptr) [[unlikely]] {
    PyErr_SetString(PyExc_ValueError,
                    "BLFImBufContext.__exit__: called without a matching __enter__");
    return nullptr;
  }

  py_font_state(self->fontid).buffer = *self->buffer_prev;
  MEM_delete(self->buffer_prev);
  self->buffer_prev = nullptr;

  Py_RETURN_NONE;
}

static void py_blf_bind_imbuf_dealloc(BPyBLFImBufContext *self)
{
  if (self->buffer_prev) {
    /* This should practically never happen since it implies
     * `__enter__` is called without a matching `__exit__`.
     * Do this mainly for correctness:
     * if the process somehow exits before exiting the context manager. */
    MEM_delete(self->buffer_prev);
  }

  PyObject_GC_UnTrack(self);
  Py_CLEAR(self->py_imbuf);
  PyObject_GC_Del(self);
}

static int py_blf_bind_imbuf_traverse(BPyBLFImBufContext *self, visitproc visit, void *arg)
{
  Py_VISIT(self->py_imbuf);
  return 0;
}

static int py_blf_bind_imbuf_clear(BPyBLFImBufContext *self)
{
  Py_CLEAR(self->py_imbuf);
  return 0;
}

#ifdef __GNUC__
#  ifdef __clang__
#    pragma clang diagnostic push
#    pragma clang diagnostic ignored "-Wcast-function-type"
#  else
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wcast-function-type"
#  endif
#endif

static PyMethodDef py_blf_bind_imbuf_methods[] = {
    {"__enter__", reinterpret_cast<PyCFunction>(py_blf_bind_imbuf_enter), METH_NOARGS},
    {"__exit__", reinterpret_cast<PyCFunction>(py_blf_bind_imbuf_exit), METH_VARARGS},
    {nullptr},
};

#ifdef __GNUC__
#  ifdef __clang__
#    pragma clang diagnostic pop
#  else
#    pragma GCC diagnostic pop
#  endif
#endif

PyDoc_STRVAR(
    /* Wrap. */
    BPyBLFImBufContext_Type_doc,
    "Context manager returned by :func:`blf.bind_imbuf` that binds an image buffer\n"
    "as the destination for text drawing.");

static PyTypeObject BPyBLFImBufContext_Type = {
    /*ob_base*/ PyVarObject_HEAD_INIT(nullptr, 0)
    /*tp_name*/ "BLFImBufContext",
    /*tp_basicsize*/ sizeof(BPyBLFImBufContext),
    /*tp_itemsize*/ 0,
    /*tp_dealloc*/ reinterpret_cast<destructor>(py_blf_bind_imbuf_dealloc),
    /*tp_vectorcall_offset*/ 0,
    /*tp_getattr*/ nullptr,
    /*tp_setattr*/ nullptr,
    /*tp_as_async*/ nullptr,
    /*tp_repr*/ nullptr,
    /*tp_as_number*/ nullptr,
    /*tp_as_sequence*/ nullptr,
    /*tp_as_mapping*/ nullptr,
    /*tp_hash*/ nullptr,
    /*tp_call*/ nullptr,
    /*tp_str*/ nullptr,
    /*tp_getattro*/ nullptr,
    /*tp_setattro*/ nullptr,
    /*tp_as_buffer*/ nullptr,
    /*tp_flags*/ Py_TPFLAGS_DEFAULT | Py_TPFLAGS_HAVE_GC,
    /*tp_doc*/ BPyBLFImBufContext_Type_doc,
    /*tp_traverse*/ reinterpret_cast<traverseproc>(py_blf_bind_imbuf_traverse),
    /*tp_clear*/ reinterpret_cast<inquiry>(py_blf_bind_imbuf_clear),
    /*tp_richcompare*/ nullptr,
    /*tp_weaklistoffset*/ 0,
    /*tp_iter*/ nullptr,
    /*tp_iternext*/ nullptr,
    /*tp_methods*/ py_blf_bind_imbuf_methods,
    /*tp_members*/ nullptr,
    /*tp_getset*/ nullptr,
    /*tp_base*/ nullptr,
    /*tp_dict*/ nullptr,
    /*tp_descr_get*/ nullptr,
    /*tp_descr_set*/ nullptr,
    /*tp_dictoffset*/ 0,
    /*tp_init*/ nullptr,
    /*tp_alloc*/ nullptr,
    /*tp_new*/ nullptr,
    /*tp_free*/ nullptr,
    /*tp_is_gc*/ nullptr,
    /*tp_bases*/ nullptr,
    /*tp_mro*/ nullptr,
    /*tp_cache*/ nullptr,
    /*tp_subclasses*/ nullptr,
    /*tp_weaklist*/ nullptr,
    /*tp_del*/ nullptr,
    /*tp_version_tag*/ 0,
    /*tp_finalize*/ nullptr,
    /*tp_vectorcall*/ nullptr,
};

PyDoc_STRVAR(
    /* Wrap. */
    py_blf_bind_imbuf_doc,
    ".. function:: bind_imbuf(fontid, imbuf, *, display_name=None)\n"
    "\n"
    "   Context manager to draw text into an image buffer instead of the GPU's context.\n"
    "\n"
    "   :param fontid: The id of the typeface as returned by :func:`blf.load`, for default "
    "font use 0.\n"
    "   :type fontid: int\n"
    "   :param imbuf: The image to draw into.\n"
    "   :type imbuf: :class:`imbuf.types.ImBuf`\n"
    "   :param display_name: Ignored (formerly a color-space transform name), "
    "kept for backwards compatibility.\n"
    "   :type display_name: str | None\n"

    "   :return: The BLF ImBuf context manager.\n"
    "   :rtype: :class:`blf.types.BLFImBufContext`\n");
static PyObject *py_blf_bind_imbuf(PyObject * /*self*/, PyObject *args, PyObject *kwds)
{
  int fontid;
  PyObject *py_imbuf = nullptr;
  const char *display_name = nullptr;

  static const char *_keywords[] = {
      "",
      "",
      "display_name",
      nullptr,
  };

  static _PyArg_Parser _parser = {
      "i"  /* `fontid` */
      "O!" /* `image` */
      "|"  /* Optional arguments. */
      "z"  /* `display_name` */
      ":bind_imbuf",
      _keywords,
      nullptr,
  };
  if (!_PyArg_ParseTupleAndKeywordsFast(
          args, kwds, &_parser, &fontid, &Py_ImBuf_Type, &py_imbuf, &display_name))
  {
    return nullptr;
  }

  /* Display name is ignored, it is only kept for backwards compatibility. This should
   * always have been the image buffer byte colorspace rather than a display. */

  BPyBLFImBufContext *ret = PyObject_GC_New(BPyBLFImBufContext, &BPyBLFImBufContext_Type);

  ret->py_imbuf = Py_NewRef(py_imbuf);

  ret->fontid = fontid;
  ret->buffer_prev = nullptr;

  PyObject_GC_Track(ret);

  return reinterpret_cast<PyObject *>(ret);
}

/** \} */

#ifdef __GNUC__
#  ifdef __clang__
#    pragma clang diagnostic push
#    pragma clang diagnostic ignored "-Wcast-function-type"
#  else
#    pragma GCC diagnostic push
#    pragma GCC diagnostic ignored "-Wcast-function-type"
#  endif
#endif

/*----------------------------MODULE INIT-------------------------*/
static PyMethodDef BLF_methods[] = {
    {"aspect", static_cast<PyCFunction>(py_blf_aspect), METH_VARARGS, py_blf_aspect_doc},
    {"clipping", static_cast<PyCFunction>(py_blf_clipping), METH_VARARGS, py_blf_clipping_doc},
    {"word_wrap", static_cast<PyCFunction>(py_blf_word_wrap), METH_VARARGS, py_blf_word_wrap_doc},
    {"disable", static_cast<PyCFunction>(py_blf_disable), METH_VARARGS, py_blf_disable_doc},
    {"dimensions",
     static_cast<PyCFunction>(py_blf_dimensions),
     METH_VARARGS,
     py_blf_dimensions_doc},
    {"draw", static_cast<PyCFunction>(py_blf_draw), METH_VARARGS, py_blf_draw_doc},
    {"draw_buffer",
     static_cast<PyCFunction>(py_blf_draw_buffer),
     METH_VARARGS,
     py_blf_draw_buffer_doc},
    {"enable", static_cast<PyCFunction>(py_blf_enable), METH_VARARGS, py_blf_enable_doc},
    {"position", static_cast<PyCFunction>(py_blf_position), METH_VARARGS, py_blf_position_doc},
    {"rotation", static_cast<PyCFunction>(py_blf_rotation), METH_VARARGS, py_blf_rotation_doc},
    {"shadow", static_cast<PyCFunction>(py_blf_shadow), METH_VARARGS, py_blf_shadow_doc},
    {"shadow_offset",
     static_cast<PyCFunction>(py_blf_shadow_offset),
     METH_VARARGS,
     py_blf_shadow_offset_doc},
    {"size", static_cast<PyCFunction>(py_blf_size), METH_VARARGS, py_blf_size_doc},
    {"color", static_cast<PyCFunction>(py_blf_color), METH_VARARGS, py_blf_color_doc},
    {"load", static_cast<PyCFunction>(py_blf_load), METH_VARARGS, py_blf_load_doc},
    {"unload", static_cast<PyCFunction>(py_blf_unload), METH_VARARGS, py_blf_unload_doc},

    {"bind_imbuf",
     reinterpret_cast<PyCFunction>(py_blf_bind_imbuf),
     METH_VARARGS | METH_KEYWORDS,
     py_blf_bind_imbuf_doc},

    {nullptr, nullptr, 0, nullptr},
};

#ifdef __GNUC__
#  ifdef __clang__
#    pragma clang diagnostic pop
#  else
#    pragma GCC diagnostic pop
#  endif
#endif

PyDoc_STRVAR(
    /* Wrap. */
    BLF_doc,
    "This module provides access to Blender's text drawing functions.");
static PyModuleDef BLF_module_def = {
    /*m_base*/ PyModuleDef_HEAD_INIT,
    /*m_name*/ "blf",
    /*m_doc*/ BLF_doc,
    /*m_size*/ 0,
    /*m_methods*/ BLF_methods,
    /*m_slots*/ nullptr,
    /*m_traverse*/ nullptr,
    /*m_clear*/ nullptr,
    /*m_free*/ nullptr,
};

/* -------------------------------------------------------------------- */
/** \name Module Definition (`blf.types`)
 * \{ */

PyDoc_STRVAR(
    /* Wrap. */
    BLF_types_doc,
    "This module provides access to font drawing types.");
static PyModuleDef BLF_types_module_def = {
    /*m_base*/ PyModuleDef_HEAD_INIT,
    /*m_name*/ "blf.types",
    /*m_doc*/ BLF_types_doc,
    /*m_size*/ 0,
    /*m_methods*/ nullptr,
    /*m_slots*/ nullptr,
    /*m_traverse*/ nullptr,
    /*m_clear*/ nullptr,
    /*m_free*/ nullptr,
};

static PyObject *BPyInit_blf_types()
{
  if (PyType_Ready(&BPyBLFImBufContext_Type) < 0) {
    return nullptr;
  }

  PyObject *submodule = PyModule_Create(&BLF_types_module_def);

  PyModule_AddType(submodule, &BPyBLFImBufContext_Type);

  return submodule;
}

/** \} */

PyObject *BPyInit_blf()
{
  PyObject *mod;
  PyObject *submodule;
  PyObject *sys_modules = PyImport_GetModuleDict();

  mod = PyModule_Create(&BLF_module_def);

  PyModule_AddIntConstant(mod, "ROTATION", PY_BLF_ROTATION);
  PyModule_AddIntConstant(mod, "CLIPPING", PY_BLF_CLIPPING);
  PyModule_AddIntConstant(mod, "SHADOW", PY_BLF_SHADOW);
  PyModule_AddIntConstant(mod, "WORD_WRAP", PY_BLF_WORD_WRAP);
  PyModule_AddIntConstant(mod, "MONOCHROME", PY_BLF_MONOCHROME);
  PyModule_AddIntConstant(mod, "NO_FALLBACK", PY_BLF_NO_FALLBACK);

  /* `blf.types` */
  PyModule_AddObject(mod, "types", (submodule = BPyInit_blf_types()));
  PyC_Module_AddToSysModules(sys_modules, submodule);

  return mod;
}

}  // namespace blender
