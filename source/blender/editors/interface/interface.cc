/* SPDX-FileCopyrightText: 2001-2002 NaN Holding BV. All rights reserved.
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup edinterface
 */

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <climits>
#include <cmath>
#include <cstddef> /* `offsetof()` */
#include <cstring>

#include <fmt/format.h>

#include "MEM_guardedalloc.h"

#include "DNA_dynamic_override_types.h"
#include "DNA_listBase.h"
#include "DNA_object_types.h"
#include "DNA_scene_types.h"
#include "DNA_screen_types.h"
#include "DNA_userdef_types.h"

#include "BLI_listbase.hh"
#include "BLI_rect.hh"
#include "BLI_set.hh"
#include "BLI_string.hh"
#include "BLI_string_utf8.hh"
#include "BLI_vector.hh"

#include "BLI_utildefines.hh"

#include "BKE_animsys.hh"
#include "BKE_context.hh"
#include "BKE_dynamic_override.hh"
#include "BKE_idprop.hh"
#include "BKE_report.hh"
#include "BKE_scene.hh"
#include "BKE_screen.hh"
#include "BKE_unit.hh"

#include "GPU_matrix.hh"
#include "GPU_state.hh"

#include "BLF_api.hh"
#include "BLT_translation.hh"

#include "UI_abstract_view.hh"
#include "UI_interface.hh"
#include "UI_interface_icons.hh"
#include "UI_interface_layout.hh"
#include "UI_string_search.hh"
#include "UI_view2d.hh"

#include "IMB_imbuf.hh"

#include "WM_api.hh"
#include "WM_message.hh"
#include "WM_types.hh"

#include "RNA_access.hh"
#include "RNA_enum_types.hh"

#ifdef WITH_PYTHON
#  include "BPY_extern_run.hh"
#endif

#include "ED_numinput.hh"
#include "ED_screen.hh"

#include "IMB_colormanagement.hh"

#include "CLG_log.h"

#include "buttons/interface_label.hh"
#include "buttons/interface_label_markdown.hh"
#include "interface_intern.hh"

namespace blender::ui {
static CLG_LogRef LOG = {"ui"};

/* prototypes. */
static void def_but_rna__menu(bContext *C, Layout *layout, void *but_p);
static void def_but_rna__panel_type(bContext * /*C*/, Layout *layout, void *arg);
static void def_but_rna__menu_type(bContext * /*C*/, Layout *layout, void *but_p);

/* avoid unneeded calls to button_value_get */
#define BUT_VALUE_UNSET DBL_MAX
#define UI_GET_BUT_VALUE_INIT(_but, _value) \
  if (_value == DBL_MAX) { \
    (_value) = button_value_get(_but); \
  } \
  ((void)0)

#define B_NOP -1

/**
 * a full doc with API notes can be found in 'blender/doc/guides/interface_API.txt'
 *
 * `uiBlahBlah()`   external function.
 * `blah_blah()` internal function.
 */

static void but_free(const bContext *C, Button *but);

static bool but_is_unit_radians_ex(const UnitSettings *unit, const int unit_type)
{
  return (unit->system_rotation == USER_UNIT_ROT_RADIANS && unit_type == PROP_UNIT_ROTATION);
}

static bool but_is_unit_radians(const Button *but)
{
  const UnitSettings *unit = but->block->unit;
  const int unit_type = button_unit_type_get(but);

  return but_is_unit_radians_ex(unit, unit_type);
}

/* -------------------------------------------------------------------- */
/** \name Window Matrix
 * \{ */

void block_to_region_fl(const ARegion *region, const Block *block, float *x, float *y)
{
  const int getsizex = BLI_rcti_size_x(&region->winrct) + 1;
  const int getsizey = BLI_rcti_size_y(&region->winrct) + 1;

  float gx = *x;
  float gy = *y;

  if (block->panel) {
    gx += block->panel->ofsx;
    gy += block->panel->ofsy;
  }

  *x = float(getsizex) *
       (0.5f + 0.5f * (gx * block->winmat[0][0] + gy * block->winmat[1][0] + block->winmat[3][0]));
  *y = float(getsizey) *
       (0.5f + 0.5f * (gx * block->winmat[0][1] + gy * block->winmat[1][1] + block->winmat[3][1]));
}

void block_to_window_fl(const ARegion *region, const Block *block, float *x, float *y)
{
  block_to_region_fl(region, block, x, y);
  *x += region->winrct.xmin;
  *y += region->winrct.ymin;
}

void block_to_window(const ARegion *region, const Block *block, int *x, int *y)
{
  float fx = *x;
  float fy = *y;

  block_to_window_fl(region, block, &fx, &fy);

  *x = int(lround(fx));
  *y = int(lround(fy));
}

void block_to_region_rctf(const ARegion *region,
                          const Block *block,
                          rctf *rct_dst,
                          const rctf *rct_src)
{
  *rct_dst = *rct_src;
  block_to_region_fl(region, block, &rct_dst->xmin, &rct_dst->ymin);
  block_to_region_fl(region, block, &rct_dst->xmax, &rct_dst->ymax);
}

void block_to_window_rctf(const ARegion *region,
                          const Block *block,
                          rctf *rct_dst,
                          const rctf *rct_src)
{
  *rct_dst = *rct_src;
  block_to_window_fl(region, block, &rct_dst->xmin, &rct_dst->ymin);
  block_to_window_fl(region, block, &rct_dst->xmax, &rct_dst->ymax);
}

float block_to_window_scale(const ARegion *region, const Block *block)
{
  /* We could have function for this to avoid dummy arg. */
  float min_y = 0, max_y = 1;
  float dummy_x = 0.0f;
  block_to_window_fl(region, block, &dummy_x, &min_y);
  dummy_x = 0.0f;
  block_to_window_fl(region, block, &dummy_x, &max_y);
  return max_y - min_y;
}

void window_to_block_fl(const ARegion *region, const Block *block, float *x, float *y)
{
  const int getsizex = BLI_rcti_size_x(&region->winrct) + 1;
  const int getsizey = BLI_rcti_size_y(&region->winrct) + 1;
  const int sx = region->winrct.xmin;
  const int sy = region->winrct.ymin;

  const float a = 0.5f * float(getsizex) * block->winmat[0][0];
  const float b = 0.5f * float(getsizex) * block->winmat[1][0];
  const float c = 0.5f * float(getsizex) * (1.0f + block->winmat[3][0]);

  const float d = 0.5f * float(getsizey) * block->winmat[0][1];
  const float e = 0.5f * float(getsizey) * block->winmat[1][1];
  const float f = 0.5f * float(getsizey) * (1.0f + block->winmat[3][1]);

  const float px = *x - sx;
  const float py = *y - sy;

  *y = (a * (py - f) + d * (c - px)) / (a * e - d * b);
  *x = (px - b * (*y) - c) / a;

  if (block->panel) {
    *x -= block->panel->ofsx;
    *y -= block->panel->ofsy;
  }
}

void window_to_block_rctf(const ARegion *region,
                          const Block *block,
                          rctf *rct_dst,
                          const rctf *rct_src)
{
  *rct_dst = *rct_src;
  window_to_block_fl(region, block, &rct_dst->xmin, &rct_dst->ymin);
  window_to_block_fl(region, block, &rct_dst->xmax, &rct_dst->ymax);
}

void window_to_block(const ARegion *region, const Block *block, int *x, int *y)
{
  float fx = *x;
  float fy = *y;

  window_to_block_fl(region, block, &fx, &fy);

  *x = int(lround(fx));
  *y = int(lround(fy));
}

void window_to_region(const ARegion *region, int *x, int *y)
{
  *x -= region->winrct.xmin;
  *y -= region->winrct.ymin;
}

void window_to_region_rcti(const ARegion *region, rcti *rect_dst, const rcti *rct_src)
{
  rect_dst->xmin = rct_src->xmin - region->winrct.xmin;
  rect_dst->xmax = rct_src->xmax - region->winrct.xmin;
  rect_dst->ymin = rct_src->ymin - region->winrct.ymin;
  rect_dst->ymax = rct_src->ymax - region->winrct.ymin;
}

void window_to_region_rctf(const ARegion *region, rctf *rect_dst, const rctf *rct_src)
{
  rect_dst->xmin = rct_src->xmin - region->winrct.xmin;
  rect_dst->xmax = rct_src->xmax - region->winrct.xmin;
  rect_dst->ymin = rct_src->ymin - region->winrct.ymin;
  rect_dst->ymax = rct_src->ymax - region->winrct.ymin;
}

void region_to_window(const ARegion *region, int *x, int *y)
{
  *x += region->winrct.xmin;
  *y += region->winrct.ymin;
}

void region_to_window(
    const ARegion *region, int region_x, int region_y, int *r_window_x, int *r_window_y)
{
  *r_window_x = region_x + region->winrct.xmin;
  *r_window_y = region_y + region->winrct.ymin;
}

int Block::but_index(const Button *but) const
{
  BLI_assert(!this->buttons_ptrs.is_empty() && but);
  auto index = std::distance(
      this->buttons_ptrs.begin(),
      std::ranges::find_if(this->buttons_ptrs, [but](const std::unique_ptr<Button> &test) {
        return test.get() == but;
      }));
  BLI_assert(index != std::distance(this->buttons_ptrs.begin(), this->buttons_ptrs.end()));
  return index;
}

Button *Block::next_but(const Button *but) const
{
  const int idx = this->but_index(but) + 1;
  return idx < this->buttons_ptrs.size() ? this->buttons_ptrs[idx].get() : nullptr;
}

Button *Block::prev_but(const Button *but) const
{
  const int idx = this->but_index(but) - 1;
  return idx >= 0 ? this->buttons_ptrs[idx].get() : nullptr;
}

void Block::remove_but(const Button *but)
{
  int64_t target_index = this->but_index(but);
  this->buttons_ptrs.remove(target_index);
}

Button *Block::first_but() const
{
  return !this->buttons_ptrs.is_empty() ? this->buttons_ptrs.first().get() : nullptr;
}

Button *Block::last_but() const
{
  return !this->buttons_ptrs.is_empty() ? this->buttons_ptrs.last().get() : nullptr;
}

static void update_flexible_spacing(const ARegion *region, Block *block)
{
  int sepr_flex_len = 0;
  for (const Button &but : block->buttons()) {
    if (but.type == ButtonType::SeprSpacer) {
      sepr_flex_len++;
    }
  }

  if (sepr_flex_len == 0) {
    return;
  }

  rcti rect;
  button_to_pixelrect(&rect, region, block, block->buttons_ptrs.last().get());
  const float buttons_width = std::ceil(float(rect.xmax) + 8.0f * UI_SCALE_FAC);
  const float region_width = float(region->winx);

  if (region_width <= buttons_width) {
    return;
  }

  /* We could get rid of this loop if we agree on a max number of spacer */
  Vector<int, 8> spacers_pos;
  for (const Button &but : block->buttons()) {
    if (but.type == ButtonType::SeprSpacer) {
      button_to_pixelrect(&rect, region, block, &but);
      spacers_pos.append(rect.xmax + int(8.0f * UI_SCALE_FAC));
    }
  }

  const float view_scale_x = view2d_scale_get_x(&region->v2d);
  const float segment_width = region_width / float(sepr_flex_len);
  float offset = 0, remaining_space = region_width - buttons_width;
  int i = 0;
  for (Button &but : block->buttons()) {
    BLI_rctf_translate(&but.rect, std::floor(offset / view_scale_x), 0.0f);
    if (but.type == ButtonType::SeprSpacer) {
      /* How much the next block overlap with the current segment */
      int overlap = ((i == sepr_flex_len - 1) ? buttons_width - spacers_pos[i] :
                                                (spacers_pos[i + 1] - spacers_pos[i]) / 2);
      const int segment_end = segment_width * (i + 1);
      const int spacer_end = segment_end - overlap;
      const int spacer_sta = spacers_pos[i] + offset;
      if (spacer_end > spacer_sta) {
        const float step = min_ff(remaining_space, spacer_end - spacer_sta);
        remaining_space -= step;
        offset += step;
      }
      i++;
    }
  }
  block_bounds_calc(block);
}

static void update_window_matrix(const wmWindow *window, const ARegion *region, Block *block)
{
  /* window matrix and aspect */
  if (region && region->runtime->visible) {
    /* Get projection matrix which includes View2D translation and zoom. */
    GPU_matrix_projection_get(block->winmat);
    block->aspect = 2.0f / fabsf(region->winx * block->winmat[0][0]);
  }
  else {
    /* No sub-window created yet, for menus for example, so we use the main
     * window instead, since buttons are created there anyway. */
    const int2 win_size = WM_window_native_pixel_size(window);
    const rcti winrct = {0, win_size[0] - 1, 0, win_size[1] - 1};

    wmGetProjectionMatrix(block->winmat, &winrct);
    block->aspect = 2.0f / fabsf(win_size[0] * block->winmat[0][0]);
  }
}

void region_winrct_get_no_margin(const ARegion *region, rcti *r_rect)
{
  Block *block = region->runtime->uiblocks.first();
  if (block && (block->flag & BLOCK_LOOP) && (block->flag & BLOCK_PIE_MENU) == 0) {
    BLI_rcti_rctf_copy_floor(r_rect, &block->rect);
    BLI_rcti_translate(r_rect, region->winrct.xmin, region->winrct.ymin);
  }
  else {
    *r_rect = region->winrct;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block Calculation
 * \{ */

void block_translate(Block *block, float x, float y)
{
  for (Button &but : block->buttons()) {
    BLI_rctf_translate(&but.rect, x, y);
  }

  BLI_rctf_translate(&block->rect, x, y);
}

static bool but_is_row_alignment_group(const Button *left, const Button *right)
{
  const bool is_same_align_group = (left->alignnr && (left->alignnr == right->alignnr));
  return is_same_align_group && (left->rect.xmin < right->rect.xmin);
}

static void block_bounds_calc_text(Block *block, float offset)
{
  if (block->buttons_ptrs.is_empty()) {
    return;
  }
  const uiStyle *style = style_get();
  std::unique_ptr<Button> *col_bt;
  int i = 0, j, x1addval = offset;

  const BLFStyle blf_style = fontstyle_blf(&style->widget);
  std::unique_ptr<Button> *end = block->buttons_ptrs.end();

  std::unique_ptr<Button> *init_col_bt = block->buttons_ptrs.begin();
  for (std::unique_ptr<Button> *bt = init_col_bt; bt < end; bt++) {
    if (!ELEM((*bt)->type, ButtonType::Sepr, ButtonType::SeprLine, ButtonType::SeprSpacer)) {
      j = BLF_width(blf_style, (*bt)->drawstr);

      i = std::max(j, i);
    }

    /* Skip all buttons that are in a horizontal alignment group.
     * We don't want to split them apart (but still check the row's width and apply current
     * offsets). */
    if (bt + 1 < end && but_is_row_alignment_group((*bt).get(), bt[1].get())) {
      int width = 0;
      const int alignnr = (*bt)->alignnr;
      for (col_bt = bt; col_bt < end && (*col_bt)->alignnr == alignnr; col_bt++) {
        width += BLI_rctf_size_x(&(*col_bt)->rect);
        (*col_bt)->rect.xmin += x1addval;
        (*col_bt)->rect.xmax += x1addval;
      }
      i = std::max(width, i);
      /* Give the following code the last button in the alignment group, there might have to be a
       * split immediately after. */
      bt = col_bt != end ? col_bt-- : nullptr;
    }

    if (bt < end && (bt + 1 < end) && (*bt)->rect.xmin < bt[1]->rect.xmin) {
      /* End of this column, and it's not the last one. */
      for (col_bt = init_col_bt; (col_bt - 1) != bt; col_bt++) {
        (*col_bt)->rect.xmin = x1addval;
        (*col_bt)->rect.xmax = x1addval + i + block->bounds;

        button_update((*col_bt).get()); /* clips text again */
      }

      /* And we prepare next column. */
      x1addval += i + block->bounds;
      i = 0;
      init_col_bt = col_bt;
    }
  }

  /* Last column. */
  for (col_bt = init_col_bt; col_bt < end; col_bt++) {
    /* Recognize a horizontally arranged alignment group and skip its items. */
    if ((col_bt + 1 < end) && but_is_row_alignment_group((*col_bt).get(), col_bt[1].get())) {
      const int alignnr = (*col_bt)->alignnr;
      for (; col_bt < end && (*col_bt)->alignnr == alignnr; col_bt++) {
        /* pass */
      }
    }
    if (col_bt == end) {
      break;
    }

    (*col_bt)->rect.xmin = x1addval;
    (*col_bt)->rect.xmax = max_ff(x1addval + i + block->bounds, offset + block->minbounds);

    button_update((*col_bt).get()); /* clips text again */
  }
}

void block_bounds_calc(Block *block)
{
  if (block->buttons_ptrs.is_empty()) {
    if (block->panel) {
      block->rect.xmin = 0.0;
      block->rect.xmax = block->panel->sizex;
      block->rect.ymin = 0.0;
      block->rect.ymax = block->panel->sizey;
    }
  }
  else {

    BLI_rctf_init_minmax(&block->rect);

    for (const Button &bt : block->buttons()) {
      BLI_rctf_union(&block->rect, &bt.rect);
    }

    block->rect.xmin -= block->bounds;
    block->rect.ymin -= block->bounds;
    block->rect.xmax += block->bounds;
    block->rect.ymax += block->bounds;
  }

  block->rect.xmax = block->rect.xmin + max_ff(BLI_rctf_size_x(&block->rect), block->minbounds);

  /* hardcoded exception... but that one is annoying with larger safety */
  Button *bt = block->first_but();
  const int xof = ((bt && STRPREFIX(bt->str.c_str(), "ERROR")) ? 10 : 40) * UI_SCALE_FAC;

  block->safety.xmin = block->rect.xmin - xof;
  block->safety.ymin = block->rect.ymin - xof;
  block->safety.xmax = block->rect.xmax + xof;
  block->safety.ymax = block->rect.ymax + xof;
}

static void block_bounds_calc_centered(wmWindow *window, Block *block)
{
  /* NOTE: this is used for the splash where window bounds event has not been
   * updated by ghost, get the window bounds from ghost directly */

  /* Clamp to the window size. */
  const int2 win_size = WM_window_native_pixel_size(window);

  block_bounds_calc(block);

  const int width = BLI_rctf_size_x(&block->rect);
  const int height = BLI_rctf_size_y(&block->rect);

  const int startx = (win_size[0] * 0.5f) - (width * 0.5f);
  const int starty = (win_size[1] * 0.5f) - (height * 0.5f);

  block_translate(block, startx - block->rect.xmin, starty - block->rect.ymin);

  /* now recompute bounds and safety */
  block_bounds_calc(block);
}

static void block_bounds_calc_post_centered(Block *block)
{
  const int2 xy(block->handle->region->winrct.xmin, block->handle->region->winrct.ymin);
  const int margin = int(12.0f * UI_SCALE_FAC);
  block_bounds_calc(block);
  block_translate(block, xy[0] - block->rect.xmin + margin, xy[1] - block->rect.ymin + margin);
  block_bounds_calc(block);
}

static void block_bounds_calc_centered_pie(Block *block)
{
  const int xy[2] = {
      int(block->pie_data->pie_center_spawned[0]),
      int(block->pie_data->pie_center_spawned[1]),
  };

  block_translate(block, xy[0], xy[1]);

  /* now recompute bounds and safety */
  block_bounds_calc(block);
}

static void block_bounds_calc_popup(
    wmWindow *window, Block *block, BlockBoundsCalc bounds_calc, const int xy_init[2], int r_xy[2])
{
  const int oldbounds = block->bounds;

  /* The cursor location which may be adjusted if needed. */
  int xy[2] = {xy_init[0], xy_init[1]};

  /* Place the default button under the cursor. */
  if (bounds_calc == BLOCK_BOUNDS_POPUP_MOUSE) {
    /* Manipulate `xy` to simulate the cursor being positioned where the active-default button is.
     * Use this instead of `block->bounds_offset` so refreshing keeps the popup's location,
     * see: #167690. */
    if (!block->handle->refresh) {
      if (const Button *but = block_active_default_button_find(block)) {
        const int but_offset[2] = {
            int(-(but->rect.xmin + 0.8f * BLI_rctf_size_x(&but->rect))),
            int(-BLI_rctf_cent_y(&but->rect)),
        };
        xy[0] += but_offset[0] - block->bounds_offset[0];
        xy[1] += but_offset[1] - block->bounds_offset[1];
      }
    }
  }

  /* compute mouse position with user defined offset */
  block_bounds_calc(block);

  /* Clamp to the window size. */
  const int2 win_size = WM_window_native_pixel_size(window);

  int oldwidth = BLI_rctf_size_x(&block->rect);
  int oldheight = BLI_rctf_size_y(&block->rect);

  /* first we ensure wide enough text bounds */
  if (bounds_calc == BLOCK_BOUNDS_POPUP_MENU) {
    if (block->flag & BLOCK_LOOP) {
      block->bounds = 2.5f * UI_UNIT_X;
      block_bounds_calc_text(block, block->rect.xmin);
    }
  }

  /* next we recompute bounds */
  block->bounds = oldbounds;
  block_bounds_calc(block);

  /* and we adjust the position to fit within window */
  const int width = BLI_rctf_size_x(&block->rect);
  const int height = BLI_rctf_size_y(&block->rect);

  /* avoid divide by zero below, caused by calling with no UI, but better not crash */
  oldwidth = oldwidth > 0 ? oldwidth : std::max(1, width);
  oldheight = oldheight > 0 ? oldheight : std::max(1, height);

  /* offset block based on mouse position, user offset is scaled
   * along in case we resized the block in block_bounds_calc_text */
  rcti rect;
  const int raw_x = rect.xmin = xy[0] + block->rect.xmin +
                                (block->bounds_offset[0] * width) / oldwidth;
  int raw_y = rect.ymin = xy[1] + block->rect.ymin +
                          (block->bounds_offset[1] * height) / oldheight;
  rect.xmax = rect.xmin + width;
  rect.ymax = rect.ymin + height;

  rcti rect_bounds;
  const int margin = UI_SCREEN_MARGIN;
  rect_bounds.xmin = margin;
  rect_bounds.ymin = margin;
  rect_bounds.xmax = win_size[0] - margin;
  rect_bounds.ymax = win_size[1] - UI_POPUP_MENU_TOP;

  int ofs_dummy[2];
  BLI_rcti_clamp(&rect, &rect_bounds, ofs_dummy);
  block_translate(block, rect.xmin - block->rect.xmin, rect.ymin - block->rect.ymin);

  /* now recompute bounds and safety */
  block_bounds_calc(block);

  /* If given, adjust input coordinates such that they would generate real final popup position.
   * Needed to handle correctly floating panels once they have been dragged around,
   * see #52999. */
  if (r_xy) {
    r_xy[0] = xy[0] + block->rect.xmin - raw_x;
    r_xy[1] = xy[1] + block->rect.ymin - raw_y;
  }
}

void block_bounds_set_normal(Block *block, int addval)
{
  if (block == nullptr) {
    return;
  }

  block->bounds = addval;
  block->bounds_type = BLOCK_BOUNDS;
}

void block_bounds_set_text(Block *block, int addval)
{
  block->bounds = addval;
  block->bounds_type = BLOCK_BOUNDS_TEXT;
}

void block_bounds_set_popup(Block *block, int addval, const int bounds_offset[2])
{
  block->bounds = addval;
  block->bounds_type = BLOCK_BOUNDS_POPUP_MOUSE;
  if (bounds_offset != nullptr) {
    block->bounds_offset[0] = bounds_offset[0];
    block->bounds_offset[1] = bounds_offset[1];
  }
  else {
    block->bounds_offset[0] = 0;
    block->bounds_offset[1] = 0;
  }
}

void block_bounds_set_menu(Block *block, int addval, const int bounds_offset[2])
{
  block->bounds = addval;
  block->bounds_type = BLOCK_BOUNDS_POPUP_MENU;
  if (bounds_offset != nullptr) {
    copy_v2_v2_int(block->bounds_offset, bounds_offset);
  }
  else {
    zero_v2_int(block->bounds_offset);
  }
}

void block_bounds_set_centered(Block *block, int addval)
{
  block->bounds = addval;
  block->bounds_type = BLOCK_BOUNDS_POPUP_CENTER;
}

void block_bounds_set_explicit(Block *block, int minx, int miny, int maxx, int maxy)
{
  block->rect.xmin = minx;
  block->rect.ymin = miny;
  block->rect.xmax = maxx;
  block->rect.ymax = maxy;
  block->bounds_type = BLOCK_BOUNDS_NONE;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Float Precision
 * \{ */

static float but_get_float_precision(Button *but)
{
  if (but->type == ButtonType::Num) {
    return (static_cast<ButtonNumber *>(but))->precision;
  }
  if (but->type == ButtonType::NumSlider) {
    return (static_cast<ButtonNumberSlider *>(but))->precision;
  }
  BLI_assert_unreachable();
  return 1.0f;
}

static float but_get_float_step_size(Button *but)
{
  if (but->type == ButtonType::Num) {
    return (static_cast<ButtonNumber *>(but))->step_size;
  }
  if (but->type == ButtonType::NumSlider) {
    return (static_cast<ButtonNumberSlider *>(but))->step_size;
  }
  BLI_assert_unreachable();
  return 1.0f;
}

static bool but_hide_fraction(Button *but, double value)
{
  /* Hide the fraction if both the value and the step are exact integers. */
  if (floor(value) == value) {
    const float step = but_get_float_step_size(but) * UI_PRECISION_FLOAT_SCALE;

    if (floorf(step) == step) {
      /* Don't hide if it has any unit except frame count. */
      switch (button_unit_type_get(but)) {
        case PROP_UNIT_NONE:
        case PROP_UNIT_TIME:
          return true;

        default:
          return false;
      }
    }
  }

  return false;
}

static int but_calc_float_precision(Button *but, double value)
{
  if (but_hide_fraction(but, value)) {
    return 0;
  }

  int prec = int(but_get_float_precision(but));

  /* first check for various special cases:
   * * If button is radians, we want additional precision (see #39861).
   * * If prec is not set, we fall back to a simple default */
  if (but_is_unit_radians(but) && prec < 5) {
    prec = 5;
  }
  else if (prec == -1) {
    prec = (but->hardmax < 10.001f) ? 3 : 2;
  }
  else {
    CLAMP(prec, 0, UI_PRECISION_FLOAT_MAX);
  }

  return calc_float_precision(prec, value);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Matching from Old Block
 * \{ */

bool button_rna_equals(const Button *a, const Button *b)
{
  return button_rna_equals_ex(a, &b->rnapoin, b->rnaprop, b->rnaindex);
}

bool button_rna_equals_ex(const Button *but,
                          const PointerRNA *ptr,
                          const PropertyRNA *prop,
                          int index)
{
  if (but->rnapoin.data != ptr->data) {
    return false;
  }
  if (but->rnaprop != prop || but->rnaindex != index) {
    return false;
  }

  return true;
}

/* NOTE: if `but->poin` is allocated memory for every `uiDefBut*`, things fail. */
static bool but_equals_old(const Button *but, const Button *oldbut)
{
  if (but->type != oldbut->type) {
    return false;
  }

  if (but->identity_cmp_func) {
    /* If the buttons have their own identity comparator callbacks (and they match), use this to
     * determine equality. */
    if (but->identity_cmp_func && (but->type == oldbut->type) &&
        (but->identity_cmp_func == oldbut->identity_cmp_func))
    {
      /* Test if the comparison is symmetrical (if a == b then b == a), may help catch some issues.
       */
      BLI_assert(but->identity_cmp_func(but, oldbut) == but->identity_cmp_func(oldbut, but));

      return but->identity_cmp_func(but, oldbut);
    }
  }

  /* various properties are being compared here, hopefully sufficient
   * to catch all cases, but it is simple to add more checks later */
  if (but->retval != oldbut->retval) {
    return false;
  }
  if (!button_rna_equals(but, oldbut)) {
    return false;
  }
  if (but->func != oldbut->func) {
    return false;
  }
  /* Compares the contained function pointers. Buttons with different apply functions can be
   * considered to do different things, and as such do not equal each other. */
  if (but->apply_func.target<void(bContext &)>() != oldbut->apply_func.target<void(bContext &)>())
  {
    return false;
  }
  if (but->funcN != oldbut->funcN) {
    return false;
  }
  if (!ELEM(oldbut->func_arg1, oldbut, but->func_arg1)) {
    return false;
  }
  if (!ELEM(oldbut->func_arg2, oldbut, but->func_arg2)) {
    return false;
  }
  if (but->block_create_func != oldbut->block_create_func) {
    return false;
  }
  if (!but->funcN &&
      ((but->poin != oldbut->poin && reinterpret_cast<Button *>(oldbut->poin) != oldbut) ||
       (but->pointype != oldbut->pointype)))
  {
    return false;
  }
  if (but->optype != oldbut->optype) {
    return false;
  }
  if (but->dragtype != oldbut->dragtype) {
    return false;
  }

  if (but->type == ButtonType::ViewItem) {
    ButtonViewItem *but_item = static_cast<ButtonViewItem *>(const_cast<Button *>(but));
    ButtonViewItem *oldbut_item = static_cast<ButtonViewItem *>(const_cast<Button *>(oldbut));
    if (!but_item->view_item || !oldbut_item->view_item ||
        !view_item_matches(*but_item->view_item, *oldbut_item->view_item))
    {
      return false;
    }
  }

  if (but->type == ButtonType::Label) {
    return static_cast<const ButtonLabel *>(but)->label_type ==
           static_cast<const ButtonLabel *>(oldbut)->label_type;
  }

  return true;
}

static Button *but_find_old(Block *block_old,
                            const Button *but_new,
                            const Set<const Button *> &ignore_old_buttons)
{
  for (Button &but : block_old->buttons()) {
    if (!ignore_old_buttons.contains(&but) && but_equals_old(but_new, &but)) {
      return &but;
    }
  }
  return nullptr;
}

Button *button_find_old(Block *block_old, const Button *but_new)
{
  return but_find_old(block_old, but_new, {});
}

static std::optional<int64_t> but_find_old_idx(Block *block_old,
                                               const Button *but_new,
                                               const Set<const Button *> &ignore_old_buttons = {})
{
  int64_t i = 0;
  for (const Button &but : block_old->buttons()) {
    if (!ignore_old_buttons.contains(&but) && but_equals_old(but_new, &but)) {
      return i;
    }
    i++;
  }
  return std::nullopt;
}

Button *button_find_new(Block *block_new, const Button *but_old)
{
  for (Button &but : block_new->buttons()) {
    if (but_equals_old(&but, but_old)) {
      return &but;
    }
  }
  return nullptr;
}

static bool but_extra_icons_equals_old(const ButtonExtraOpIcon *new_extra_icon,
                                       const ButtonExtraOpIcon *old_extra_icon)
{
  return (new_extra_icon->optype_params->optype == old_extra_icon->optype_params->optype) &&
         (new_extra_icon->icon == old_extra_icon->icon);
}

static ButtonExtraOpIcon *but_extra_icon_find_old(const ButtonExtraOpIcon *new_extra_icon,
                                                  const Button *old_but)
{
  for (ButtonExtraOpIcon &op_icon : old_but->extra_op_icons) {
    if (but_extra_icons_equals_old(new_extra_icon, &op_icon)) {
      return &op_icon;
    }
  }
  return nullptr;
}

static void but_extra_icons_update_from_old_but(const Button *new_but, const Button *old_but)
{
  /* Specifically for keeping some state info for the active button. */
  BLI_assert(old_but->active || old_but->semi_modal_state);

  for (ButtonExtraOpIcon &new_extra_icon : new_but->extra_op_icons) {
    ButtonExtraOpIcon *old_extra_icon = but_extra_icon_find_old(&new_extra_icon, old_but);
    /* Keep the highlighting state, and let handling update it later. */
    if (old_extra_icon) {
      new_extra_icon.highlighted = old_extra_icon->highlighted;
    }
  }
}

/**
 * Update pointers and other information in the old active button based on new information in the
 * corresponding new button from the current layout pass.
 *
 * \param oldbut: The button from the last layout pass that will be moved to the new block.
 * \param but: The newly added button with much of the up to date information, to be feed later.
 *
 * \note #Button has ownership of many of its pointers. When the button is freed all these
 * pointers are freed as well, so ownership has to be moved out of \a but in order to free it.
 */
static void but_update_old_active_from_new(Button *oldbut, Button *but)
{
  BLI_assert(oldbut->active || oldbut->semi_modal_state);

  /* flags from the buttons we want to refresh, may want to add more here... */
  const int64_t flag_copy = BUT_REDALERT | BUT_DISABLED | UI_HAS_ICON | UI_SELECT_DRAW;
  const int drawflag_copy = BUT_HAS_QUICK_TOOLTIP | BUT_NO_TOOLTIP;

  /* still stuff needs to be copied */
  oldbut->rect = but->rect;
  oldbut->context = but->context; /* set by Layout */

  /* drawing */
  oldbut->icon = but->icon;
  oldbut->iconadd = but->iconadd;
  oldbut->alignnr = but->alignnr;
  oldbut->custom_data = but->custom_data;

  oldbut->text_direction = but->text_direction;

  /* typically the same pointers, but not on undo/redo */
  /* XXX some menu buttons store button itself in but->poin. Ugly */
  if (oldbut->poin != reinterpret_cast<char *>(oldbut)) {
    std::swap(oldbut->poin, but->poin);
    std::swap(oldbut->func_argN, but->func_argN);
  }

  std::swap(oldbut->apply_func, but->apply_func);

  std::swap(oldbut->pushed_state_func, but->pushed_state_func);

  /* Move tooltip from new to old. */
  std::swap(oldbut->tip_func, but->tip_func);
  std::swap(oldbut->tip_arg, but->tip_arg);
  std::swap(oldbut->tip_custom_func, but->tip_custom_func);
  std::swap(oldbut->tip_arg_free, but->tip_arg_free);
  std::swap(oldbut->tip_quick_func, but->tip_quick_func);

  oldbut->flag = (oldbut->flag & ~flag_copy) | (but->flag & flag_copy);
  oldbut->drawflag = (oldbut->drawflag & ~drawflag_copy) | (but->drawflag & drawflag_copy);

  /* Override status is computed on the new button in #block_end_ex. */
  oldbut->override_status = but->override_status;
  oldbut->dynoverride_target = but->dynoverride_target;

  but_extra_icons_update_from_old_but(but, oldbut);
  std::swap(but->extra_op_icons, oldbut->extra_op_icons);

  std::swap(but->icon_overlay_text, oldbut->icon_overlay_text);

  if (oldbut->type == ButtonType::SearchMenu) {
    ButtonSearch *search_oldbut = static_cast<ButtonSearch *>(oldbut),
                 *search_but = static_cast<ButtonSearch *>(but);

    std::swap(search_oldbut->arg, search_but->arg);
  }
  if (oldbut->type == ButtonType::Label) {
    auto *label_oldbut = static_cast<ButtonLabel *>(oldbut);
    auto *label_but = static_cast<ButtonLabel *>(but);
    std::swap(label_oldbut->wrap_cache, label_but->wrap_cache);
    std::swap(label_oldbut->markdown_cache, label_but->markdown_cache);
    std::swap(label_oldbut->max_lines, label_but->max_lines);
  }

  /* copy hardmin for list rows to prevent 'sticking' highlight to mouse position
   * when scrolling without moving mouse (see #28432) */
  if (ELEM(oldbut->type, ButtonType::Row, ButtonType::ListRow)) {
    oldbut->hardmax = but->hardmax;
  }

  switch (oldbut->type) {
    case ButtonType::Progress: {
      ButtonProgress *progress_oldbut = static_cast<ButtonProgress *>(oldbut);
      ButtonProgress *progress_but = static_cast<ButtonProgress *>(but);
      progress_oldbut->progress_factor = progress_but->progress_factor;
      break;
    }
    case ButtonType::SeprLine: {
      ButtonSeparatorLine *line_oldbut = static_cast<ButtonSeparatorLine *>(oldbut);
      ButtonSeparatorLine *line_but = static_cast<ButtonSeparatorLine *>(but);
      line_oldbut->is_vertical = line_but->is_vertical;
      break;
    }
    case ButtonType::Label: {
      ButtonLabel *label_oldbut = static_cast<ButtonLabel *>(oldbut);
      ButtonLabel *label_but = static_cast<ButtonLabel *>(but);
      label_oldbut->alpha_factor = label_but->alpha_factor;
      break;
    }
    case ButtonType::Scroll: {
      ButtonScrollBar *scroll_oldbut = static_cast<ButtonScrollBar *>(oldbut);
      ButtonScrollBar *scroll_but = static_cast<ButtonScrollBar *>(but);
      scroll_oldbut->visual_height = scroll_but->visual_height;
      break;
    }
    case ButtonType::Image: {
      ButtonImage *image_oldbut = static_cast<ButtonImage *>(oldbut);
      ButtonImage *image_but = static_cast<ButtonImage *>(but);
      std::swap(image_oldbut->key, image_but->key);
      break;
    }
    case ButtonType::ViewItem: {
      ButtonViewItem *view_item_oldbut = static_cast<ButtonViewItem *>(oldbut);
      ButtonViewItem *view_item_newbut = static_cast<ButtonViewItem *>(but);
      view_item_swap_button_pointers(*view_item_newbut->view_item, *view_item_oldbut->view_item);
      std::swap(view_item_newbut->view_item, view_item_oldbut->view_item);
      break;
    }
    case ButtonType::Text: {
      ButtonText *text_oldbut = static_cast<ButtonText *>(oldbut);
      ButtonText *text_newbut = static_cast<ButtonText *>(but);
      std::swap(text_oldbut->rename_func, text_newbut->rename_func);
      std::swap(text_oldbut->rename_full_func, text_newbut->rename_full_func);
      break;
    }
    case ButtonType::ColorBand: {
      ButtonColorBand *colorband_oldbut = static_cast<ButtonColorBand *>(oldbut);
      ButtonColorBand *colorband_newbut = static_cast<ButtonColorBand *>(but);
      std::swap(colorband_oldbut->preview_on_click, colorband_newbut->preview_on_click);
      break;
    }
    case ButtonType::Curve: {
      ButtonCurveMapping *cumap_oldbut = static_cast<ButtonCurveMapping *>(oldbut);
      ButtonCurveMapping *cumap_newbut = static_cast<ButtonCurveMapping *>(but);
      std::swap(cumap_oldbut->preview_on_click, cumap_newbut->preview_on_click);
      break;
    }
    default:
      break;
  }

  /* move/copy string from the new button to the old */
  /* needed for alt+mouse wheel over enums */
  std::swap(but->str, oldbut->str);

  if (but->dragpoin) {
    std::swap(but->dragpoin, oldbut->dragpoin);
  }
  if (but->imb) {
    std::swap(but->imb, oldbut->imb);
  }

  /* NOTE: if layout hasn't been applied yet, it uses old button pointers... */
}

/**
 * Optimization:
 * \a but_old_idx is used to avoid having to lookup the matching button from the old
 * block on every iteration. On most redraws, button order doesn't change, so the index of the new
 * button is the index of the matching old button. Only if they don't match using the expected
 * index, a lookup has to be performed. Even if individual buttons are inserted or removed, likely
 * at some point the following buttons (if any) will match again, so successive indices will
 * produce successive matches again. Think of \a but_old_idx as a cursor that indicates the
 * likely/expected position of the matching button in the old block. This optimization brings
 * the whole button updating to O(n) amortized time instead of O(n^2).
 *
 * \param matched_old_buttons: Collects all previously found matches in the old block. These should
 * be ignored when looking up further matches.
 * \param but_uptr: The owning pointer for the button to update. The pointed to button may be
 * replaced, in which case the function will return true.
 * \param but_old_idx: Index into the old-button vector indicating the likely/expected position of
 * the matching button in the old block, for the optimization explained above. Value is optional
 * because sometimes the expected position of the following matching button can not be determined,
 * in which case a full lookup will have to be performed.
 *
 * \return true when the button pointed to by \a but_uptr is replaced (only done for active
 * buttons).
 */
static bool but_update_from_old_block(Block *block,
                                      Set<const Button *> &matched_old_buttons,
                                      std::unique_ptr<Button> *but_uptr,
                                      std::optional<int64_t> *but_old_idx)
{
  Block *oldblock = block->oldblock;
  Button *but = but_uptr->get();

#if 0
  /* Simple method - search every time. Keep this for easy testing of the "fast path." */
  Button *oldbut = but_find_old(oldblock, but, matched_old_buttons);
  UNUSED_VARS(but_old_p);
#else
  BLI_assert(!but_old_idx->has_value() ||
             oldblock->buttons_ptrs.index_range().contains(**but_old_idx));

  /* As long as old and new buttons are aligned, avoid loop-in-loop (calling #but_find_old). */
  std::unique_ptr<Button> *oldbut_uptr;
  if (but_old_idx->has_value() &&
      /* Ignore previously matched buttons. */
      !matched_old_buttons.contains(oldblock->buttons_ptrs[**but_old_idx].get()) &&
      but_equals_old(but, oldblock->buttons_ptrs[**but_old_idx].get())) [[likely]]
  {
    oldbut_uptr = &oldblock->buttons_ptrs[**but_old_idx];
  }
  else {
    /* Fall back to block search. */
    *but_old_idx = but_find_old_idx(oldblock, but, matched_old_buttons);
    oldbut_uptr = but_old_idx->has_value() ? &oldblock->buttons_ptrs[**but_old_idx] : nullptr;
  }
  /* Increase for next iteration. */
  *but_old_idx = (but_old_idx->has_value() &&
                  (but_old_idx->value() + 1 < oldblock->buttons_ptrs.size())) ?
                     std::optional{but_old_idx->value() + 1} :
                     std::nullopt;
#endif

  bool found_active = false;

  if (!oldbut_uptr) {
    return false;
  }
  Button *oldbut = oldbut_uptr->get();

  BLI_assert(!matched_old_buttons.contains(oldbut));

  if (oldbut->type == ButtonType::TextBox) {
    ButtonTextBox *textbox = static_cast<ButtonTextBox *>(but);
    ButtonTextBox *old_textbox = static_cast<ButtonTextBox *>(oldbut);
    textbox->last_total_lines = old_textbox->last_total_lines;
    /* Steal text wrap cache if the old textbox is not active. */
    if (!(oldbut->active || oldbut->semi_modal_state)) {
      textbox->wrap_cache = std::move(old_textbox->wrap_cache);
      textbox->placeholder_wrap_cache = std::move(old_textbox->placeholder_wrap_cache);
    }
  }

  if (oldbut->active || oldbut->semi_modal_state) {
    /* Move button over from oldblock to new block. */
    oldbut_uptr->swap(*but_uptr);
    BLI_assert(but_uptr->get() == oldbut);
    /* `but` was moved to oldblock, taking oldbut place. */
    BLI_assert(!matched_old_buttons.contains(but));
    matched_old_buttons.add(but);

    /* Add the old button to the button groups in the new block. */
    button_group_replace_but_ptr(block, but, oldbut);
    oldbut->block = block;

    but_update_old_active_from_new(oldbut, but);

    if (!block->butstore.is_empty()) {
      butstore_register_update(block, oldbut, but);
    }

    found_active = true;
  }
  else {
    matched_old_buttons.add(oldbut);
    int64_t flag_copy = BUT_DRAG_MULTI;

    /* Stupid special case: The active button may be inside (as in, overlapped on top) a row
     * button which we also want to keep highlighted then. */
    if (ELEM(but->type, ButtonType::ViewItem, ButtonType::ListRow)) {
      flag_copy |= UI_HOVER;
    }

    but->flag = (but->flag & ~flag_copy) | (oldbut->flag & flag_copy);
  }

  return found_active;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Activation & Execution
 * \{ */

bool button_active_only_ex(
    const bContext *C, ARegion *region, Block *block, Button *but, const bool remove_on_failure)
{
  bool activate = false, found = false, isactive = false;

  Block *oldblock = block->oldblock;
  if (!oldblock) {
    activate = true;
  }
  else {
    Button *oldbut = button_find_old(oldblock, but);
    if (oldbut) {
      found = true;

      if (oldbut->active) {
        isactive = true;
      }
    }
  }
  if ((activate == true) || (found == false)) {
    /* There might still be another active button. */
    Button *old_active = region_find_active_but(region);
    if (old_active) {
      button_active_free(C, old_active);
    }

    button_activate_event(const_cast<bContext *>(C), region, but);
  }
  else if ((found == true) && (isactive == false)) {
    if (remove_on_failure) {
      if (but->layout) {
        layout_remove_but(but->layout, but);
      }
      but_free(C, but);
      block->remove_but(but);
    }
    return false;
  }

  return true;
}

bool button_active_only(const bContext *C, ARegion *region, Block *block, Button *but)
{
  return button_active_only_ex(C, region, block, but, true);
}

bool block_active_only_flagged_buttons(const bContext *C, ARegion *region, Block *block)
{
  /* Running this command before end-block has run, means buttons that open menus
   * won't have those menus correctly positioned, see #83539. */
  BLI_assert(block->endblock);

  bool done = false;
  for (Button &but : block->buttons()) {
    if (but.flag & BUT_ACTIVATE_ON_INIT) {
      but.flag &= ~BUT_ACTIVATE_ON_INIT;
      if (button_is_editable(&but)) {
        if (button_active_only_ex(C, region, block, &but, false)) {
          done = true;
          break;
        }
      }
    }
  }

  if (done) {
    /* Run this in a second pass since it's possible activating the button
     * removes the buttons being looped over. */
    for (Button &but : block->buttons()) {
      but.flag &= ~BUT_ACTIVATE_ON_INIT;
    }
  }

  return done;
}

void button_execute(const bContext *C, ARegion *region, Button *but)
{
  void *active_back;
  button_execute_begin(const_cast<bContext *>(C), region, but, &active_back);
  /* Value is applied in begin. No further action required. */
  button_execute_end(const_cast<bContext *>(C), region, but, active_back);
}

/* use to check if we need to disable undo, but don't make any changes
 * returns false if undo needs to be disabled. */
static bool but_is_rna_undo(const Button *but)
{
  if (but->rnaprop == nullptr) {
    return true;
  }

  /* No owner or type known. Assume we do not undo push as it may be a property from
   * the preferences stored outside datablocks. */
  if (!but->rnapoin.has_owner_id() || !but->rnapoin.has_type()) {
    return false;
  }

  return ID_CHECK_UNDO(but->rnapoin.owner_id) &&
         RNA_property_undo_check(but->rnaprop, but->rnapoin.type);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Menu Key Accelerators
 * \{ */

/* assigns automatic keybindings to menu items for fast access
 * (underline key in menu) */
static void menu_block_set_keyaccels(Block *block)
{
  uint menu_key_mask = 0;
  int tot_missing = 0;

  /* only do it before bounding */
  if (block->rect.xmin != block->rect.xmax) {
    return;
  }

  for (int pass = 0; pass < 2; pass++) {
    /* 2 Passes: One for first letter only, second for any letter if the first pass fails.
     * Run first pass on all buttons so first word chars always get first priority. */

    for (Button &but : block->buttons()) {
      if (!ELEM(but.type,
                ButtonType::But,
                ButtonType::ButMenu,
                ButtonType::Menu,
                ButtonType::Block,
                ButtonType::Pulldown,
                ButtonType::IconToggle,
                ButtonType::IconToggleN,

                /* For PIE-menus. */
                ButtonType::Row) ||
          (but.flag & UI_HIDDEN))
      {
        continue;
      }

      if (pass == 0 && ELEM(but.type, ButtonType::IconToggle, ButtonType::IconToggleN)) {
        /* Until 4.4, toggles did not get accelerator keys. Ignore them on the first pass to keep
         * the most-used accelerator keys (those on the first letter) the same. In general it seems
         * more desired to give operators priority over toggles. #134492 */
        continue;
      }

      if (but.menu_key != '\0') {
        continue;
      }

      if (but.str.empty()) {
        continue;
      }

      const char *str_pt = but.str.c_str();
      uchar menu_key;
      do {
        menu_key = tolower(*str_pt);
        if ((menu_key >= 'a' && menu_key <= 'z') && !(menu_key_mask & 1 << (menu_key - 'a'))) {
          menu_key_mask |= 1 << (menu_key - 'a');
          break;
        }

        if (pass == 0) {
          /* Skip to next delimiter on first pass (be picky) */
          while (isalpha(*str_pt)) {
            str_pt++;
          }

          if (*str_pt) {
            str_pt++;
          }
        }
        else {
          /* just step over every char second pass and find first usable key */
          str_pt++;
        }
      } while (*str_pt);

      if (*str_pt) {
        but.menu_key = menu_key;
      }
      else {
        /* run second pass */
        tot_missing++;
      }

      /* if all keys have been used just exit, unlikely */
      if (menu_key_mask == (1 << 26) - 1) {
        return;
      }
    }

    /* check if second pass is needed */
    if (!tot_missing) {
      break;
    }
  }
}

void button_add_shortcut(Button *but, const char *shortcut_str, const bool do_strip)
{
  if (do_strip && (but->flag & BUT_HAS_SEP_CHAR)) {
    const size_t sep_index = but->str.find_first_of(UI_SEP_CHAR);
    if (sep_index != std::string::npos) {
      but->str = but->str.substr(0, sep_index);
    }
    but->flag &= ~BUT_HAS_SEP_CHAR;
  }

  /* without this, just allow stripping of the shortcut */
  if (shortcut_str == nullptr) {
    return;
  }

  but->str = fmt::format("{}" UI_SEP_CHAR_S "{}", but->str, shortcut_str);
  but->flag |= BUT_HAS_SEP_CHAR;
  button_update(but);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Find Key Shortcut for Button
 *
 * - #but_event_operator_string (and helpers)
 * - #but_event_property_operator_string
 * \{ */

static std::optional<std::string> but_event_operator_string_from_operator(
    const bContext *C, wmOperatorCallParams *op_call_params)
{
  BLI_assert(op_call_params->optype != nullptr);
  IDProperty *prop = op_call_params->opptr ?
                         static_cast<IDProperty *>(op_call_params->opptr->data) :
                         nullptr;

  return WM_key_event_operator_string(
      C, op_call_params->optype->idname, op_call_params->opcontext, prop, true);
}

static std::optional<std::string> but_event_operator_string_from_menu(const bContext *C,
                                                                      Button *but)
{
  MenuType *mt = button_menutype_get(but);
  BLI_assert(mt != nullptr);

  /* Dummy, name is unimportant. */
  IDProperty *prop_menu = bke::idprop::create_group(__func__).release();
  IDP_AddToGroup(prop_menu, IDP_NewStringMaxSize(mt->idname, sizeof(mt->idname), "name"));

  const std::optional<std::string> result = WM_key_event_operator_string(
      C, "WM_OT_call_menu", wm::OpCallContext::InvokeRegionWin, prop_menu, true);

  IDP_FreeProperty(prop_menu);
  return result;
}

static std::optional<std::string> but_event_operator_string_from_panel(const bContext *C,
                                                                       Button *but)
{
  /** Nearly exact copy of #but_event_operator_string_from_menu */
  PanelType *pt = button_paneltype_get(but);
  BLI_assert(pt != nullptr);

  /* Dummy, name is unimportant. */
  IDProperty *prop_panel = bke::idprop::create_group(__func__).release();
  IDP_AddToGroup(prop_panel, IDP_NewStringMaxSize(pt->idname, sizeof(pt->idname), "name"));
  IDP_AddToGroup(prop_panel, bke::idprop::create("space_type", pt->space_type).release());
  IDP_AddToGroup(prop_panel, bke::idprop::create("region_type", pt->region_type).release());
  BLI_SCOPED_DEFER([&]() { IDP_FreeProperty(prop_panel); });

  for (int i = 0; i < 2; i++) {
    /* FIXME(@ideasman42): We can't reasonably search all configurations - long term. */
    IDP_ReplaceInGroup(prop_panel, bke::idprop::create("keep_open", i).release());
    std::optional<std::string> result = WM_key_event_operator_string(
        C, "WM_OT_call_panel", wm::OpCallContext::InvokeRegionWin, prop_panel, true);
    if (result) {
      return result;
    }
  }

  return std::nullopt;
}

static std::optional<std::string> but_event_operator_string(const bContext *C, Button *but)
{
  if (but->optype != nullptr) {
    wmOperatorCallParams params = {};
    params.optype = but->optype;
    params.opptr = but->opptr;
    params.opcontext = but->opcontext;
    return but_event_operator_string_from_operator(C, &params);
  }
  if (button_menutype_get(but) != nullptr) {
    return but_event_operator_string_from_menu(C, but);
  }
  if (button_paneltype_get(but) != nullptr) {
    return but_event_operator_string_from_panel(C, but);
  }

  return std::nullopt;
}

static std::optional<std::string> but_extra_icon_event_operator_string(
    const bContext *C, const ButtonExtraOpIcon *extra_icon)
{
  wmOperatorType *extra_icon_optype = button_extra_operator_icon_optype_get(extra_icon);

  if (extra_icon_optype) {
    return but_event_operator_string_from_operator(C, extra_icon->optype_params);
  }

  return std::nullopt;
}

static std::optional<std::string> but_event_property_operator_string(const bContext *C,
                                                                     Button *but)
{
  /* Context toggle operator names to check. */

  /* NOTE(@ideasman42): This function could use a refactor to generalize button type to operator
   * relationship as well as which operators use properties. */
  const char *ctx_toggle_opnames[] = {
      "WM_OT_context_toggle",
      "WM_OT_context_toggle_enum",
      "WM_OT_context_cycle_int",
      "WM_OT_context_cycle_enum",
      "WM_OT_context_cycle_array",
      "WM_OT_context_menu_enum",
      nullptr,
  };

  const char *ctx_enum_opnames[] = {
      "WM_OT_context_set_enum",
      nullptr,
  };

  const char *ctx_enum_opnames_for_Area_ui_type[] = {
      "SCREEN_OT_space_type_set_or_cycle",
      nullptr,
  };

  const char **opnames = ctx_toggle_opnames;
  int opnames_len = ARRAY_SIZE(ctx_toggle_opnames);

  int prop_enum_value = -1;
  bool prop_enum_value_ok = false;
  bool prop_enum_value_is_int = false;
  const char *prop_enum_value_id = "value";
  PointerRNA *ptr = &but->rnapoin;
  PropertyRNA *prop = but->rnaprop;
  int prop_index = but->rnaindex;
  if ((but->type == ButtonType::ButMenu) && (but->block->handle != nullptr)) {
    Button *but_parent = but->block->handle->popup_create_vars.but;
    if ((but_parent && but_parent->rnaprop) &&
        (RNA_property_type(but_parent->rnaprop) == PROP_ENUM) &&
        ELEM(but_parent->menu_create_func,
             def_but_rna__menu,
             def_but_rna__panel_type,
             def_but_rna__menu_type))
    {
      prop_enum_value = but->retval;
      ptr = &but_parent->rnapoin;
      prop = but_parent->rnaprop;
      prop_enum_value_ok = true;

      opnames = ctx_enum_opnames;
      opnames_len = ARRAY_SIZE(ctx_enum_opnames);
    }
  }
  /* Don't use the button again. */
  but = nullptr;

  if (prop == nullptr) {
    return std::nullopt;
  }

  /* This version is only for finding hotkeys for properties.
   * These are set via a data-path which is appended to the context,
   * manipulated using operators (see #ctx_toggle_opnames). */

  if (ptr->owner_id) {
    ID *id = ptr->owner_id;

    if (GS(id->name) == ID_SCR) {
      if (RNA_struct_is_a(ptr->type, RNA_Area)) {
        /* data should be directly on here... */
        const char *prop_id = RNA_property_identifier(prop);
        /* Hack since keys access 'type', UI shows 'ui_type'. */
        if (STREQ(prop_id, "ui_type")) {
          prop_id = "type";
          prop_enum_value >>= 16;
          prop = RNA_struct_find_property(ptr, prop_id);
          prop_index = -1;

          if (prop_enum_value == -1) {
            /* Get the current value for Editor menu. #100652 */
            prop_enum_value = RNA_property_enum_get(ptr, prop);
            prop_enum_value_ok = (prop_enum_value != -1);
          }

          opnames = ctx_enum_opnames_for_Area_ui_type;
          opnames_len = ARRAY_SIZE(ctx_enum_opnames_for_Area_ui_type);
          prop_enum_value_id = "space_type";
          prop_enum_value_is_int = true;
        }
      }
    }
  }

  /* There may be multiple data-paths to the same properties,
   * support different variations so key bindings are properly detected no matter which are used.
   */
  Vector<std::string, 2> data_path_variations;

  {
    std::optional<std::string> data_path = WM_context_path_resolve_property_full(
        C, ptr, prop, prop_index);

    /* Always iterate once, even if data-path isn't set. */
    data_path_variations.append(data_path.value_or(""));

    if (data_path.has_value()) {
      StringRef data_path_ref = StringRef(data_path.value());
      if (data_path_ref.startswith("scene.tool_settings.")) {
        data_path_variations.append(data_path_ref.drop_known_prefix("scene."));
      }
    }
  }

  /* We have a data-path! */
  for (int data_path_index = 0; data_path_index < data_path_variations.size(); data_path_index++) {
    const StringRefNull data_path = data_path_variations[data_path_index];
    if (!data_path.is_empty() || (prop_enum_value_ok && prop_enum_value_id)) {
      /* Create a property to host the "data_path" property we're sending to the operators. */
      IDProperty *prop_path = bke::idprop::create_group(__func__).release();
      BLI_SCOPED_DEFER([&]() { IDP_FreeProperty(prop_path); });
      if (!data_path.is_empty()) {
        IDP_AddToGroup(prop_path, bke::idprop::create("data_path", data_path).release());
      }
      if (prop_enum_value_ok) {
        Vector<EnumPropertyItem> items_buffer;
        const Span<EnumPropertyItem> item = RNA_property_enum_items(
            const_cast<bContext *>(C), ptr, prop, items_buffer);
        const int index = RNA_enum_from_value(item, prop_enum_value);
        if (index != -1) {
          IDProperty *prop_value;
          if (prop_enum_value_is_int) {
            const int value = item[index].value;
            prop_value = bke::idprop::create(prop_enum_value_id, value).release();
          }
          else {
            prop_value = bke::idprop::create(prop_enum_value_id, item[index].identifier).release();
          }
          IDP_AddToGroup(prop_path, prop_value);
        }
        else {
          opnames_len = 0; /* Do nothing. */
        }
      }

      /* check each until one works... */

      for (int i = 0; (i < opnames_len) && (opnames[i]); i++) {
        const std::optional<std::string> str = WM_key_event_operator_string(
            C, opnames[i], wm::OpCallContext::InvokeRegionWin, prop_path, false);
        if (str) {
          return str;
        }
      }
    }
  }

  return std::nullopt;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Pie Menu Direction
 *
 * This goes in a seemingly weird pattern:
 *
 * <pre>
 *     4
 *  5     6
 * 1       2
 *  7     8
 *     3
 * </pre>
 *
 * but it's actually quite logical. It's designed to be 'upwards compatible'
 * for muscle memory so that the menu item locations are fixed and don't move
 * as new items are added to the menu later on. It also optimizes efficiency -
 * a radial menu is best kept symmetrical, with as large an angle between
 * items as possible, so that the gestural mouse movements can be fast and inexact.
 *
 * It starts off with two opposite sides for the first two items
 * then joined by the one below for the third (this way, even with three items,
 * the menu seems to still be 'in order' reading left to right). Then the fourth is
 * added to complete the compass directions. From here, it's just a matter of
 * subdividing the rest of the angles for the last 4 items.
 *
 * --Matt 07/2006
 * \{ */

const char radial_dir_order[8] = {
    UI_RADIAL_W,
    UI_RADIAL_E,
    UI_RADIAL_S,
    UI_RADIAL_N,
    UI_RADIAL_NW,
    UI_RADIAL_NE,
    UI_RADIAL_SW,
    UI_RADIAL_SE,
};

const char radial_dir_to_numpad[8] = {8, 9, 6, 3, 2, 1, 4, 7};
const short radial_dir_to_angle[8] = {90, 45, 0, 315, 270, 225, 180, 135};

static std::string but_pie_direction_string(const Button *but)
{
  BLI_assert(but->pie_dir < ARRAY_SIZE(radial_dir_to_numpad));
  return fmt::to_string(int(radial_dir_to_numpad[but->pie_dir]));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Menu Block Shortcuts
 * \{ */

static void menu_block_set_keymaps(const bContext *C, Block *block)
{
  BLI_assert(block->flag & (BLOCK_LOOP | BLOCK_SHOW_SHORTCUT_ALWAYS));

  /* only do it before bounding */
  if (block->rect.xmin != block->rect.xmax) {
    return;
  }
  if (block->name == "splash") {
    return;
  }

  if (block->flag & BLOCK_PIE_MENU) {
    for (Button &but : block->buttons()) {
      if (but.pie_dir != UI_RADIAL_NONE) {
        const std::string str = but_pie_direction_string(&but);
        button_add_shortcut(&but, str.c_str(), false);
      }
    }
  }
  else {
    for (Button &but : block->buttons()) {
      if (block->flag & BLOCK_SHOW_SHORTCUT_ALWAYS) {
        /* Skip icon-only buttons (as used in the toolbar). */
        if (but.drawstr[0] == '\0') {
          continue;
        }
        if (((block->flag & BLOCK_POPOVER) == 0) && but_is_tool(&but)) {
          /* For non-popovers, shown in shortcut only
           * (has special shortcut handling code). */
          continue;
        }
      }
      else if (but.emboss != EmbossType::Pulldown) {
        continue;
      }

      if (const std::optional<std::string> str = but_event_operator_string(C, &but)) {
        button_add_shortcut(&but, str->c_str(), false);
      }
      else if (const std::optional<std::string> str = but_event_property_operator_string(C, &but))
      {
        button_add_shortcut(&but, str->c_str(), false);
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Library Override Flag
 * \{ */

void button_override_flag(Button &but)
{
  if (flag_is_set(but.override_status.status, eRNAOverrideStatus::DynOverridden)) {
    but.flag |= BUT_DYNAMIC_OVERRIDDEN;
  }
  else {
    but.flag &= ~BUT_DYNAMIC_OVERRIDDEN;
  }

  if (flag_is_set(but.override_status.status, eRNAOverrideStatus::LibOverridden)) {
    but.flag |= BUT_OVERRIDDEN;
  }
  else {
    but.flag &= ~BUT_OVERRIDDEN;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Extra Operator Icons
 *
 * Extra icons are shown on the right hand side of buttons. They can be clicked to invoke custom
 * operators.
 * There are some predefined here, which get added to buttons automatically based on button data
 * (type, flags, state, etc).
 * \{ */

/**
 * Predefined types for generic extra operator icons (ButtonExtraOpIcon).
 */
enum PredefinedExtraOpIconType {
  PREDEFINED_EXTRA_OP_ICON_NONE = 1,
  PREDEFINED_EXTRA_OP_ICON_CLEAR,
  PREDEFINED_EXTRA_OP_ICON_EYEDROPPER,
  PREDEFINED_EXTRA_OP_ICON_BONE_EYEDROPPER
};

static PointerRNA *but_extra_operator_icon_add_ptr(Button *but,
                                                   wmOperatorType *optype,
                                                   wm::OpCallContext opcontext,
                                                   int icon)
{
  auto *extra_op_icon = MEM_new_zeroed<ButtonExtraOpIcon>(__func__);

  extra_op_icon->icon = icon;
  extra_op_icon->optype_params = MEM_new_zeroed<wmOperatorCallParams>(__func__);
  extra_op_icon->optype_params->optype = optype;
  extra_op_icon->optype_params->opptr = MEM_new<PointerRNA>(
      __func__, WM_operator_properties_create_ptr(extra_op_icon->optype_params->optype));
  extra_op_icon->optype_params->opcontext = opcontext;
  extra_op_icon->highlighted = false;
  extra_op_icon->disabled = false;

  BLI_addtail(&but->extra_op_icons, extra_op_icon);

  return extra_op_icon->optype_params->opptr;
}

static void but_extra_operator_icon_free(ButtonExtraOpIcon *extra_icon)
{
  WM_operator_properties_free(extra_icon->optype_params->opptr);
  MEM_delete(extra_icon->optype_params->opptr);
  MEM_delete(extra_icon->optype_params);
  MEM_delete(extra_icon);
}

void button_extra_operator_icons_free(Button *but)
{
  for (ButtonExtraOpIcon &op_icon : but->extra_op_icons.items_mutable()) {
    but_extra_operator_icon_free(&op_icon);
  }
  but->extra_op_icons.clear_no_delete();
}

PointerRNA *button_extra_operator_icon_add(Button *but,
                                           const StringRefNull opname,
                                           wm::OpCallContext opcontext,
                                           int icon)
{
  wmOperatorType *optype = WM_operatortype_find(opname.c_str(), false);

  if (optype) {
    return but_extra_operator_icon_add_ptr(but, optype, opcontext, icon);
  }

  return nullptr;
}

wmOperatorType *button_extra_operator_icon_optype_get(const ButtonExtraOpIcon *extra_icon)
{
  return extra_icon ? extra_icon->optype_params->optype : nullptr;
}

PointerRNA *button_extra_operator_icon_opptr_get(const ButtonExtraOpIcon *extra_icon)
{
  return extra_icon->optype_params->opptr;
}

static bool but_icon_extra_is_visible_text_clear(const Button *but)
{
  BLI_assert(but->type == ButtonType::Text);
  return ((but->flag & BUT_VALUE_CLEAR) && but->drawstr[0]);
}

static bool but_icon_extra_is_visible_search_unlink(const Button *but)
{
  BLI_assert(ELEM(but->type, ButtonType::SearchMenu));
  return ((but->editstr == nullptr) && (but->drawstr[0] != '\0') && (but->flag & BUT_VALUE_CLEAR));
}

static bool but_icon_extra_is_visible_search_eyedropper(Button *but)
{
  BLI_assert(but->type == ButtonType::SearchMenu && (but->flag & BUT_VALUE_CLEAR));

  if (but->rnaprop == nullptr) {
    return false;
  }

  StructRNA *type = RNA_property_pointer_type(&but->rnapoin, but->rnaprop);
  const short idcode = RNA_type_to_ID_code(type);

  return ((but->editstr == nullptr) && (idcode == ID_OB || OB_DATA_SUPPORT_ID(idcode)));
}

static bool but_icon_extra_is_visible_bone_eyedropper(Button *but)
{
  if (but->type != ButtonType::SearchMenu || !(but->flag & BUT_VALUE_CLEAR)) {
    return false;
  }
  if (but->editstr != nullptr) {
    return false;
  }
  if (!ELEM(RNA_property_type(but->rnaprop), PROP_STRING, PROP_POINTER)) {
    return false;
  }
  ButtonSearch *search_but = static_cast<ButtonSearch *>(but);
  if (!search_but->rnasearchprop) {
    return false;
  }
  const StructRNA *type = RNA_property_pointer_type(&search_but->rnasearchpoin,
                                                    search_but->rnasearchprop);
  return type == RNA_Bone || type == RNA_EditBone || type == RNA_PoseBone;
}

static PredefinedExtraOpIconType but_icon_extra_get(Button *but)
{
  switch (but->type) {
    case ButtonType::Text:
      if (but_icon_extra_is_visible_text_clear(but)) {
        return PREDEFINED_EXTRA_OP_ICON_CLEAR;
      }
      break;
    case ButtonType::SearchMenu:
      if ((but->flag & BUT_VALUE_CLEAR) == 0) {
        /* pass */
      }
      else if (but_icon_extra_is_visible_search_unlink(but)) {
        return PREDEFINED_EXTRA_OP_ICON_CLEAR;
      }
      else if (but_icon_extra_is_visible_search_eyedropper(but)) {
        return PREDEFINED_EXTRA_OP_ICON_EYEDROPPER;
      }
      else if (but_icon_extra_is_visible_bone_eyedropper(but)) {
        return PREDEFINED_EXTRA_OP_ICON_BONE_EYEDROPPER;
      }
      break;
    default:
      break;
  }

  return PREDEFINED_EXTRA_OP_ICON_NONE;
}

/**
 * While some extra operator icons have to be set explicitly upon button creating, this code adds
 * some generic ones based on button data. Currently these are mutually exclusive, so there's only
 * ever one predefined extra icon.
 */
static void but_predefined_extra_operator_icons_add(Button *but)
{
  const PredefinedExtraOpIconType extra_icon = but_icon_extra_get(but);
  wmOperatorType *optype = nullptr;
  BIFIconID icon = ICON_NONE;

  switch (extra_icon) {
    case PREDEFINED_EXTRA_OP_ICON_EYEDROPPER: {
      static wmOperatorType *id_eyedropper_ot = nullptr;
      if (!id_eyedropper_ot) {
        id_eyedropper_ot = WM_operatortype_find("UI_OT_eyedropper_id", false);
      }
      BLI_assert(id_eyedropper_ot);

      optype = id_eyedropper_ot;
      icon = ICON_EYEDROPPER;

      break;
    }
    case PREDEFINED_EXTRA_OP_ICON_BONE_EYEDROPPER: {
      static wmOperatorType *id_eyedropper_ot = nullptr;
      if (!id_eyedropper_ot) {
        id_eyedropper_ot = WM_operatortype_find("UI_OT_eyedropper_bone", false);
      }
      BLI_assert(id_eyedropper_ot);

      optype = id_eyedropper_ot;
      icon = ICON_EYEDROPPER;
      break;
    }
    case PREDEFINED_EXTRA_OP_ICON_CLEAR: {
      static wmOperatorType *clear_ot = nullptr;
      if (!clear_ot) {
        clear_ot = WM_operatortype_find("UI_OT_button_string_clear", false);
      }
      BLI_assert(clear_ot);

      optype = clear_ot;
      icon = ICON_PANEL_CLOSE;

      break;
    }
    default:
      break;
  }

  if (optype) {
    for (ButtonExtraOpIcon &op_icon : but->extra_op_icons) {
      if ((op_icon.optype_params->optype == optype) && (op_icon.icon == icon)) {
        /* Don't add the same operator icon twice (happens if button is kept alive while active).
         */
        return;
      }
    }
    but_extra_operator_icon_add_ptr(but, optype, wm::OpCallContext::InvokeDefault, icon);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block Ending
 * \{ */

void block_update_from_old(const bContext *C, Block *block)
{
  if (!block->oldblock) {
    return;
  }

  if (block->oldblock->butstore.is_empty() == false) {
    butstore_update(block);
  }

  std::optional<int64_t> but_old_idx = block->oldblock->buttons_ptrs.is_empty() ? std::nullopt :
                                                                                  std::optional{0};
  Set<const Button *> matched_old_buttons;
  matched_old_buttons.reserve(block->oldblock->buttons_ptrs.size());
  for (std::unique_ptr<Button> &but : block->buttons_ptrs) {
    if (but_update_from_old_block(block, matched_old_buttons, &but, &but_old_idx)) {
      button_update(but.get());

      /* redraw dynamic tooltip if we have one open */
      if (but->tip_func) {
        button_tooltip_refresh(const_cast<bContext *>(C), but.get());
      }
    }
  }
  for (Button &but : block->oldblock->buttons()) {
    but_free(C, &but);
  }
  block->oldblock->buttons_ptrs.clear_and_shrink();

  block->auto_open = block->oldblock->auto_open;
  block->auto_open_last = block->oldblock->auto_open_last;
  block->tooltipdisabled = block->oldblock->tooltipdisabled;
  BLI_movelisttolist(&block->color_pickers.list, &block->oldblock->color_pickers.list);

  block->oldblock = nullptr;
}

#ifndef NDEBUG
/**
 * Extra sanity checks for invariants (debug builds only).
 */
static void button_validate(const Button *but)
{
  /* Number buttons must have a click-step,
   * assert instead of correcting the value to ensure the caller knows what they're doing. */
  if (but->type == ButtonType::Num) {
    ButtonNumber *number_but = static_cast<ButtonNumber *>(const_cast<Button *>(but));

    if (ELEM(but->pointype, ButPointerType::Char, ButPointerType::Short, ButPointerType::Int)) {
      BLI_assert(int(number_but->step_size) > 0);
    }
  }
}
#endif

bool button_context_poll_operator_ex(bContext *C,
                                     const Button *but,
                                     const wmOperatorCallParams *optype_params)
{
  bool result;
  int64_t old_but_flag = 0;

  const bContextStore *previous_ctx = CTX_store_get(C);
  if (but) {
    old_but_flag = but->flag;

    /* Temporarily make this button override the active one, in case the poll acts on the active
     * button. */
    const_cast<Button *>(but)->flag |= BUT_ACTIVE_OVERRIDE;

    if (but->context) {
      CTX_store_set(C, but->context);
    }
  }

  result = WM_operator_poll_context(C, optype_params->optype, optype_params->opcontext);

  if (but) {
    BLI_assert_msg((but->flag & ~BUT_ACTIVE_OVERRIDE) == (old_but_flag & ~BUT_ACTIVE_OVERRIDE),
                   "Operator polls shouldn't change button flags");

    const_cast<Button *>(but)->flag = old_but_flag;

    if (but->context) {
      CTX_store_set(C, previous_ctx);
    }
  }

  return result;
}

bool button_context_poll_operator(bContext *C, wmOperatorType *ot, const Button *but)
{
  const wm::OpCallContext opcontext = but ? but->opcontext : wm::OpCallContext::InvokeDefault;
  wmOperatorCallParams params = {};
  params.optype = ot;
  params.opcontext = opcontext;
  return button_context_poll_operator_ex(C, but, &params);
}

static void button_swap_rna_data_for_dynoverride(Button &but,
                                                 const RNAOverrideStatus &override_status)
{
  PointerRNA *rnapoin = &but.rnapoin;
  PropertyRNA *rnaprop = but.rnaprop;
  int rnaindex = but.rnaindex;

  /* Decorator button RNA data also needs to match the 'main' Button RNA data. */
  if (button_is_decorator(&but)) {
    ButtonDecorator &decorator_but = static_cast<ButtonDecorator &>(but);
    rnapoin = &decorator_but.decorated_rnapoin;
    rnaprop = decorator_but.decorated_rnaprop;
    rnaindex = decorator_but.decorated_rnaindex;
  }

  if (!rnapoin->data || !rnaprop) {
    return;
  }

  DynamicOverride *dynoverride = override_status.dynoverride;
  DynamicOverrideRuleIDData *dynoverride_rule = override_status.dynoverride_rule;
  DynamicOverrideRuleProperty *dynoverride_rule_property =
      override_status.dynoverride_rule_property;

  if (!dynoverride || !dynoverride_rule || !dynoverride_rule_property) {
    return;
  }

  PointerRNA dynoverride_rule_ptr = RNA_pointer_create_id_subdata(
      dynoverride->id, RNA_DynamicOverrideRuleIDData, dynoverride_rule);
  PointerRNA dynoverride_rule_data_ptr = RNA_pointer_create_with_parent(
      dynoverride_rule_ptr,
      bke::dynoverride::rule_get_runtime_override_values_rna_struct(*dynoverride_rule),
      dynoverride_rule);
  PropertyRNA *dynoverride_prop = RNA_struct_find_property(
      &dynoverride_rule_data_ptr,
      bke::dynoverride::rule_property_rna_identifier(*dynoverride_rule_property).c_str());
  if (!dynoverride_prop) {
    return;
  }
  but.dynoverride_target.rnapoin = *rnapoin;
  but.dynoverride_target.rnaprop = rnaprop;
  but.dynoverride_target.rnaindex = rnaindex;

  if (button_is_decorator(&but)) {
    /* Decorator buttons keep their 'main' rnapoin/rnaprop unset. */
    ButtonDecorator &decorator_but = static_cast<ButtonDecorator &>(but);
    decorator_but.decorated_rnapoin = dynoverride_rule_data_ptr;
    decorator_but.decorated_rnaprop = dynoverride_prop;
    decorator_but.decorated_rnaindex = rnaindex;
  }
  else {
    but.rnapoin = dynoverride_rule_data_ptr;
    but.rnaprop = dynoverride_prop;
    but.rnaindex = rnaindex;
  }

  /* Only re-enable disabled buttons if their original data (the dynoverride target) was not
   * editable. Otherwise, we'd also cancel disabling from other sources (like disabled layouts
   * e.g.). */
  if (!RNA_property_editable(&but.dynoverride_target.rnapoin, but.dynoverride_target.rnaprop)) {
    button_flag_disable(&but, BUT_DISABLED);
    const char *info;
    if (!RNA_property_editable_info(&but.rnapoin, dynoverride_prop, &info)) {
      button_disable(&but, info);
    }
  }

  button_update(&but);
}

void block_post_layout_callbacks_exec(const bContext *C, ARegion *region, Block *block)
{
  BLI_assert(region);
  BLI_assert(block->active);
  for (const std::function<void(const bContext &C, ui::Block &block)> &callback :
       region->runtime->post_block_layout_fns)
  {
    if (!block_is_search_only(block)) {
      callback(*C, *block);
    }
  }
  block->post_block_layout_fns_pending = false;
}

void block_end_ex(const bContext *C,
                  Main *bmain,
                  wmWindow *window,
                  Scene *scene,
                  ARegion *region,
                  Depsgraph *depsgraph,
                  Block *block,
                  const int xy[2],
                  int r_xy[2],
                  bool postpone_callbacks)
{
  BLI_assert(block->active);

  /* Extend button data. This needs to be done before the block updating. */
  for (Button &but : block->buttons()) {
    but_predefined_extra_operator_icons_add(&but);

    if (button_is_decorator(&but)) {
      /* Decorator buttons keep their 'main' rnapoin/rnaprop unset. */
      ButtonDecorator &decorator_but = static_cast<ButtonDecorator &>(but);
      but.override_status = RNA_property_override_status(bmain,
                                                         scene,
                                                         &decorator_but.decorated_rnapoin,
                                                         decorator_but.decorated_rnaprop,
                                                         decorator_but.decorated_rnaindex);
    }
    else {
      but.override_status = RNA_property_override_status(
          bmain, scene, &but.rnapoin, but.rnaprop, but.rnaindex);
    }
    /* For dynamically overridden RNA data, the 'active' button RNA data is replaced by the
     * matching one from the dynamic override. */
    if (flag_is_set(but.override_status.status, eRNAOverrideStatus::DynOverridden)) {
      button_swap_rna_data_for_dynoverride(but, but.override_status);
    }
  }

  block_update_from_old(C, block);

  /* inherit flags from 'old' buttons that was drawn here previous, based
   * on matching buttons, we need this to make button event handling non
   * blocking, while still allowing buttons to be remade each redraw as it
   * is expected by blender code */
  for (Button &but : block->buttons()) {
    /* temp? Proper check for graying out */
    if (but.optype) {
      wmOperatorType *ot = but.optype;

      if (ot == nullptr || !button_context_poll_operator(const_cast<bContext *>(C), ot, &but)) {
        but.flag |= BUT_DISABLED;
      }
    }

    for (ButtonExtraOpIcon &op_icon : but.extra_op_icons) {
      if (!button_context_poll_operator_ex(const_cast<bContext *>(C), &but, op_icon.optype_params))
      {
        op_icon.disabled = true;
      }
    }

    const AnimationEvalContext anim_eval_context = BKE_animsys_eval_context_construct(
        depsgraph, (scene) ? BKE_scene_frame_get(scene) : 0.0f);
    button_anim_flag(&but, &anim_eval_context);
    button_override_flag(but);
    if (button_is_decorator(&but)) {
      button_anim_decorate_update_from_flag(static_cast<ButtonDecorator *>(&but));
    }

#ifndef NDEBUG
    button_validate(&but);
#endif
  }

  /* handle pending stuff */
  if (block->layouts.first_) {
    block_layout_resolve(block);
  }
  block_align_calc(block, region);
  if ((block->flag & BLOCK_LOOP) && (block->flag & BLOCK_NUMSELECT) &&
      (block->flag & BLOCK_NO_ACCELERATOR_KEYS) == 0)
  {
    menu_block_set_keyaccels(block); /* could use a different flag to check */
  }

  if (block->flag & (BLOCK_LOOP | BLOCK_SHOW_SHORTCUT_ALWAYS)) {
    menu_block_set_keymaps(C, block);
  }

  /* after keymaps! */
  switch (block->bounds_type) {
    case BLOCK_BOUNDS_NONE:
      break;
    case BLOCK_BOUNDS:
      block_bounds_calc(block);
      break;
    case BLOCK_BOUNDS_TEXT:
      block_bounds_calc_text(block, 0.0f);
      break;
    case BLOCK_BOUNDS_POPUP_CENTER:
      if (block->handle->grab_xy_prev[0] == 0 && block->handle->grab_xy_prev[1] == 0) {
        block_bounds_calc_centered(window, block);
      }
      else {
        block_bounds_calc_post_centered(block);
      }
      break;
    case BLOCK_BOUNDS_PIE_CENTER:
      block_bounds_calc_centered_pie(block);
      break;

      /* fallback */
    case BLOCK_BOUNDS_POPUP_MOUSE:
    case BLOCK_BOUNDS_POPUP_MENU:
      block_bounds_calc_popup(window, block, block->bounds_type, xy, r_xy);
      break;
  }

  /* Update bounds of all views in this block. If this block is a panel, this will be done later in
   * #panels_end(), because buttons are offset there. */
  if (!block->panel) {
    block_views_end(region, block);
  }

  if (block->rect.xmin == 0.0f && block->rect.xmax == 0.0f) {
    block_bounds_set_normal(block, 0);
  }
  if (block->flag & BUT_ALIGN) {
    block_align_end(block);
  }

  update_flexible_spacing(region, block);

  block->endblock = true;
  if (!postpone_callbacks) {
    /* Post layout callbacks are stored in region data, skip blocks created without a region (like
     * the `F3` search menu).  */
    if (region) {
      block_post_layout_callbacks_exec(C, region, block);
    }
  }
  else {
    block->post_block_layout_fns_pending = true;
  }
}

void block_end(const bContext *C, Block *block, bool postpone_callbacks)
{
  wmWindow *window = CTX_wm_window(C);

  block_end_ex(C,
               CTX_data_main(C),
               window,
               CTX_data_scene(C),
               CTX_wm_region(C),
               CTX_data_depsgraph_pointer(C),
               block,
               window->runtime->eventstate->xy,
               nullptr,
               postpone_callbacks);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block Drawing
 * \{ */

void fontscale(float *points, float aspect)
{
  *points /= aspect;
}

void button_to_pixelrect(rcti *rect, const ARegion *region, const Block *block, const Button *but)
{
  *rect = rect_to_pixelrect(region, block, (but) ? &but->rect : &block->rect);
}

rcti rect_to_pixelrect(const ARegion *region, const Block *block, const rctf *src_rect)
{
  rctf rectf;
  block_to_window_rctf(region, block, &rectf, src_rect);
  rcti recti;
  BLI_rcti_rctf_copy_round(&recti, &rectf);
  BLI_rcti_translate(&recti, -region->winrct.xmin, -region->winrct.ymin);
  return recti;
}

static bool but_pixelrect_in_view(const ARegion *region, const rcti *rect)
{
  rcti rect_winspace = *rect;
  BLI_rcti_translate(&rect_winspace, region->winrct.xmin, region->winrct.ymin);
  return BLI_rcti_isect(&region->winrct, &rect_winspace, nullptr);
}

void block_draw(const bContext *C, Block *block)
{
  uiStyle style = *style_get_dpi(); /* XXX pass on as arg */

  /* get menu region or area region */
  ARegion *region = CTX_wm_region_popup(C);
  if (!region) {
    region = CTX_wm_region(C);
  }

  if (!block->endblock) {
    block_end(C, block);
  }

  /* we set this only once */
  GPU_blend(GPU_BLEND_ALPHA);

  /* scale fonts */
  fontscale(&style.paneltitle.points, block->aspect);
  fontscale(&style.grouplabel.points, block->aspect);
  fontscale(&style.widget.points, block->aspect);
  fontscale(&style.tooltip.points, block->aspect);

  /* scale block min/max to rect */
  rcti rect;
  button_to_pixelrect(&rect, region, block, nullptr);

  /* pixel space for AA widgets */
  GPU_matrix_push_projection();
  GPU_matrix_push();
  GPU_matrix_identity_set();

  wmOrtho2_region_pixelspace(region);

  int scissor[4];
  GPU_scissor_get(scissor);

  /* back */
  if (block->flag & BLOCK_PIE_MENU) {
    draw_pie_center(block);
  }
  else if (block->flag & BLOCK_POPOVER) {
    draw_popover_back(region, &style, block, &rect);
  }
  else if (block->flag & BLOCK_LOOP) {
    draw_menu_back(&style, block, &rect);
  }
  else if (block->panel) {
    draw_aligned_panel(region,
                       &style,
                       block,
                       &rect,
                       panel_category_tabs_is_visible(region),
                       panel_should_show_background(region, block->panel->type),
                       region->flag & RGN_FLAG_SEARCH_FILTER_ACTIVE);
  }
  /* Shared layout panel backdrop style between redo region and popups. */
  if (block->panel && ELEM(region->regiontype, RGN_TYPE_HUD, RGN_TYPE_TEMPORARY)) {
    /* TODO: Add as theme color. */
    float subpanel_backcolor[4]{0.2f, 0.3f, 0.33f, 0.05f};
    const bTheme *btheme = theme::theme_get();
    const float aspect = block->panel->runtime->block->aspect;
    const float radius = btheme->tui.panel_roundness * U.widget_unit * 0.5f / aspect;
    draw_layout_panels_backdrop(region, block->panel, radius, subpanel_backcolor);
  }

  BLF_batch_draw_begin();
  widgetbase_draw_cache_begin();

  if (block->flag & (BLOCK_CLIPTOP | BLOCK_CLIPBOTTOM)) {
    const int arrow_size = UI_MENU_SCROLL_MOUSE / block->aspect;
    const int ymax = rect.ymax - ((block->flag & BLOCK_CLIPTOP) ? arrow_size : 0.0f);
    const int ymin = rect.ymin + ((block->flag & BLOCK_CLIPBOTTOM) ? arrow_size : 0.0f);
    GPU_scissor(rect.xmin, ymin, BLI_rcti_size_x(&rect), ymax - ymin);
  }
  /* widgets */
  for (Button &but : block->buttons()) {
    if (but.flag & (UI_HIDDEN | UI_SCROLLED)) {
      continue;
    }

    button_to_pixelrect(&rect, region, block, &but);
    /* Optimization: Don't draw buttons that are not visible (outside view bounds). */
    if (!but_pixelrect_in_view(region, &rect)) {
      continue;
    }

    /* Don't draw buttons that are wider than enclosing panel. #150173 */
    if (block->panel && block->panel->sizex > 0) {
      int panel_width = int(ceil(float(block->panel->sizex) / block->aspect));
      if (panel_should_show_background(region, block->panel->type)) {
        panel_width -= int(floor(UI_PANEL_MARGIN_X / block->aspect * 2.0f));
      }
      if (BLI_rcti_size_x(&rect) > int(float(panel_width) * 1.2f)) {
        continue;
      }
    }

    /* XXX: figure out why invalid coordinates happen when closing render window */
    /* and material preview is redrawn in main window (temp fix for bug #23848) */
    if (rect.xmin < rect.xmax && rect.ymin < rect.ymax) {
      draw_button(C, region, &style, &but, &rect);
    }
  }

  widgetbase_draw_cache_end();
  BLF_batch_draw_end();
  block_views_draw_overlays(region, block);
  GPU_scissor(scissor[0], scissor[1], scissor[2], scissor[3]);

  /* restore matrix */
  GPU_matrix_pop_projection();
  GPU_matrix_pop();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Message Bus Subscription
 * \{ */

static void block_message_subscribe(ARegion *region, wmMsgBus *mbus, Block *block)
{
  Button *but_prev = nullptr;
  /* possibly we should keep the region this block is contained in? */
  for (Button &but : block->buttons()) {
    if (but.rnapoin.type && but.rnaprop) {
      /* quick check to avoid adding buttons representing a vector, multiple times. */
      if ((but_prev && (but_prev->rnaprop == but.rnaprop) &&
           (but_prev->rnapoin.type == but.rnapoin.type) &&
           (but_prev->rnapoin.data == but.rnapoin.data) &&
           (but_prev->rnapoin.owner_id == but.rnapoin.owner_id)) == false)
      {
        /* TODO: could make this into utility function. */
        wmMsgSubscribeValue value = {};
        value.owner = region;
        value.user_data = region;
        value.notify = ED_region_do_msg_notify_tag_redraw;
        WM_msg_subscribe_rna(mbus, &but.rnapoin, but.rnaprop, &value, __func__);
        but_prev = &but;
      }
    }
  }
}

void region_message_subscribe(ARegion *region, wmMsgBus *mbus)
{
  for (Block &block : region->runtime->uiblocks) {
    block_message_subscribe(region, mbus, &block);
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Pushed State
 * \{ */

int button_is_pushed_ex(Button *but, double *value)
{
  int is_push = 0;
  if (but->pushed_state_func) {
    return but->pushed_state_func(*but);
  }

  if (but->bit) {
    const bool state = !ELEM(
        but->type, ButtonType::ToggleN, ButtonType::IconToggleN, ButtonType::CheckboxN);
    int lvalue;
    UI_GET_BUT_VALUE_INIT(but, *value);
    lvalue = int(*value);
    if (UI_BITBUT_TEST(lvalue, (but->bitnr))) {
      is_push = state;
    }
    else {
      is_push = !state;
    }
  }
  else {
    switch (but->type) {
      case ButtonType::But:
      case ButtonType::HotkeyEvent:
      case ButtonType::KeyEvent:
      case ButtonType::Color:
      case ButtonType::Decorator:
        is_push = -1;
        break;
      case ButtonType::ButToggle:
      case ButtonType::Toggle:
      case ButtonType::IconToggle:
      case ButtonType::Checkbox:
        UI_GET_BUT_VALUE_INIT(but, *value);
        if (*value != double(but->hardmin)) {
          is_push = true;
        }
        break;
      case ButtonType::IconToggleN:
      case ButtonType::ToggleN:
      case ButtonType::CheckboxN:
        UI_GET_BUT_VALUE_INIT(but, *value);
        if (*value == 0.0) {
          is_push = true;
        }
        break;
      case ButtonType::Row:
      case ButtonType::ListRow:
      case ButtonType::Tab:
        if ((but->type == ButtonType::Tab) && but->rnaprop && but->custom_data) {
          /* Button.custom_data points to data this tab represents (e.g. workspace).
           * Button.rnapoin/prop store an active value (e.g. active workspace). */
          if (RNA_property_type(but->rnaprop) == PROP_POINTER) {
            const PointerRNA active_ptr = RNA_property_pointer_get(&but->rnapoin, but->rnaprop);
            if (active_ptr.data == but->custom_data) {
              is_push = true;
            }
          }
          break;
        }
        else if (but->optype) {
          break;
        }

        UI_GET_BUT_VALUE_INIT(but, *value);
        /* support for rna enum buts */
        if (but->rnaprop && (RNA_property_flag(but->rnaprop) & PROP_ENUM_FLAG)) {
          if (int(*value) & int(but->hardmax)) {
            is_push = true;
          }
        }
        else {
          if (*value == double(but->hardmax)) {
            is_push = true;
          }
        }
        break;
      case ButtonType::ViewItem: {
        const auto *view_item_but = static_cast<const ButtonViewItem *>(but);

        is_push = -1;
        if (view_item_but->view_item) {
          is_push = view_item_but->view_item->is_active();
        }
        break;
      }
      default:
        is_push = -1;
        break;
    }
  }

  if ((but->drawflag & BUT_CHECKBOX_INVERT) && (is_push != -1)) {
    is_push = !bool(is_push);
  }
  return is_push;
}
int button_is_pushed(Button *but)
{
  double value = BUT_VALUE_UNSET;
  return button_is_pushed_ex(but, &value);
}

static void but_update_select_flag(Button *but, double *value)
{
  switch (button_is_pushed_ex(but, value)) {
    case true:
      but->flag |= UI_SELECT;
      break;
    case false:
      but->flag &= ~UI_SELECT;
      break;
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block Lock
 * \{ */

void block_lock_set(Block *block, bool val, const char *lockstr)
{
  if (val) {
    block->lock = val;
    block->lockstr = lockstr;
  }
}

void block_lock_clear(Block *block)
{
  block->lock = false;
  block->lockstr = nullptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Data Get/Set
 *
 * This either works with the pointed to data, or can work with
 * an edit override pointer while dragging for example.
 * \{ */

void button_v3_get(Button *but, float vec[3])
{
  if (but->editvec) {
    copy_v3_v3(vec, but->editvec);
  }

  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    zero_v3(vec);

    if (RNA_property_type(prop) == PROP_FLOAT) {
      BLI_assert(RNA_property_array_length(&but->rnapoin, prop) > 0);
      RNA_property_float_get_array_at_most(&but->rnapoin, prop, vec, 3);
    }
  }
  else if (but->pointype == ButPointerType::Char) {
    const char *cp = but->poin;
    vec[0] = float(cp[0]) / 255.0f;
    vec[1] = float(cp[1]) / 255.0f;
    vec[2] = float(cp[2]) / 255.0f;
  }
  else if (but->pointype == ButPointerType::Float) {
    const float *fp = reinterpret_cast<float *>(but->poin);
    copy_v3_v3(vec, fp);
  }
  else {
    if (but->editvec == nullptr) {
      CLOG_WARN(&LOG, "%s: cannot get color, should never happen", __func__);
      zero_v3(vec);
    }
  }

  if (but->type == ButtonType::Unitvec) {
    normalize_v3(vec);
  }
}

void button_v3_set(Button *but, const float vec[3])
{
  if (but->editvec) {
    copy_v3_v3(but->editvec, vec);
  }

  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    if (RNA_property_type(prop) == PROP_FLOAT) {
      BLI_assert(RNA_property_array_length(&but->rnapoin, prop) > 0);
      RNA_property_float_set_array_at_most(&but->rnapoin, prop, vec, 3);
    }
  }
  else if (but->pointype == ButPointerType::Char) {
    char *cp = but->poin;
    cp[0] = char(lround(vec[0] * 255.0f));
    cp[1] = char(lround(vec[1] * 255.0f));
    cp[2] = char(lround(vec[2] * 255.0f));
  }
  else if (but->pointype == ButPointerType::Float) {
    float *fp = reinterpret_cast<float *>(but->poin);
    copy_v3_v3(fp, vec);
  }
}

void button_v4_get(Button *but, float vec[4])
{
  if (but->editvec) {
    copy_v4_v4(vec, but->editvec);
  }

  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    zero_v4(vec);

    if (RNA_property_type(prop) == PROP_FLOAT) {
      BLI_assert(RNA_property_array_length(&but->rnapoin, prop) > 0);
      RNA_property_float_get_array_at_most(&but->rnapoin, prop, vec, 4);
    }
  }
  else if (but->pointype == ButPointerType::Char) {
    const char *cp = but->poin;
    vec[0] = float(cp[0]) / 255.0f;
    vec[1] = float(cp[1]) / 255.0f;
    vec[2] = float(cp[2]) / 255.0f;
    vec[3] = float(cp[3]) / 255.0f;
  }
  else if (but->pointype == ButPointerType::Float) {
    const float *fp = reinterpret_cast<float *>(but->poin);
    copy_v4_v4(vec, fp);
  }
  else {
    if (but->editvec == nullptr) {
      CLOG_WARN(&LOG, "%s: can't get color, should never happen", __func__);
      zero_v4(vec);
    }
  }
}

void button_v4_set(Button *but, const float vec[4])
{
  if (but->editvec) {
    copy_v4_v4(but->editvec, vec);
  }

  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    if (RNA_property_type(prop) == PROP_FLOAT) {
      BLI_assert(RNA_property_array_length(&but->rnapoin, prop) > 0);
      RNA_property_float_set_array_at_most(&but->rnapoin, prop, vec, 4);
    }
  }
  else if (but->pointype == ButPointerType::Char) {
    char *cp = but->poin;
    cp[0] = char(lround(vec[0] * 255.0f));
    cp[1] = char(lround(vec[1] * 255.0f));
    cp[2] = char(lround(vec[2] * 255.0f));
    cp[3] = char(lround(vec[3] * 255.0f));
  }
  else if (but->pointype == ButPointerType::Float) {
    float *fp = reinterpret_cast<float *>(but->poin);
    copy_v4_v4(fp, vec);
  }
}

bool button_is_float(const Button *but)
{
  if (but->pointype == ButPointerType::Float && but->poin) {
    return true;
  }

  if (but->rnaprop && RNA_property_type(but->rnaprop) == PROP_FLOAT) {
    return true;
  }

  return false;
}

PropertyScaleType button_scale_type(const Button *but)
{
  if (but->rnaprop) {
    return RNA_property_ui_scale(but->rnaprop);
  }
  return PROP_SCALE_LINEAR;
}

bool button_is_bool(const Button *but)
{
  if (ELEM(but->type,
           ButtonType::Toggle,
           ButtonType::ToggleN,
           ButtonType::IconToggle,
           ButtonType::IconToggleN,
           ButtonType::Checkbox,
           ButtonType::CheckboxN,
           ButtonType::ButToggle,
           ButtonType::Tab))
  {
    return true;
  }

  if (but->rnaprop && RNA_property_type(but->rnaprop) == PROP_BOOLEAN) {
    return true;
  }

  if ((but->rnaprop && RNA_property_type(but->rnaprop) == PROP_ENUM) &&
      (but->type == ButtonType::Row))
  {
    return true;
  }

  return false;
}

bool button_is_unit(const Button *but)
{
  const UnitSettings *unit = but->block->unit;
  const int unit_type = button_unit_type_get(but);

  if (unit_type == PROP_UNIT_NONE) {
    return false;
  }

#if 1 /* removed so angle buttons get correct snapping */
  if (but_is_unit_radians_ex(unit, unit_type)) {
    return false;
  }
#endif

  /* for now disable time unit conversion */
  if (unit_type == PROP_UNIT_TIME) {
    return false;
  }

  /* The natural system (#USER_UNIT_NONE) only has units that don't depend on the scene. */
  if (!BKE_unit_system_has_type(unit->system, RNA_SUBTYPE_UNIT_VALUE(unit_type))) {
    return false;
  }

  return true;
}

bool button_is_compatible(const Button *but_a, const Button *but_b)
{
  if (but_a->type != but_b->type) {
    return false;
  }
  if (but_a->pointype != but_b->pointype) {
    return false;
  }

  if (but_a->rnaprop) {
    if (RNA_property_type(but_a->rnaprop) != RNA_property_type(but_b->rnaprop)) {
      return false;
    }
    if (RNA_property_subtype(but_a->rnaprop) != RNA_property_subtype(but_b->rnaprop)) {
      return false;
    }
  }

  return true;
}

bool button_is_rna_valid(Button *but)
{
  if (but->rnaprop == nullptr || RNA_struct_contains_property(&but->rnapoin, but->rnaprop)) {
    return true;
  }
  printf("property removed %s: %p\n", but->drawstr.c_str(), but->rnaprop);
  return false;
}

bool button_supports_cycling(const Button *but)
{
  return (ELEM(but->type,
               ButtonType::Row,
               ButtonType::Num,
               ButtonType::NumSlider,
               ButtonType::ListBox) ||
          (but->type == ButtonType::Menu && button_menu_step_poll(but)) ||
          (but->type == ButtonType::Color &&
           (static_cast<ButtonColor *>(const_cast<Button *>(but)))->is_palette_color) ||
          (but->menu_step_func != nullptr));
}

double button_value_get(Button *but)
{
  double value = 0.0;

  if (but->editval) {
    return *(but->editval);
  }
  if (but->poin == nullptr && !but->rnapoin) {
    return 0.0;
  }

  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    BLI_assert(but->rnaindex != -1);

    switch (RNA_property_type(prop)) {
      case PROP_BOOLEAN:
        if (RNA_property_array_check(prop)) {
          value = double(RNA_property_boolean_get_index(&but->rnapoin, prop, but->rnaindex));
        }
        else {
          value = double(RNA_property_boolean_get(&but->rnapoin, prop));
        }
        break;
      case PROP_INT:
        if (RNA_property_array_check(prop)) {
          value = RNA_property_int_get_index(&but->rnapoin, prop, but->rnaindex);
        }
        else {
          value = RNA_property_int_get(&but->rnapoin, prop);
        }
        break;
      case PROP_FLOAT:
        if (RNA_property_array_check(prop)) {
          value = RNA_property_float_get_index(&but->rnapoin, prop, but->rnaindex);
        }
        else {
          value = RNA_property_float_get(&but->rnapoin, prop);
        }
        break;
      case PROP_ENUM:
        value = RNA_property_enum_get(&but->rnapoin, prop);
        break;
      default:
        value = 0.0;
        break;
    }
  }
  else if (but->pointype == ButPointerType::Char) {
    value = *static_cast<char *>(but->poin);
  }
  else if (but->pointype == ButPointerType::Short) {
    value = *reinterpret_cast<short *>(but->poin);
  }
  else if (but->pointype == ButPointerType::Int) {
    value = *reinterpret_cast<int *>(but->poin);
  }
  else if (but->pointype == ButPointerType::Float) {
    value = *reinterpret_cast<float *>(but->poin);
  }

  return value;
}

void button_value_set(Button *but, double value)
{
  /* Value is a HSV value: convert to RGB. */
  if (but->rnaprop) {
    PropertyRNA *prop = but->rnaprop;

    if (RNA_property_editable(&but->rnapoin, prop)) {
      switch (RNA_property_type(prop)) {
        case PROP_BOOLEAN:
          if (RNA_property_array_check(prop)) {
            RNA_property_boolean_set_index(&but->rnapoin, prop, but->rnaindex, value);
          }
          else {
            RNA_property_boolean_set(&but->rnapoin, prop, value);
          }
          break;
        case PROP_INT:
          if (RNA_property_array_check(prop)) {
            RNA_property_int_set_index(&but->rnapoin, prop, but->rnaindex, int(value));
          }
          else {
            RNA_property_int_set(&but->rnapoin, prop, int(value));
          }
          break;
        case PROP_FLOAT:
          if (RNA_property_array_check(prop)) {
            RNA_property_float_set_index(&but->rnapoin, prop, but->rnaindex, value);
          }
          else {
            RNA_property_float_set(&but->rnapoin, prop, value);
          }
          break;
        case PROP_ENUM:
          if (RNA_property_flag(prop) & PROP_ENUM_FLAG) {
            int ivalue = int(value);
            /* toggle for enum/flag buttons */
            ivalue ^= RNA_property_enum_get(&but->rnapoin, prop);
            RNA_property_enum_set(&but->rnapoin, prop, ivalue);
          }
          else {
            RNA_property_enum_set(&but->rnapoin, prop, value);
          }
          break;
        default:
          break;
      }
    }

    /* we can't be sure what RNA set functions actually do,
     * so leave this unset */
    value = BUT_VALUE_UNSET;
  }
  else if (!bool(but->pointype)) {
    /* pass */
  }
  else {
    /* first do rounding */
    if (but->pointype == ButPointerType::Char) {
      value = round_db_to_uchar_clamp(value);
    }
    else if (but->pointype == ButPointerType::Short) {
      value = round_db_to_short_clamp(value);
    }
    else if (but->pointype == ButPointerType::Int) {
      value = round_db_to_int_clamp(value);
    }
    else if (but->pointype == ButPointerType::Float) {
      float fval = float(value);
      if (fval >= -0.00001f && fval <= 0.00001f) {
        /* prevent negative zero */
        fval = 0.0f;
      }
      value = fval;
    }

    /* then set value with possible edit override */
    if (but->editval) {
      value = *but->editval = value;
    }
    else if (but->pointype == ButPointerType::Char) {
      value = *(static_cast<char *>(but->poin)) = char(value);
    }
    else if (but->pointype == ButPointerType::Short) {
      value = *(reinterpret_cast<short *>(but->poin)) = short(value);
    }
    else if (but->pointype == ButPointerType::Int) {
      value = *(reinterpret_cast<int *>(but->poin)) = int(value);
    }
    else if (but->pointype == ButPointerType::Float) {
      value = *(reinterpret_cast<float *>(but->poin)) = float(value);
    }
  }

  but_update_select_flag(but, &value);
}

int button_string_get_maxncpy(Button *but)
{
  if (ELEM(but->type, ButtonType::Text, ButtonType::TextBox, ButtonType::SearchMenu)) {
    return but->hardmax;
  }
  return UI_MAX_DRAW_STR;
}

Button *button_drag_multi_edit_get(Button *but)
{
  Button *return_but = nullptr;

  BLI_assert(but->flag & BUT_DRAG_MULTI);

  for (Button &but_iter : but->block->buttons()) {
    if (but_iter.editstr) {
      return_but = &but_iter;
      break;
    }
  }

  return return_but;
}

static double get_but_scale_unit(Button *but, double value)
{
  const UnitSettings *unit = but->block->unit;
  const int unit_type = button_unit_type_get(but);

  /* Time unit is a bit special, not handled by #BKE_unit_value_scale() for now. */
  if (unit_type == PROP_UNIT_TIME) { /* WARNING: using evil_C :| */
    Scene *scene = CTX_data_scene(static_cast<const bContext *>(but->block->evil_C));
    return FRA2TIME(value);
  }
  return BKE_unit_value_scale(*unit, RNA_SUBTYPE_UNIT_VALUE(unit_type), value);
}

void button_convert_to_unit_alt_name(Button *but, MutableCStr str)
{
  if (!button_is_unit(but)) {
    return;
  }

  const UnitSettings *unit = but->block->unit;
  const int unit_type = button_unit_type_get(but);
  char *orig_str;

  orig_str = BLI_strdup(str.data());

  BKE_unit_name_to_alt(str, orig_str, unit->system, RNA_SUBTYPE_UNIT_VALUE(unit_type));

  MEM_delete(orig_str);
}

/**
 * \param float_precision: Override the button precision.
 */
static void get_but_string_unit(
    Button *but, MutableCStr str, double value, bool pad, int float_precision, bool do_suffix)
{
  const UnitSettings *unit = but->block->unit;
  const int unit_type = RNA_SUBTYPE_UNIT_VALUE(button_unit_type_get(but));
  int precision;

  BLI_assert(unit->scale_length > 0.0f);

  /* Use precision override? */
  if (float_precision == -1) {
    /* Sanity checks */
    precision = int(but_get_float_precision(but));
    if (precision > UI_PRECISION_FLOAT_MAX) {
      precision = UI_PRECISION_FLOAT_MAX;
    }
    else if (precision == -1) {
      precision = 2;
    }
  }
  else {
    precision = float_precision;
  }

  BKE_unit_value_as_string(
      str, get_but_scale_unit(but, value), precision, unit_type, *unit, pad, do_suffix);
}

static float get_but_step_unit(Button *but, float step_default)
{
  const int unit_type = RNA_SUBTYPE_UNIT_VALUE(button_unit_type_get(but));
  const double step_orig = double(step_default) * double(UI_PRECISION_FLOAT_SCALE);
  /* Scaling up 'step_orig ' here is a bit arbitrary,
   * its just giving better scales from user POV */
  const double scale_step = get_but_scale_unit(but, step_orig * 10);
  const double step = BKE_unit_closest_scalar(scale_step, but->block->unit->system, unit_type);

  /* -1 is an error value */
  if (step == -1.0f) {
    return step_default;
  }

  const double scale_unit = get_but_scale_unit(but, 1.0);
  const double step_unit = BKE_unit_closest_scalar(
      scale_unit, but->block->unit->system, unit_type);
  double step_final;

  BLI_assert(step > 0.0);

  step_final = (step / scale_unit) / double(UI_PRECISION_FLOAT_SCALE);

  if (step == step_unit) {
    /* Logic here is to scale by the original 'step_orig'
     * only when the unit step matches the scaled step.
     *
     * This is needed for units that don't have a wide range of scales (degrees for eg.).
     * Without this we can't select between a single degree, or a 10th of a degree.
     */
    step_final *= step_orig;
  }

  return float(step_final);
}

static std::string textbox_string_get(ButtonTextBox *textbox)
{
  BLI_assert(textbox->rnaprop);
  BLI_assert((RNA_property_type(textbox->rnaprop) == PROP_STRING));
  return RNA_property_string_get(&textbox->rnapoin, textbox->rnaprop);
}

/**
 * Returns true if the unit should be included in the number edit string.
 */
static bool button_edit_string_include_unit_suffix(const Button *button)
{
  const int unit_type = RNA_SUBTYPE_UNIT_VALUE(button_unit_type_get(button));
  if (BKE_unit_is_adaptive(*button->block->unit, unit_type)) {
    /* Include the unit in the edit string when the unit is adaptive. */
    return true;
  }
  PropertySubType subtype = PROP_NONE;
  if (button->rnaprop) {
    subtype = RNA_property_subtype(button->rnaprop);
  }
  if (subtype == PROP_TIME_ABSOLUTE) {
    /* Include the unit in the edit string when the property uses absolute time (independent of the
     * scene settings). */
    return true;
  }
  return false;
}

void button_string_get_ex(Button *but,
                          MutableCStr str,
                          const int float_precision,
                          const bool use_exp_float,
                          bool *r_use_exp_float)
{
  if (r_use_exp_float) {
    *r_use_exp_float = false;
  }

  if (but->rnaprop && ELEM(but->type, ButtonType::Text, ButtonType::SearchMenu, ButtonType::Tab)) {
    const PropertyType type = RNA_property_type(but->rnaprop);

    int buf_len;
    const char *buf = nullptr;
    if ((but->type == ButtonType::Tab) && (but->custom_data)) {
      StructRNA *ptr_type = RNA_property_pointer_type(&but->rnapoin, but->rnaprop);

      /* Button.custom_data points to data this tab represents (e.g. workspace).
       * Button.rnapoin/prop store an active value (e.g. active workspace). */
      PointerRNA ptr = RNA_pointer_create_discrete(
          but->rnapoin.owner_id, ptr_type, but->custom_data);
      buf = RNA_struct_name_get_alloc(&ptr, str, &buf_len);
    }
    else if (type == PROP_STRING) {
      /* RNA string */
      buf = RNA_property_string_get_alloc(&but->rnapoin, but->rnaprop, str, &buf_len);
    }
    else if (type == PROP_ENUM) {
      /* RNA enum */
      const int value = RNA_property_enum_get(&but->rnapoin, but->rnaprop);
      if (RNA_property_enum_name(static_cast<bContext *>(but->block->evil_C),
                                 &but->rnapoin,
                                 but->rnaprop,
                                 value,
                                 &buf))
      {
        STRNCPY_UTF8(str, buf);
        buf = str.data();
      }
    }
    else if (type == PROP_POINTER) {
      /* RNA pointer */
      PointerRNA ptr = RNA_property_pointer_get(&but->rnapoin, but->rnaprop);
      buf = RNA_struct_name_get_alloc(&ptr, str, &buf_len);
    }
    else {
      BLI_assert(0);
    }

    if (buf == nullptr) {
      str[0] = '\0';
    }
    else if (buf != str.data()) {
      BLI_assert(str.size() <= buf_len + 1);
      /* string was too long, we have to truncate */
      if (but_is_utf8(but)) {
        STRNCPY_UTF8(str, buf);
      }
      else {
        STRNCPY(str, buf);
      }
      MEM_delete(buf);
    }
  }
  else if (but->rnaprop && but->type == ButtonType::TextBox) {
    BLI_assert(RNA_property_type(but->rnaprop) == PROP_STRING);
    std::string buf = RNA_property_string_get(&but->rnapoin, but->rnaprop);
    STRNCPY_UTF8(str, buf.data());
  }
  else if (ELEM(but->type, ButtonType::Text, ButtonType::SearchMenu)) {
    /* string */
    if (but_is_utf8(but)) {
      STRNCPY_UTF8(str, but->poin);
    }
    else {
      STRNCPY(str, but->poin);
    }
    return;
  }
  else if (button_anim_expression_get(but, str)) {
    /* driver expression */
  }
  else {
    /* number editing */
    const double value = button_value_get(but);

    PropertySubType subtype = PROP_NONE;
    if (but->rnaprop) {
      subtype = RNA_property_subtype(but->rnaprop);
    }

    if (button_is_float(but)) {
      int prec = float_precision;

      if (float_precision == -1) {
        prec = but_calc_float_precision(but, value);
      }
      else if (!use_exp_float && but_hide_fraction(but, value)) {
        prec = 0;
      }

      if (button_is_unit(but)) {
        const bool include_unit_suffix = button_edit_string_include_unit_suffix(but);
        get_but_string_unit(but, str, value, false, prec, include_unit_suffix);
      }
      else if (subtype == PROP_FACTOR) {
        if (U.factor_display_type == USER_FACTOR_AS_FACTOR) {
          SNPRINTF_UTF8(str, "%.*f", prec, value);
        }
        else {
          SNPRINTF_UTF8(str, "%.*f", std::max(0, prec - 2), value * 100);
        }
      }
      else {
        const int int_digits_num = integer_digits_f(value);
        if (use_exp_float) {
          if (int_digits_num < -6 || int_digits_num > 12) {
            SNPRINTF_UTF8(str, "%.*g", prec, value);
            if (r_use_exp_float) {
              *r_use_exp_float = true;
            }
          }
          else {
            prec -= int_digits_num;
            CLAMP(prec, 0, UI_PRECISION_FLOAT_MAX);
            SNPRINTF_UTF8(str, "%.*f", prec, value);
          }
        }
        else {
          prec -= int_digits_num;
          CLAMP(prec, 0, UI_PRECISION_FLOAT_MAX);
          SNPRINTF_UTF8(str, "%.*f", prec, value);
        }
      }
    }
    else {
      SNPRINTF_UTF8(str, "%d", int(value));
    }
  }
}
void button_string_get(Button *but, MutableCStr str)
{
  button_string_get_ex(but, str, -1, false, nullptr);
}

char *button_string_get_dynamic(Button *but, int *r_str_size)
{
  char *str = nullptr;
  *r_str_size = 1;

  if (but->rnaprop && ELEM(but->type, ButtonType::Text, ButtonType::SearchMenu)) {
    const PropertyType type = RNA_property_type(but->rnaprop);

    if (type == PROP_STRING) {
      /* RNA string */
      str = RNA_property_string_get_alloc(&but->rnapoin, but->rnaprop, std::nullopt, r_str_size);
      (*r_str_size) += 1;
    }
    else if (type == PROP_ENUM) {
      /* RNA enum */
      const int value = RNA_property_enum_get(&but->rnapoin, but->rnaprop);
      const char *value_id;
      if (!RNA_property_enum_name(static_cast<bContext *>(but->block->evil_C),
                                  &but->rnapoin,
                                  but->rnaprop,
                                  value,
                                  &value_id))
      {
        value_id = "";
      }

      *r_str_size = strlen(value_id) + 1;
      str = BLI_strdupn(value_id, *r_str_size);
    }
    else if (type == PROP_POINTER) {
      /* RNA pointer */
      PointerRNA ptr = RNA_property_pointer_get(&but->rnapoin, but->rnaprop);
      str = RNA_struct_name_get_alloc(&ptr, std::nullopt, r_str_size);
      (*r_str_size) += 1;
    }
    else {
      BLI_assert(0);
    }
  }
  else if (but->rnaprop && but->type == ButtonType::TextBox) {
    BLI_assert(RNA_property_type(but->rnaprop) == PROP_STRING);
    str = RNA_property_string_get_alloc(&but->rnapoin, but->rnaprop, std::nullopt, r_str_size);
    *r_str_size += 1;
  }
  else {
    BLI_assert(0);
  }

  if (str == nullptr) [[unlikely]] {
    /* should never happen, paranoid check */
    *r_str_size = 1;
    str = BLI_strdup("");
    BLI_assert(0);
  }

  return str;
}

/**
 * Report a generic error prefix when evaluating a string with #BPY_run_string_as_number
 * as the Python error on its own doesn't provide enough context.
 */
#define UI_NUMBER_EVAL_ERROR_PREFIX RPT_("Error evaluating number, see Info editor for details")

static bool number_from_string_units(
    bContext *C, const char *str, const int unit_type, const UnitSettings *unit, double *r_value)
{
  char *error = nullptr;
  const bool ok = user_string_to_number(C, str, *unit, unit_type, r_value, nullptr, true, &error);
  if (error) {
    ReportList *reports = CTX_wm_reports(C);
    BKE_reportf(reports, RPT_ERROR, "%s: %s", UI_NUMBER_EVAL_ERROR_PREFIX, error);
    MEM_delete(error);
  }
  return ok;
}

static bool number_from_string_units_with_but(bContext *C,
                                              const char *str,
                                              const Button *but,
                                              double *r_value)
{
  const int unit_type = RNA_SUBTYPE_UNIT_VALUE(button_unit_type_get(but));
  const UnitSettings *unit = but->block->unit;
  return number_from_string_units(C, str, unit_type, unit, r_value);
}

static bool number_from_string(bContext *C, const char *str, double *r_value)
{
  bool ok;
#ifdef WITH_PYTHON
  BPy_RunErrInfo err_info = {};
  err_info.reports = CTX_wm_reports(C);
  err_info.report_prefix = UI_NUMBER_EVAL_ERROR_PREFIX;
  ok = BPY_run_string_as_number(C, nullptr, str, &err_info, r_value);
#else
  UNUSED_VARS(C);
  *r_value = atof(str);
  ok = true;
#endif
  return ok;
}

static bool number_from_string_factor(bContext *C, const char *str, double *r_value)
{
  const int len = strlen(str);
  if (BLI_strn_endswith(str, "%", len)) {
    char *str_new = BLI_strdupn(str, len - 1);
    const bool success = number_from_string(C, str_new, r_value);
    MEM_delete(str_new);
    *r_value /= 100.0;
    return success;
  }
  if (!number_from_string(C, str, r_value)) {
    return false;
  }
  if (U.factor_display_type == USER_FACTOR_AS_PERCENTAGE) {
    *r_value /= 100.0;
  }
  return true;
}

static bool number_from_string_percentage(bContext *C, const char *str, double *r_value)
{
  const int len = strlen(str);
  if (BLI_strn_endswith(str, "%", len)) {
    char *str_new = BLI_strdupn(str, len - 1);
    const bool success = number_from_string(C, str_new, r_value);
    MEM_delete(str_new);
    return success;
  }
  return number_from_string(C, str, r_value);
}

bool button_string_eval_number(bContext *C, const Button *but, const char *str, double *r_value)
{
  if (str[0] == '\0') {
    *r_value = 0.0;
    return true;
  }

  PropertySubType subtype = PROP_NONE;
  if (but->rnaprop) {
    subtype = RNA_property_subtype(but->rnaprop);
  }

  if (button_is_float(but)) {
    if (button_is_unit(but)) {
      return number_from_string_units_with_but(C, str, but, r_value);
    }
    if (subtype == PROP_FACTOR) {
      return number_from_string_factor(C, str, r_value);
    }
    if (subtype == PROP_PERCENTAGE) {
      return number_from_string_percentage(C, str, r_value);
    }
    return number_from_string(C, str, r_value);
  }
  return number_from_string(C, str, r_value);
}

bool button_string_set(bContext *C, Button *but, const char *str)
{
  if (but->rnaprop && but->rnapoin &&
      ELEM(but->type, ButtonType::Text, ButtonType::TextBox, ButtonType::SearchMenu))
  {
    if (RNA_property_editable(&but->rnapoin, but->rnaprop)) {
      const PropertyType type = RNA_property_type(but->rnaprop);

      if (type == PROP_STRING) {
        /* RNA string, only set it if full rename callback is not defined, otherwise just store the
         * user-defined new name to call the callback later. */
        ButtonText *text_button = but->type == ButtonType::Text ? static_cast<ButtonText *>(but) :
                                                                  nullptr;
        if (text_button && text_button->rename_full_func) {
          text_button->rename_full_new = str;
        }
        else {
          RNA_property_string_set(&but->rnapoin, but->rnaprop, str);
        }
        return true;
      }

      if (type == PROP_POINTER) {
        if (str[0] == '\0') {
          RNA_property_pointer_set(&but->rnapoin, but->rnaprop, {}, nullptr);
          return true;
        }

        ButtonSearch *search_but = (but->type == ButtonType::SearchMenu) ?
                                       static_cast<ButtonSearch *>(but) :
                                       nullptr;
        /* RNA pointer */
        PointerRNA rptr;

        /* This is kind of hackish, in theory think we could only ever use the second member of
         * this if/else, since #searchbox_apply() is supposed to always set that pointer when
         * we are storing pointers... But keeping str search first for now,
         * to try to break as little as possible existing code. All this is band-aids anyway.
         * Fact remains, using `editstr` as main 'reference' over whole search button thingy
         * is utterly weak and should be redesigned IMHO, but that's not a simple task.
         *
         * NOTE: This has unexpected side-effects though. E.g. for an ID selector, _local_ IDs will
         * take the first branch, as their label in the search menu matches their names. _Linked_
         * IDs however will go through the second branch, which leads to not-really-valid
         * PointerRNA passed as value (since the data is an ID, but there is no owner id defined).
         */
        if (search_but && search_but->rnasearchprop &&
            RNA_property_collection_lookup_string(
                &search_but->rnasearchpoin, search_but->rnasearchprop, str, &rptr))
        {
          RNA_property_pointer_set(&but->rnapoin, but->rnaprop, rptr, nullptr);
        }
        else if (search_but && search_but->item_active != nullptr) {
          rptr = RNA_pointer_create_discrete(
              nullptr,
              RNA_property_pointer_type(&but->rnapoin, but->rnaprop),
              search_but->item_active);
          RNA_property_pointer_set(&but->rnapoin, but->rnaprop, rptr, nullptr);
        }

        return true;
      }

      if (type == PROP_ENUM) {
        int value;
        if (RNA_property_enum_value(static_cast<bContext *>(but->block->evil_C),
                                    &but->rnapoin,
                                    but->rnaprop,
                                    str,
                                    &value))
        {
          RNA_property_enum_set(&but->rnapoin, but->rnaprop, value);
          return true;
        }
        return false;
      }
      BLI_assert(0);
    }
  }
  else if (but->type == ButtonType::Tab) {
    if (but->rnaprop && but->custom_data) {
      StructRNA *ptr_type = RNA_property_pointer_type(&but->rnapoin, but->rnaprop);
      PropertyRNA *prop;

      /* Button.custom_data points to data this tab represents (e.g. workspace).
       * Button.rnapoin/prop store an active value (e.g. active workspace). */
      PointerRNA ptr = RNA_pointer_create_discrete(
          but->rnapoin.owner_id, ptr_type, but->custom_data);
      prop = RNA_struct_name_property(ptr_type);
      if (RNA_property_editable(&ptr, prop)) {
        RNA_property_string_set(&ptr, prop, str);
      }
    }
  }
  else if (but->type == ButtonType::Text) {
    /* string */
    if (!but->poin) {
      str = "";
    }
    else if (but_is_utf8(but)) {
      BLI_strncpy_utf8(but->poin, str, but->hardmax);
    }
    else {
      BLI_strncpy(but->poin, str, but->hardmax);
    }

    return true;
  }
  else if (but->type == ButtonType::SearchMenu) {
    /* string */
    if (but_is_utf8(but)) {
      BLI_strncpy_utf8(but->poin, str, but->hardmax);
    }
    else {
      BLI_strncpy(but->poin, str, but->hardmax);
    }
    return true;
  }
  else if (button_anim_expression_set(but, str)) {
    /* driver expression */
    return true;
  }
  else if (str[0] == '#') {
    /* Shortcut to create new driver expression (versus immediate Python-execution). */
    return button_anim_expression_create(but, str + 1);
  }
  else {
    /* number editing */
    double value;

    if (button_string_eval_number(C, but, str, &value) == false) {
      WM_report_banner_show(CTX_wm_manager(C), CTX_wm_window(C));
      return false;
    }

    if (!button_is_float(but)) {
      value = floor(value + 0.5);
    }

    /* not that we use hard limits here */
    if (value < double(but->hardmin)) {
      value = but->hardmin;
    }
    if (value > double(but->hardmax)) {
      value = but->hardmax;
    }

    button_value_set(but, value);
    return true;
  }

  return false;
}

static double soft_range_round_up(double value, double max)
{
  /* round up to .., 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, ..
   * checking for 0.0 prevents floating point exceptions */
  const double newmax = (value != 0.0) ? pow(10.0, ceil(log(value) / M_LN10)) : 0.0;

  if (newmax * 0.2 >= max && newmax * 0.2 >= value) {
    return newmax * 0.2;
  }
  if (newmax * 0.5 >= max && newmax * 0.5 >= value) {
    return newmax * 0.5;
  }
  return newmax;
}

static double soft_range_round_down(double value, double max)
{
  /* round down to .., 0.1, 0.2, 0.5, 1, 2, 5, 10, 20, 50, ..
   * checking for 0.0 prevents floating point exceptions */
  const double newmax = (value != 0.0) ? pow(10.0, floor(log(value) / M_LN10)) : 0.0;

  if (newmax * 5.0 <= max && newmax * 5.0 <= value) {
    return newmax * 5.0;
  }
  if (newmax * 2.0 <= max && newmax * 2.0 <= value) {
    return newmax * 2.0;
  }
  return newmax;
}

void button_range_set_hard(Button *but)
{
  if (but->rnaprop == nullptr) {
    return;
  }

  const PropertyType type = RNA_property_type(but->rnaprop);

  if (type == PROP_INT) {
    int imin, imax;
    RNA_property_int_range(&but->rnapoin, but->rnaprop, &imin, &imax);
    but->hardmin = imin;
    but->hardmax = imax;
  }
  else if (type == PROP_FLOAT) {
    float fmin, fmax;
    RNA_property_float_range(&but->rnapoin, but->rnaprop, &fmin, &fmax);
    but->hardmin = fmin;
    but->hardmax = fmax;
  }
}

void button_range_set_soft(Button *but)
{
  /* This could be split up into functions which handle arrays and not. */

  /* Ideally we would not limit this, but practically it's more than
   * enough. Worst case is very long vectors won't use a smart soft-range,
   * which isn't so bad. */

  if (but->rnaprop) {
    const PropertyType type = RNA_property_type(but->rnaprop);
    const PropertySubType subtype = RNA_property_subtype(but->rnaprop);
    double softmin, softmax;
    // double step, precision; /* UNUSED. */
    double value_min;
    double value_max;

    /* clamp button range to something reasonable in case
     * we get -inf/inf from RNA properties */
    if (type == PROP_INT) {
      const bool is_array = RNA_property_array_check(but->rnaprop);
      int imin, imax, istep;

      RNA_property_int_ui_range(&but->rnapoin, but->rnaprop, &imin, &imax, &istep);
      softmin = std::max(imin, INT_MIN);
      softmax = std::min(imax, INT_MAX);
      // step = istep;  /* UNUSED */
      // precision = 1; /* UNUSED */

      if (is_array) {
        int value_range[2];
        RNA_property_int_get_array_range(&but->rnapoin, but->rnaprop, value_range);
        value_min = double(value_range[0]);
        value_max = double(value_range[1]);
      }
      else {
        value_min = value_max = button_value_get(but);
      }
    }
    else if (type == PROP_FLOAT) {
      const bool is_array = RNA_property_array_check(but->rnaprop);
      float fmin, fmax, fstep, fprecision;

      RNA_property_float_ui_range(&but->rnapoin, but->rnaprop, &fmin, &fmax, &fstep, &fprecision);
      softmin = (fmin == -FLT_MAX) ? float(-1e4) : fmin;
      softmax = (fmax == FLT_MAX) ? float(1e4) : fmax;
      // step = fstep;           /* UNUSED */
      // precision = fprecision; /* UNUSED */

      /* Use shared min/max for array values, except for color alpha. */
      if (is_array && !(subtype == PROP_COLOR && but->rnaindex == 3)) {
        float value_range[2];
        RNA_property_float_get_array_range(&but->rnapoin, but->rnaprop, value_range);
        value_min = double(value_range[0]);
        value_max = double(value_range[1]);
      }
      else {
        value_min = value_max = button_value_get(but);
      }
    }
    else {
      return;
    }

    /* if the value goes out of the soft/max range, adapt the range */
    if (value_min + 1e-10 < softmin) {
      if (value_min < 0.0) {
        softmin = -soft_range_round_up(-value_min, -softmin);
      }
      else {
        softmin = soft_range_round_down(value_min, softmin);
      }

      softmin = std::max(softmin, double(but->hardmin));
    }
    if (value_max - 1e-10 > softmax) {
      if (value_max < 0.0) {
        softmax = -soft_range_round_down(-value_max, -softmax);
      }
      else {
        softmax = soft_range_round_up(value_max, softmax);
      }

      if (softmax > double(but->hardmax)) {
        softmax = but->hardmax;
      }
    }

    but->softmin = softmin;
    but->softmax = softmax;
  }
  else if (but->poin && bool(but->pointype & BUT_POIN_TYPES)) {
    float value = button_value_get(but);
    if (isfinite(value)) {
      CLAMP(value, but->hardmin, but->hardmax);
      but->softmin = min_ff(but->softmin, value);
      but->softmax = max_ff(but->softmax, value);
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button & Block Free
 * \{ */

/**
 * Free data specific to a certain button type.
 * For now just do in a switch-case, we could instead have a callback stored in #Button and set
 * that in #but_alloc_info().
 */
static void but_free_type_specific(Button *but)
{
  switch (but->type) {
    case ButtonType::SearchMenu: {
      ButtonSearch *search_but = static_cast<ButtonSearch *>(but);
      MEM_SAFE_DELETE(search_but->item_active_str);

      break;
    }
    default:
      break;
  }
}

/**
 * Frees internal data owned by the #but, however this does not free the #but itself, the
 * #but is managed with a #std::unique_ptr, this must be called before the #std::unique_ptr owner
 * is destroyed.
 */
static void but_free(const bContext *C, Button *but)
{
  if (but->opptr) {
    WM_operator_properties_free(but->opptr);
    MEM_delete(but->opptr);
  }

  if (but->func_argN) {
    but->func_argN_free_fn(but->func_argN);
  }

  if (but->tip_arg_free) {
    but->tip_arg_free(but->tip_arg);
  }

  MEM_delete(but->hold_arg);

  if (but->placeholder) {
    MEM_delete(but->placeholder);
  }

  but_free_type_specific(but);

  if (but->semi_modal_state && but->semi_modal_state != but->active) {
    if (C) {
      /* XXX without this we're stuck in modal state with text edit cursor after closing popup.
       * Should exit active buttons as part of popup closing. */
      button_semi_modal_state_free(C, but);
    }
    else {
      but_handle_data_free(&but->semi_modal_state);
    }
  }
  if (but->active) {
    /* XXX solve later, buttons should be free-able without context ideally,
     * however they may have open tooltips or popup windows, which need to
     * be closed using a context pointer */
    if (C) {
      button_active_free(C, but);
    }
    else {
      but_handle_data_free(&but->active);
    }
  }

  if ((but->type == ButtonType::Image) && but->poin) {
    IMB_freeImBuf(reinterpret_cast<ImBuf *>(but->poin));
  }

  button_drag_free(but);
  button_extra_operator_icons_free(but);

  BLI_assert(butstore_is_registered(but->block, but) == false);
}

static void block_free_active_operator(Block *block)
{
  if (block->ui_operator_free) {
    /* This assumes the operator instance owns the pointer. This is not
     * true for all operators by default, but it can be copied when needed. */
    MEM_delete(block->ui_operator->ptr);
    MEM_delete(block->ui_operator);
  }

  block->ui_operator_free = false;
  block->ui_operator = nullptr;
}

void block_set_active_operator(Block *block, wmOperator *op, const bool free)
{
  if (op != block->ui_operator) {
    block_free_active_operator(block);

    block->ui_operator = op;
    block->ui_operator_free = free;
  }
}

void block_free(const bContext *C, Block *block)
{
  BLI_assert(!block->post_block_layout_fns_pending);

  butstore_clear(block);

  for (Button &but : block->buttons()) {
    but_free(C, &but);
  }
  block->buttons_ptrs.clear();

  if (block->unit) {
    MEM_delete(block->unit);
  }

  if (block->func_argN) {
    block->func_argN_free_fn(block->func_argN);
  }

  block_free_active_operator(block);

  block->saferct.free_no_destruct();
  block->color_pickers.list.free_no_destruct();
  block->dynamic_listeners.free_no_destruct();

  block_free_views(block);

  MEM_delete(block);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block List
 * \{ */

void block_listen(const Block *block, const wmRegionListenerParams *listener_params)
{
  /* Note that #Block.active shouldn't be checked here, since notifier listening happens before
   * drawing, so there are no active blocks at this point. */

  for (BlockDynamicListener &listener : block->dynamic_listeners) {
    listener.listener_func(listener_params);
  }

  block_views_listen(block, listener_params);
}

void blocklist_update_window_matrix(const bContext *C, const ListBaseT<Block> *lb)
{
  ARegion *region = CTX_wm_region(C);
  wmWindow *window = CTX_wm_window(C);

  for (Block &block : *lb) {
    if (block.active) {
      update_window_matrix(window, region, &block);
    }
  }
}

void blocklist_update_view_for_buttons(const bContext *C, const ListBaseT<Block> *lb)
{
  for (Block &block : *lb) {
    if (block.active) {
      button_update_view_for_active(C, &block);
    }
  }
}

void blocklist_draw(const bContext *C, const ListBaseT<Block> *lb)
{
  for (Block &block : *lb) {
    if (block.active) {
      block_draw(C, &block);
    }
  }
}

void blocklist_free(const bContext *C, ARegion *region)
{
  ListBaseT<Block> *lb = &region->runtime->uiblocks;
  while (Block *block = BLI_pophead(lb)) {
    block_free(C, block);
  }
  region->runtime->block_name_map.clear();
}

void blocklist_free_inactive(const bContext *C, ARegion *region)
{
  ListBaseT<Block> *lb = &region->runtime->uiblocks;

  for (Block &block : lb->items_mutable()) {
    if (!block.handle) {
      if (block.active) {
        block.active = false;
      }
      else {
        if (region->runtime->block_name_map.lookup_default(block.name, nullptr) == &block) {
          region->runtime->block_name_map.remove_as(block.name);
        }
        BLI_remlink(lb, &block);
        block_free(C, &block);
      }
    }
  }
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block Begin
 * \{ */

void block_region_set(Block *block, ARegion *region)
{
  ListBaseT<Block> *lb = &region->runtime->uiblocks;
  Block *oldblock = nullptr;

  /* each listbase only has one block with this name, free block
   * if is already there so it can be rebuilt from scratch */
  if (lb) {
    oldblock = region->runtime->block_name_map.lookup_default(block->name, nullptr);

    if (oldblock) {
      oldblock->active = false;
      oldblock->panel = nullptr;
      oldblock->handle = nullptr;
    }

    /* at the beginning of the list! for dynamical menus/blocks */
    BLI_addhead(lb, block);
    region->runtime->block_name_map.add_overwrite_as(block->name, block);
  }

  block->oldblock = oldblock;
}

Block *block_begin(const bContext *C,
                   Scene *scene,
                   wmWindow *window,
                   ARegion *region,
                   std::string name,
                   EmbossType emboss)
{
  Block *block = MEM_new<Block>(__func__);
  block->active = true;
  block->emboss = emboss;
  block->evil_C = (void *)C; /* XXX */

  if (scene) {
    /* store display device name, don't lookup for transformations yet
     * block could be used for non-color displays where looking up for transformation
     * would slow down redraw, so only lookup for actual transform when it's indeed
     * needed
     */
    STRNCPY_UTF8(block->display_device, scene->display_settings.display_device);

    /* Copy to avoid crash when scene gets deleted with UI still open. */
    UnitSettings *unit = MEM_new<UnitSettings>(__func__);
    memcpy(unit, &scene->unit, sizeof(scene->unit));
    block->unit = unit;
  }
  else {
    STRNCPY_UTF8(block->display_device, IMB_colormanagement_display_get_default_name());
  }

  block->name = std::move(name);

  if (region) {
    block_region_set(block, region);
  }

  /* Prevent reallocations on redraw, most of the time blocks layout will be the same. */
  if (block->oldblock) {
    block->buttons_ptrs.reserve(block->oldblock->buttons_ptrs.size());
  }

  /* Set window matrix and aspect for region and OpenGL state. */
  update_window_matrix(window, region, block);

  /* Tag as popup menu if not created within a region. */
  if (!(region && region->runtime->visible)) {
    block->auto_open = true;
    block->flag |= BLOCK_LOOP;
  }

  return block;
}

Block *block_begin(const bContext *C, ARegion *region, std::string name, EmbossType emboss)
{
  return block_begin(C, CTX_data_scene(C), CTX_wm_window(C), region, std::move(name), emboss);
}

void block_add_dynamic_listener(Block *block,
                                void (*listener_func)(const wmRegionListenerParams *params))
{
  BlockDynamicListener *listener = MEM_new_uninitialized<BlockDynamicListener>(__func__);
  listener->listener_func = listener_func;
  BLI_addtail(&block->dynamic_listeners, listener);
}

EmbossType block_emboss_get(Block *block)
{
  return block->emboss;
}

void block_emboss_set(Block *block, EmbossType emboss)
{
  block->emboss = emboss;
}

void block_theme_style_set(Block *block, char theme_style)
{
  block->theme_style = theme_style;
}

bool block_is_search_only(const Block *block)
{
  return block->flag & BLOCK_SEARCH_ONLY;
}

void block_set_search_only(Block *block, bool search_only)
{
  SET_FLAG_FROM_TEST(block->flag, search_only, BLOCK_SEARCH_ONLY);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Update
 * \{ */

static void but_build_drawstr_float(Button *but, double value)
{
  PropertySubType subtype = PROP_NONE;
  if (but->rnaprop) {
    subtype = RNA_property_subtype(but->rnaprop);
  }

  /* Change negative zero to regular zero, without altering anything else. */
  value += +0.0f;

  if (value >= double(UI_FLOAT_VALUE_DISPLAY_MAX)) {
    but->drawstr = but->str + "inf";
  }
  else if (value <= double(UI_FLOAT_VALUE_DISPLAY_MIN)) {
    but->drawstr = but->str + "-inf";
  }
  else if (subtype == PROP_PERCENTAGE) {
    const int prec = but_calc_float_precision(but, value);
    but->drawstr = fmt::format("{}{:.{}f}%", but->str, value, prec);
  }
  else if (ELEM(subtype, PROP_PIXEL, PROP_PIXEL_DIAMETER)) {
    const int prec = but_calc_float_precision(but, value);
    but->drawstr = fmt::format("{}{:.{}f} px", but->str, value, prec);
  }
  else if (subtype == PROP_FACTOR) {
    const int precision = but_calc_float_precision(but, value);

    if (U.factor_display_type == USER_FACTOR_AS_FACTOR) {
      but->drawstr = fmt::format("{}{:.{}f}", but->str, value, precision);
    }
    else {
      but->drawstr = fmt::format("{}{:.{}f}", but->str, value * 100, std::max(0, precision - 2));
    }
  }
  else if (button_is_unit(but)) {
    char new_str[UI_MAX_DRAW_STR];
    get_but_string_unit(but, new_str, value, true, -1, true);
    but->drawstr = but->str + new_str;
  }
  else {
    const int prec = but_calc_float_precision(but, value);
    but->drawstr = fmt::format("{}{:.{}f}", but->str, value, prec);
  }
}

static void but_build_drawstr_int(Button *but, int value)
{
  PropertySubType subtype = PROP_NONE;
  if (but->rnaprop) {
    subtype = RNA_property_subtype(but->rnaprop);
  }

  but->drawstr = but->str + std::to_string(value);

  if (subtype == PROP_PERCENTAGE) {
    but->drawstr += "%";
  }
  else if (ELEM(subtype, PROP_PIXEL, PROP_PIXEL_DIAMETER)) {
    but->drawstr += " px";
  }
}

/**
 * \param but: Button to update.
 * \param validate: When set, this function may change the button value.
 * Otherwise treat the button value as read-only.
 */
static void but_update_ex(Button *but, const bool validate)
{
  /* if something changed in the button */
  double value = BUT_VALUE_UNSET;

  but_update_select_flag(but, &value);

  /* only update soft range while not editing */
  if (!button_is_editing(but)) {
    if ((but->rnaprop != nullptr) || (but->poin && bool(but->pointype & BUT_POIN_TYPES))) {
      button_range_set_soft(but);
    }
  }

  /* test for min and max, icon sliders, etc */
  switch (but->type) {
    case ButtonType::Num:
    case ButtonType::Scroll:
    case ButtonType::NumSlider:
      if (validate) {
        UI_GET_BUT_VALUE_INIT(but, value);
        if (value < double(but->hardmin)) {
          button_value_set(but, but->hardmin);
        }
        else if (value > double(but->hardmax)) {
          button_value_set(but, but->hardmax);
        }

        /* max must never be smaller than min! Both being equal is allowed though */
        BLI_assert(but->softmin <= but->softmax && but->hardmin <= but->hardmax);
      }
      break;

    case ButtonType::IconToggle:
    case ButtonType::IconToggleN:
      if ((but->rnaprop == nullptr) || (RNA_property_flag(but->rnaprop) & PROP_ICONS_CONSECUTIVE))
      {
        if (but->rnaprop && RNA_property_flag(but->rnaprop) & PROP_ICONS_REVERSE) {
          but->drawflag |= BUT_ICON_REVERSE;
        }

        but->iconadd = (but->flag & UI_SELECT) ? 1 : 0;
      }
      break;

      /* quiet warnings for unhandled types */
    default:
      break;
  }

  switch (but->type) {
    case ButtonType::Menu:
      if (BLI_rctf_size_x(&but->rect) >= (UI_UNIT_X * 2)) {
        /* only needed for menus in popup blocks that don't recreate buttons on redraw */
        if (but->block->flag & BLOCK_LOOP) {
          if (but->rnaprop && (RNA_property_type(but->rnaprop) == PROP_ENUM)) {
            const int value_enum = RNA_property_enum_get(&but->rnapoin, but->rnaprop);

            EnumPropertyItem item;
            if (RNA_property_enum_item_from_value_gettexted(
                    static_cast<bContext *>(but->block->evil_C),
                    &but->rnapoin,
                    but->rnaprop,
                    value_enum,
                    &item))
            {
              but->str = item.name;
              but->icon = item.icon;
            }
          }
        }
        but->drawstr = but->str;
      }
      break;

    case ButtonType::Num:
    case ButtonType::NumSlider:
      if (but->editstr) {
        break;
      }
      UI_GET_BUT_VALUE_INIT(but, value);
      if (button_is_float(but)) {
        but_build_drawstr_float(but, value);
      }
      else {
        but_build_drawstr_int(but, int(value));
      }
      break;

    case ButtonType::Label:
      if (button_is_float(but)) {
        UI_GET_BUT_VALUE_INIT(but, value);
        const int prec = but_calc_float_precision(but, value);
        but->drawstr = fmt::format("{}{:.{}f}", but->str, value, prec);
      }
      else {
        but->drawstr = but->str;
      }

      break;

    case ButtonType::TextBox:
      if (!but->editstr) {
        but->drawstr = textbox_string_get(static_cast<ButtonTextBox *>(but));
      }
      break;
    case ButtonType::Text:
    case ButtonType::SearchMenu:
      if (!but->editstr) {
        char str[UI_MAX_DRAW_STR];
        button_string_get(but, str);
        but->drawstr = fmt::format("{}{}", but->str, str);
      }
      break;

    case ButtonType::KeyEvent: {
      const char *str;
      if (but->flag & UI_SELECT) {
        str = IFACE_("Press a key");
      }
      else {
        UI_GET_BUT_VALUE_INIT(but, value);
        str = WM_key_event_string(short(value), false);
      }
      but->drawstr = fmt::format("{}{}", but->str, str);
      break;
    }
    case ButtonType::HotkeyEvent:
      if (but->flag & UI_SELECT) {
        const ButtonHotkeyEvent *hotkey_but = static_cast<ButtonHotkeyEvent *>(but);

        if (hotkey_but->modifier_key) {
          /* Rely on #KM_NOTHING being zero for `type`, `val` ... etc. */
          wmKeyMapItem kmi_dummy = {nullptr};
          kmi_dummy.shift = (hotkey_but->modifier_key & KM_SHIFT) ? KM_MOD_HELD : KM_NOTHING;
          kmi_dummy.ctrl = (hotkey_but->modifier_key & KM_CTRL) ? KM_MOD_HELD : KM_NOTHING;
          kmi_dummy.alt = (hotkey_but->modifier_key & KM_ALT) ? KM_MOD_HELD : KM_NOTHING;
          kmi_dummy.oskey = (hotkey_but->modifier_key & KM_OSKEY) ? KM_MOD_HELD : KM_NOTHING;
          kmi_dummy.hyper = (hotkey_but->modifier_key & KM_HYPER) ? KM_MOD_HELD : KM_NOTHING;

          but->drawstr = WM_keymap_item_to_string(&kmi_dummy, true).value_or("");
        }
        else {
          but->drawstr = IFACE_("Press a key");
        }
      }
      else {
        but->drawstr = but->str;
      }

      break;

    case ButtonType::HsvCube:
    case ButtonType::HsvCircle:
      break;
    default:
      but->drawstr = but->str;
      break;
  }

  /* if we are doing text editing, this will override the drawstr */
  if (but->editstr) {
    but->drawstr.clear();
  }

  /* text clipping moved to widget drawing code itself */
}

void button_update(Button *but)
{
  but_update_ex(but, false);
}

void button_update_edited(Button *but)
{
  but_update_ex(but, true);
}

void block_align_begin(Block *block)
{
  /* if other align was active, end it */
  if (block->flag & BUT_ALIGN) {
    block_align_end(block);
  }

  block->flag |= BUT_ALIGN_DOWN;
  block->alignnr++;

  /* Buttons declared after this call will get this `alignnr`. */ /* XXX flag? */
}

void block_align_end(Block *block)
{
  block->flag &= ~BUT_ALIGN; /* all 4 flags */
}

const ColorManagedDisplay *block_cm_display_get(Block *block)
{
  return IMB_colormanagement_display_get_named(block->display_device);
}

void block_cm_to_display_space_v3(Block *block, float pixel[3])
{
  const ColorManagedDisplay *display = block_cm_display_get(block);

  IMB_colormanagement_scene_linear_to_display_v3(pixel, display);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Definition
 * \{ */

/**
 * Factory function: Allocate button and set #Button.type.
 */
static std::unique_ptr<Button> but_new(const ButtonType type)
{
  std::unique_ptr<Button> but{};

  switch (type) {
    case ButtonType::TextBox:
      but = std::make_unique<ButtonTextBox>();
      break;
    case ButtonType::Text:
      but = std::make_unique<ButtonText>();
      break;
    case ButtonType::Num:
      but = std::make_unique<ButtonNumber>();
      break;
    case ButtonType::NumSlider:
      but = std::make_unique<ButtonNumberSlider>();
      break;
    case ButtonType::Color:
      but = std::make_unique<ButtonColor>();
      break;
    case ButtonType::Decorator:
      but = std::make_unique<ButtonDecorator>();
      break;
    case ButtonType::Tab:
      but = std::make_unique<ButtonTab>();
      break;
    case ButtonType::SearchMenu:
      but = std::make_unique<ButtonSearch>();
      break;
    case ButtonType::Progress:
      but = std::make_unique<ButtonProgress>();
      break;
    case ButtonType::SeprLine:
      but = std::make_unique<ButtonSeparatorLine>();
      break;
    case ButtonType::HsvCube:
      but = std::make_unique<ButtonHSVCube>();
      break;
    case ButtonType::ColorBand:
      but = std::make_unique<ButtonColorBand>();
      break;
    case ButtonType::Curve:
      but = std::make_unique<ButtonCurveMapping>();
      break;
    case ButtonType::CurveProfile:
      but = std::make_unique<ButtonCurveProfile>();
      break;
    case ButtonType::HotkeyEvent:
      but = std::make_unique<ButtonHotkeyEvent>();
      break;
    case ButtonType::ViewItem:
      but = std::make_unique<ButtonViewItem>();
      break;
    case ButtonType::Label:
      but = std::make_unique<ButtonLabel>();
      break;
    case ButtonType::Scroll:
      but = std::make_unique<ButtonScrollBar>();
      break;
    case ButtonType::Image:
      but = std::make_unique<ButtonImage>();
      break;
    case ButtonType::Menu:
      ATTR_FALLTHROUGH;
    case ButtonType::Block:
      ATTR_FALLTHROUGH;
    case ButtonType::Pulldown:
      ATTR_FALLTHROUGH;
    case ButtonType::Popover:
      but = std::make_unique<ButtonMenu>();
      break;
    case ButtonType::But:
      but = std::make_unique<ButtonPush>();
      break;
    default:
      but = std::make_unique<Button>();
      break;
  }

  but->type = type;
  return but;
}

/**
 * \param x, y: The lower left hand corner of the button (X axis)
 * \param width, height: The size of the button.
 */
static Button *def_but(Block *block,
                       ButtonTypeWithPointerType but_and_ptr_type,
                       const StringRef str,
                       int x,
                       int y,
                       short width,
                       short height,
                       void *poin,
                       float min,
                       float max,
                       const std::optional<StringRef> tip)
{
  /* Allow negative separators. */
  BLI_assert((width >= 0 && height >= 0) || (but_and_ptr_type.but_type == ButtonType::Sepr));

  if (bool(but_and_ptr_type.pointer_type & BUT_POIN_TYPES)) {
    /* A pointer is required. */
    if (poin == nullptr) {
      BLI_assert(0);
      return nullptr;
    }
  }

  block->buttons_ptrs.append(but_new(but_and_ptr_type.but_type));
  Button *but = block->buttons_ptrs.last().get();

  but->pointype = but_and_ptr_type.pointer_type & BUT_POIN_TYPES;
  but->bit = flag_is_set(but_and_ptr_type.pointer_type, ButPointerType::Bit);
  but->bitnr = but_and_ptr_type.bit_index;

  but->retval = 0;

  but->str = str;

  but->rect.xmin = x;
  but->rect.ymin = y;
  but->rect.xmax = but->rect.xmin + width;
  but->rect.ymax = but->rect.ymin + height;

  but->poin = static_cast<char *>(poin);
  but->hardmin = but->softmin = min;
  but->hardmax = but->softmax = max;
  but->tip = tip.value_or("");

  but->disabled_info = block->lockstr;
  but->emboss = block->emboss;

  but->block = block; /* pointer back, used for front-buffer status, and picker. */

  if ((block->flag & BUT_ALIGN) && button_can_align(but)) {
    but->alignnr = block->alignnr;
  }

  but->func = block->func;
  but->func_arg1 = block->func_arg1;
  but->func_arg2 = block->func_arg2;

  but->funcN = block->funcN;
  if (block->func_argN) {
    but->func_argN = block->func_argN_copy_fn(block->func_argN);
    but->func_argN_free_fn = block->func_argN_free_fn;
    but->func_argN_copy_fn = block->func_argN_copy_fn;
  }

  but->pos = -1; /* cursor invisible */

  if (ELEM(but->type, ButtonType::Num, ButtonType::NumSlider)) { /* add a space to name */
    if (!but->str.empty() && but->str.size() < UI_MAX_NAME_STR - 2) {
      if (but->str[but->str.size() - 1] != ' ') {
        but->str += ' ';
      }
    }
  }

  if (block->flag & BLOCK_PIE_MENU) {
    but->drawflag |= BUT_TEXT_LEFT;
    if (!but->str.empty()) {
      but->drawflag |= BUT_ICON_LEFT;
    }
  }
  else if (((block->flag & BLOCK_LOOP) && !block_is_popover(block) &&
            !(block->flag & BLOCK_QUICK_SETUP)) ||
           ELEM(but->type,
                ButtonType::Menu,
                ButtonType::Text,
                ButtonType::TextBox,
                ButtonType::Label,
                ButtonType::Block,
                ButtonType::ButMenu,
                ButtonType::SearchMenu,
                ButtonType::Popover))
  {
    but->drawflag |= (BUT_TEXT_LEFT | BUT_ICON_LEFT);
  }
#ifdef USE_NUMBUTS_LR_ALIGN
  else if (ELEM(but->type, ButtonType::Num, ButtonType::NumSlider)) {
    if (!but->str.empty()) {
      but->drawflag |= BUT_TEXT_LEFT;
    }
  }
#endif

  but->drawflag |= (block->flag & BUT_ALIGN);

  if (block->lock == true) {
    but->flag |= BUT_DISABLED;
  }

  /* Keep track of `UI_interface_c.hh`. */
  if (ELEM(but->type,
           ButtonType::Block,
           ButtonType::But,
           ButtonType::Decorator,
           ButtonType::Label,
           ButtonType::Pulldown,
           ButtonType::Roundbox,
           ButtonType::ListBox,
           ButtonType::ButMenu,
           ButtonType::Scroll,
           ButtonType::Grip,
           ButtonType::Sepr,
           ButtonType::SeprLine,
           ButtonType::SeprSpacer) ||
      (but->type >= ButtonType::SearchMenu))
  {
    /* pass */
  }
  else {
    but->flag |= BUT_UNDO;
  }

  if (ELEM(but->type, ButtonType::Color)) {
    but->dragflag |= BUT_DRAG_FULL_BUT;
  }

  if (block->curlayout) {
    layout_add_but(block->curlayout, but);
  }

#ifdef WITH_PYTHON
  /* If the `UI_OT_editsource` is running, extract the source info from the button. */
  if (editsource_enable_check()) {
    editsource_active_but_test(but);
  }
#endif

  return but;
}

void def_but_icon(Button *but, const int icon, const int64_t flag)
{
  if (icon) {
    icon_ensure_deferred(
        static_cast<const bContext *>(but->block->evil_C), icon, (flag & BUT_ICON_PREVIEW) != 0);
  }
  but->icon = icon;
  but->flag |= flag;

  if (!but->str.empty()) {
    but->drawflag |= BUT_ICON_LEFT;
  }
}

void def_but_icon_clear(Button *but)
{
  but->icon = ICON_NONE;
  but->flag &= ~UI_HAS_ICON;
  but->drawflag &= ~BUT_ICON_LEFT;
}

static void def_but_rna__menu(bContext *C, Layout *layout, void *but_p)
{
  Block *block = layout->block();
  PopupBlockHandle *handle = block->handle;
  Button *but = static_cast<Button *>(but_p);
  const int current_value = RNA_property_enum_get(&but->rnapoin, but->rnaprop);

  block_flag_enable(block, BLOCK_MOVEMOUSE_QUIT);

  /* see comment in ui_item_enum_expand, re: `uiname`. */
  Vector<EnumPropertyItem> items_buffer;
  const Span<EnumPropertyItem> item_array = RNA_property_enum_items_gettexted(
      static_cast<bContext *>(block->evil_C), &but->rnapoin, but->rnaprop, items_buffer);

  /* We don't want nested rows, cols in menus. */
  block_layout_set_current(block, layout);

  int totitems = 0;
  int categories = 0;
  bool has_item_with_icon = false;
  int columns = 1;
  int rows = 0;

  const wmWindow *win = CTX_wm_window(C);

  /* Calculate the maximum number of rows that can fit in half the height of this window. */
  const float row_height = float(UI_UNIT_Y) / but->block->aspect;
  const float vertical_space = (float(WM_window_native_pixel_y(win)) / 2.0f) - (UI_UNIT_Y * 3.0f);
  const int max_rows = std::max(int(vertical_space / row_height) - 1, 1);

  float text_width = 0.0f;
  const BLFStyle blf_style = fontstyle_blf(&style_get()->widget);
  int col_rows = 0;
  float col_width = 0.0f;

  for (; totitems < item_array.size(); totitems++) {
    const EnumPropertyItem *item = &item_array[totitems];
    col_rows++;
    if (col_rows > 1 && (col_rows > max_rows || (!item->identifier[0] && item->name))) {
      columns++;
      text_width += col_width;
      col_width = 0;
      col_rows = 0;
    }
    if (!item->identifier[0] && item->name) {
      categories++;
      /* The category name adds to the column length. */
      col_rows++;
    }
    if (item->icon) {
      has_item_with_icon = true;
    }
    if (item->name && item->name[0]) {
      float item_width = BLF_width(blf_style, item->name);
      col_width = std::max(col_width, item_width + (100.0f * UI_SCALE_FAC));
    }
    rows = std::max(rows, col_rows);
  }
  text_width += col_width;
  text_width /= but->block->aspect;

  if (categories == 0) {
    /* Long lists without categories (section titles) can be wrapped
     * to any nice combination of columns and rows. First use (long-
     * standing) code that wraps most lists pleasantly. */
    columns = std::max((totitems + 20) / 20, 1);
    if (columns > 8) {
      columns = (totitems + 25) / 25;
    }
    /* If above results in more rows than can fit in available vertical
     * space, then break it into columns of rows of maximum length. */
    if ((totitems / columns) > max_rows) {
      columns = std::max((totitems + col_rows) / max_rows, 1);
    }
    rows = std::max(totitems / columns, 1);
    while (rows * columns < totitems) {
      rows++;
    }
  }

  /* If the estimated width of the menu is wider than the width of
   * this window, then we have to collapse it to a single column. */
  if (columns > 1 && text_width > WM_window_native_pixel_x(win)) {
    columns = 1;
    rows = totitems;
  }

  const char *title = RNA_property_ui_name(but->rnaprop, but->rnapoin ? &but->rnapoin : nullptr);

  /* Is there a non-blank label before this button on the same row? */
  Button *but_prev = but->block->prev_but(but);
  const bool prior_label = but_prev && but_prev->type == ButtonType::Label && but_prev->str[0] &&
                           but_prev->alignnr == but->alignnr;

  /* When true, store a copy of the description and use the tool-tip callback to return that copy.
   * This way, further calls to #EnumPropertyRNA::item_fn which occur when evaluating shortcuts
   * don't cause strings to be freed. See #ui_but_event_property_operator_string, see: #129151.
   *
   * - This is *not* a generic fix for #126541,
   *   references to strings still need to be held by Python.
   *
   * - Duplicating descriptions in most UI logic should be avoided.
   *   Make an exception for menus as they aren't typically refreshed during animation
   *   playback or other situations where the overhead would be noticeable.
   */
  const bool use_enum_copy_description = !items_buffer.is_empty() &&
                                         ((RNA_property_is_idprop(but->rnaprop) == false) &&
                                          (RNA_property_py_data_get(but->rnaprop) != nullptr));

  if (title && title[0] && (categories == 0) && (!but->str[0] || !prior_label)) {
    /* Show title when no categories and calling button has no text or prior label. */
    uiDefBut(
        block, ButtonType::Label, title, 0, 0, UI_UNIT_X * 5, UI_UNIT_Y, nullptr, 0.0, 0.0, "");
    layout->separator();
  }

  /* NOTE: `item_array[...]` is reversed on access. */

  /* create items */
  Layout &split = layout->split(0.0f, false);

  bool new_column;

  int column_end = 0;
  Layout *column = nullptr;
  for (int a = 0; a < totitems; a++) {
    new_column = (a == column_end);
    if (new_column) {
      /* start new column, and find out where it ends in advance, so we
       * can flip the order of items properly per column */
      column_end = totitems;

      for (int b = a + 1; b < totitems; b++) {
        const EnumPropertyItem *item = &item_array[b];

        /* new column on N rows or on separation label */
        if (((b - a) % rows == 0) || (columns > 1 && !item->identifier[0] && item->name)) {
          column_end = b;
          break;
        }
      }

      column = &split.column(false);
    }

    const EnumPropertyItem *item = &item_array[a];

    if (new_column && (categories > 0) && (columns > 1) && item->identifier[0]) {
      column->label("", ICON_NONE);
      column->separator();
    }

    if (!item->identifier[0]) {
      if (item->name || columns > 1) {
        if (item->icon) {
          column->label(item->name, item->icon);
        }
        else if (item->name) {
          /* Do not use Layout::label here, as our root layout is a menu one,
           * it will add a fake blank icon! */
          uiDefBut(block,
                   ButtonType::Label,
                   item->name,
                   0,
                   0,
                   UI_UNIT_X * 5,
                   UI_UNIT_Y,
                   nullptr,
                   0.0,
                   0.0,
                   "");
        }
      }
      column->separator();
    }
    else {
      int icon = item->icon;
      std::optional<StringRef> description_static;
      if (!use_enum_copy_description) {
        description_static = item->description;
      }

      /* Use blank icon if there is none for this item (but for some other one) to make sure labels
       * align. */
      if (icon == ICON_NONE && has_item_with_icon) {
        icon = ICON_BLANK1;
      }

      Button *item_but;
      if (icon) {
        item_but = uiDefIconTextBut(block,
                                    ButtonType::ButMenu,
                                    icon,
                                    item->name,
                                    0,
                                    0,
                                    UI_UNIT_X * 5,
                                    UI_UNIT_Y,
                                    &handle->retvalue,
                                    description_static);
      }
      else {
        item_but = uiDefButV(block,
                             ButtonType::ButMenu,
                             item->name,
                             0,
                             0,
                             UI_UNIT_X * 5,
                             UI_UNIT_X,
                             &handle->retvalue,
                             0.0,
                             0.0,
                             description_static);
      }
      if (item->value == current_value) {
        item_but->flag |= UI_SELECT_DRAW;
      }

      button_enum_prop_value_set(item_but, item->value);

      if (use_enum_copy_description) {
        if (item->description && item->description[0]) {
          button_func_tooltip_set(
              item_but,
              [](bContext * /*C*/, void *argN, const StringRef /*tip*/) -> std::string {
                return *static_cast<const std::string *>(argN);
              },
              MEM_new<std::string>(__func__, item->description));
        }
      }
    }
  }

  block_layout_set_current(block, layout);
}

static void def_but_rna__panel_type(bContext *C, Layout *layout, void *arg)
{
  PanelType *panel_type = static_cast<PanelType *>(arg);
  if (panel_type) {
    item_paneltype_func(C, layout, panel_type);
  }
  else {
    layout->label(RPT_("Missing Panel"), ICON_NONE);
  }
}

void button_rna_menu_convert_to_panel_type(Button *but, const char *panel_type)
{
  BLI_assert(ELEM(but->type, ButtonType::Menu, ButtonType::Color));
  //  BLI_assert(but->menu_create_func == ui_def_but_rna__menu);
  //  BLI_assert((void *)but->poin == but);

  /* Any existing function argument and callback using it gets overwritten. */
  if (but->func_argN && but->func_argN_free_fn) {
    but->func_argN_free_fn(but->func_argN);
  }
  but->funcN = nullptr;

  but->menu_create_func = def_but_rna__panel_type;
  but->func_argN = MEM_new<std::string>(__func__, panel_type);
  but->func_argN_free_fn = but_func_argN_free<std::string>;
  but->func_argN_copy_fn = but_func_argN_copy<std::string>;
}

bool button_menu_draw_as_popover(const Button *but)
{
  return (but->menu_create_func == def_but_rna__panel_type);
}

static void def_but_rna__menu_type(bContext *C, Layout *layout, void *but_p)
{
  Button *but = static_cast<Button *>(but_p);
  const std::string &menu_type = *static_cast<const std::string *>(but->func_argN);
  MenuType *mt = WM_menutype_find(menu_type, true);
  if (mt) {
    item_menutype_func(C, layout, mt);
  }
  else {
    char msg[256];
    SNPRINTF_UTF8(msg, RPT_("Missing Menu: %s"), menu_type.c_str());
    layout->label(msg, ICON_NONE);
  }
}

void button_rna_menu_convert_to_menu_type(Button *but, const char *menu_type)
{
  BLI_assert(but->type == ButtonType::Menu);
  BLI_assert(but->menu_create_func == def_but_rna__menu);
  BLI_assert((void *)but->poin == but);

  /* Any existing function argument and callback using it gets overwritten. */
  if (but->func_argN && but->func_argN_free_fn) {
    but->func_argN_free_fn(but->func_argN);
  }
  but->funcN = nullptr;

  but->menu_create_func = def_but_rna__menu_type;
  but->func_argN_free_fn = but_func_argN_free<std::string>;
  but->func_argN_copy_fn = but_func_argN_copy<std::string>;
  but->func_argN = MEM_new<std::string>(__func__, menu_type);
}

static void but_submenu_enable(Block *block, Button *but)
{
  but->flag |= BUT_ICON_SUBMENU;
  block->content_hints |= BLOCK_CONTAINS_SUBMENU_BUT;
}

/**
 * def_but_rna_propname and def_but_rna
 * both take the same args except for propname vs prop, this is done so we can
 * avoid an extra lookup on 'prop' when its already available.
 *
 * When this kind of change won't disrupt branches, best look into making more
 * of our UI functions take prop rather than propname.
 */
static Button *def_but_rna(Block *block,
                           ButtonType type,
                           std::optional<StringRef> str,
                           int x,
                           int y,
                           short width,
                           short height,
                           PointerRNA *ptr,
                           PropertyRNA *prop,
                           int index,
                           float min,
                           float max,
                           std::optional<StringRef> tip)
{
  const PropertyType proptype = RNA_property_type(prop);
  int icon = 0;
  MenuCreateFunc func = nullptr;

  if (ELEM(type, ButtonType::Color, ButtonType::HsvCircle, ButtonType::HsvCube)) {
    BLI_assert(index == -1);
  }

  /* use rna values if parameters are not specified */
  if ((proptype == PROP_ENUM) &&
      ELEM(type, ButtonType::Menu, ButtonType::Row, ButtonType::ListRow))
  {
    Vector<EnumPropertyItem> items_buffer;
    const Span<EnumPropertyItem> item = RNA_property_enum_items(
        static_cast<bContext *>(block->evil_C), ptr, prop, items_buffer);

    int value;
    /* ButtonType::Menu is handled a little differently here */
    if (type == ButtonType::Menu) {
      value = RNA_property_enum_get(ptr, prop);
    }
    else {
      value = int(max);
    }

    const int i = RNA_enum_from_value(item, value);
    if (i != -1) {

      if (!str) {
        str = item[i].name;
#ifdef WITH_INTERNATIONAL
        str = CTX_IFACE_(RNA_property_translation_context(prop), *str);
#endif
      }

      icon = item[i].icon;
    }
    else {
      if (!str) {
        if (type == ButtonType::Menu) {
          str = "";
        }
        else {
          str = RNA_property_ui_name(prop);
        }
      }
    }

    if (type == ButtonType::Menu) {
      func = def_but_rna__menu;
    }
  }
  else {
    if (!str) {
      str = RNA_property_ui_name(prop);
    }
    icon = RNA_property_ui_icon(prop);
  }

  if (!tip && proptype != PROP_ENUM) {
    tip = RNA_property_ui_description(prop, ptr);
  }

  float step = -1.0f;
  float precision = -1.0f;
  if (proptype == PROP_INT) {
    int hardmin, hardmax, softmin, softmax, int_step;

    RNA_property_int_range(ptr, prop, &hardmin, &hardmax);
    RNA_property_int_ui_range(ptr, prop, &softmin, &softmax, &int_step);

    if (!ELEM(type, ButtonType::Row, ButtonType::ListRow) && min == max) {
      min = hardmin;
      max = hardmax;
    }
    step = int_step;
    precision = 0;
  }
  else if (proptype == PROP_FLOAT) {
    float hardmin, hardmax, softmin, softmax;

    RNA_property_float_range(ptr, prop, &hardmin, &hardmax);
    RNA_property_float_ui_range(ptr, prop, &softmin, &softmax, &step, &precision);

    if (!ELEM(type, ButtonType::Row, ButtonType::ListRow) && min == max) {
      min = hardmin;
      max = hardmax;
    }
  }
  else if (proptype == PROP_STRING) {
    min = 0;
    max = RNA_property_string_maxlength(prop);
    /* NOTE: 'max' may be zero (code for dynamically resized array). */
  }

  /* now create button */
  Button *but = def_but(block, type, *str, x, y, width, height, nullptr, min, max, tip);

  if (but->type == ButtonType::Num) {
    /* Set default values, can be overridden later. */
    button_number_step_size_set(but, step);
    button_number_precision_set(but, precision);
  }
  else if (but->type == ButtonType::NumSlider) {
    /* Set default values, can be overridden later. */
    button_number_slider_step_size_set(but, step);
    button_number_slider_precision_set(but, precision);
  }

  but->rnapoin = *ptr;
  but->rnaprop = prop;

  if (RNA_property_array_check(but->rnaprop)) {
    but->rnaindex = index;
  }
  else {
    but->rnaindex = 0;
  }

  if (icon) {
    def_but_icon(but, icon, UI_HAS_ICON);
  }

  if (type == ButtonType::Menu) {
    if (but->emboss == EmbossType::Pulldown) {
      but_submenu_enable(block, but);
    }
  }
  else if (type == ButtonType::SearchMenu) {
    if (proptype == PROP_POINTER) {
      /* Search buttons normally don't get undo, see: #54580. */
      but->flag |= BUT_UNDO;
    }
  }

  const char *info;
  if (but->rnapoin && !RNA_property_editable_info(&but->rnapoin, prop, &info)) {
    button_disable(but, info);
  }

  if (proptype == PROP_POINTER) {
    /* If the button shows an ID, automatically set it as focused in context so operators can
     * access it. */
    const PointerRNA pptr = RNA_property_pointer_get(ptr, prop);
    if (pptr && RNA_struct_is_ID(pptr.type)) {
      but->context = CTX_store_add(block->contexts, "id", &pptr);
    }
  }

  if (but->flag & BUT_UNDO && (but_is_rna_undo(but) == false)) {
    but->flag &= ~BUT_UNDO;
  }

  /* If this button uses units, calculate the step from this */
  if ((proptype == PROP_FLOAT) && button_is_unit(but)) {
    if (type == ButtonType::Num) {
      ButtonNumber *number_but = static_cast<ButtonNumber *>(but);
      number_but->step_size = get_but_step_unit(but, number_but->step_size);
    }
    if (type == ButtonType::NumSlider) {
      ButtonNumberSlider *number_but = static_cast<ButtonNumberSlider *>(but);
      number_but->step_size = get_but_step_unit(but, number_but->step_size);
    }
  }

  if (func) {
    but->menu_create_func = func;
    but->poin = reinterpret_cast<char *>(but);
  }

  return but;
}

static Button *def_but_rna_propname(Block *block,
                                    ButtonType type,
                                    std::optional<StringRef> str,
                                    int x,
                                    int y,
                                    short width,
                                    short height,
                                    PointerRNA *ptr,
                                    const StringRefNull propname,
                                    int index,
                                    float min,
                                    float max,
                                    const std::optional<StringRef> tip)
{
  PropertyRNA *prop = RNA_struct_find_property(ptr, propname.c_str());

  Button *but;
  if (prop) {
    but = def_but_rna(block, type, str, x, y, width, height, ptr, prop, index, min, max, tip);
  }
  else {
    but = def_but(block, type, propname, x, y, width, height, nullptr, min, max, tip);

    button_disable(but, N_("Unknown Property"));
  }

  return but;
}

static Button *def_but_operator_ptr(Block *block,
                                    ButtonType type,
                                    wmOperatorType *ot,
                                    wm::OpCallContext opcontext,
                                    const StringRef str,
                                    int x,
                                    int y,
                                    short width,
                                    short height,
                                    std::optional<StringRef> tip)
{
  if ((!tip || tip->is_empty()) && ot && ot->srna && !ot->get_description) {
    tip = RNA_struct_ui_description(ot->srna);
  }

  Button *but = def_but(block, type, str, x, y, width, height, nullptr, 0, 0, tip);
  button_operator_set(but, ot, opcontext);

  /* Enable quick tooltip label if this is a tool button without a label. */
  if (str.is_empty() && !block_is_popover(block) && but_is_tool(but)) {
    button_drawflag_enable(but, BUT_HAS_QUICK_TOOLTIP);
  }

  if (!ot) {
    button_disable(but, "");
  }

  return but;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Definition Wrappers
 * \{ */

Button *uiDefBut(Block *block,
                 ButtonTypeWithPointerType but_and_ptr_type,
                 const StringRef str,
                 int x,
                 int y,
                 short width,
                 short height,
                 void *poin,
                 float min,
                 float max,
                 const std::optional<StringRef> tip)
{
  Button *but = def_but(block, but_and_ptr_type, str, x, y, width, height, poin, min, max, tip);

  button_update(but);

  return but;
}

Button *uiDefButImage(
    Block *block, void *imbuf, int x, int y, short width, short height, const uchar color[4])
{
  Button *but = def_but(block, ButtonType::Image, "", x, y, width, height, imbuf, 0, 0, "");
  if (color) {
    copy_v4_v4_uchar(but->col, color);
  }
  else {
    but->col[0] = 255;
    but->col[1] = 255;
    but->col[2] = 255;
    but->col[3] = 255;
  }
  button_update(but);
  return but;
}

Button *uiDefButAlert(Block *block, AlertIcon icon, int x, int y, short width, short /*height*/)
{
  ImBuf *ibuf = icon_alert_imbuf_get(icon, float(width));
  if (ibuf) {
    if (icon == AlertIcon::Error) {
      uchar color[4];
      theme::get_color_4ubv(TH_ERROR, color);
      return uiDefButImage(block, ibuf, x, y, ibuf->x, ibuf->y, color);
    }
    const bTheme *btheme = theme::theme_get();
    return uiDefButImage(block, ibuf, x, y, ibuf->x, ibuf->y, btheme->tui.wcol_menu_back.text);
  }
  return nullptr;
}

void button_enum_prop_value_set(Button *but, int retval)
{
  but->retval = retval;
}

void button_retval_set(Button *but, int retval)
{
  but->retval = retval;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Auto-Complete
 * \{ */

struct AutoComplete {
  int matches;
  MutableCStr truncate;
  const char *startname;
  bool is_utf8;
};

AutoComplete *autocomplete_begin(const char *startname, size_t maxncpy, bool is_utf8)
{
  AutoComplete *autocpl;

  autocpl = MEM_new<AutoComplete>(__func__);
  autocpl->matches = 0;
  autocpl->truncate = MutableCStr(MEM_new_array_zeroed<char>(maxncpy, __func__), maxncpy);
  autocpl->startname = startname;
  autocpl->is_utf8 = is_utf8;

  return autocpl;
}

void autocomplete_update_name(AutoComplete *autocpl, const StringRef name)
{
  char *truncate = autocpl->truncate.data();
  const char *startname = autocpl->startname;
  const int len_max = int(autocpl->truncate.size()) - 1;
  int match_index = 0;
  for (int a = 0; a < len_max; a++) {
    /* Past the end of `name`, compare with its null terminator. */
    const char c = (a < name.size()) ? name[a] : '\0';
    if (startname[a] == 0 || startname[a] != c) {
      match_index = a;
      break;
    }
  }

  /* found a match */
  if (startname[match_index] == 0) {
    autocpl->matches++;
    /* first match */
    if (truncate[0] == 0) {
      name.copy_utf8_truncated(autocpl->truncate);
    }
    else {
      /* remove from truncate what is not in bone->name */
      for (int a = 0; a < len_max; a++) {
        if (a == name.size()) {
          truncate[a] = 0;
          break;
        }
        if (truncate[a] != name[a]) {
          truncate[a] = 0;
        }
      }
    }
  }
}

int autocomplete_end(AutoComplete *autocpl, char *autoname)
{
  if (autocpl->is_utf8) {
    /* Byte-wise matching can stop part way through a multi-byte character. */
    char *truncate = autocpl->truncate.data();
    size_t len_bytes;
    BLI_strnlen_utf8_ex(truncate, strlen(truncate), &len_bytes);
    truncate[len_bytes] = '\0';
  }

  int match = AUTOCOMPLETE_NO_MATCH;
  if (autocpl->truncate[0]) {
    if (autocpl->matches == 1) {
      match = AUTOCOMPLETE_FULL_MATCH;
    }
    else {
      match = AUTOCOMPLETE_PARTIAL_MATCH;
    }
    BLI_strncpy(autoname, autocpl->truncate.data(), autocpl->truncate.size());
  }
  else {
    if (autoname != autocpl->startname) { /* don't copy a string over itself */
      BLI_strncpy(autoname, autocpl->startname, autocpl->truncate.size());
    }
  }

  MEM_delete(autocpl->truncate.data());
  MEM_delete(autocpl);
  return match;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Preview Tiles
 * \{ */

#define PREVIEW_TILE_PAD (0.225f * UI_UNIT_X)

int preview_tile_size_x(const int size_px)
{
  const float pad = PREVIEW_TILE_PAD;
  return round_fl_to_int((size_px / 20.0f) * UI_UNIT_X + 2.0f * pad);
}

int preview_tile_size_y(const int size_px)
{
  const float font_height = UI_UNIT_Y;
  /* Add some extra padding to make things less tight vertically. */
  const float pad = PREVIEW_TILE_PAD;

  return round_fl_to_int(preview_tile_size_y_no_label(size_px) + font_height + pad);
}

int preview_tile_size_y_no_label(const int size_px)
{
  const float pad = PREVIEW_TILE_PAD;
  return round_fl_to_int((size_px / 20.0f) * UI_UNIT_Y + 2.0f * pad);
}

#undef PREVIEW_TILE_PAD

/** \} */

/* -------------------------------------------------------------------- */
/** \name RNA & Operator Button Wrappers
 * \{ */

static void but_update_and_icon_set(Button *but, int icon)
{
  if (icon) {
    def_but_icon(but, icon, UI_HAS_ICON);
  }

  button_update(but);
}

Button *uiDefButR(Block *block,
                  ButtonType type,
                  const std::optional<StringRef> str,
                  int x,
                  int y,
                  short width,
                  short height,
                  PointerRNA *ptr,
                  const StringRefNull propname,
                  int index,
                  float min,
                  float max,
                  const std::optional<StringRef> tip)
{
  Button *but = def_but_rna_propname(
      block, type, str, x, y, width, height, ptr, propname, index, min, max, tip);
  button_update(but);
  return but;
}
Button *uiDefButR_prop(Block *block,
                       ButtonType type,
                       const std::optional<StringRef> str,
                       int x,
                       int y,
                       short width,
                       short height,
                       PointerRNA *ptr,
                       PropertyRNA *prop,
                       int index,
                       float min,
                       float max,
                       const std::optional<StringRef> tip)
{
  Button *but = def_but_rna(
      block, type, str, x, y, width, height, ptr, prop, index, min, max, tip);
  button_update(but);
  return but;
}

Button *uiDefButO_ptr(Block *block,
                      ButtonType type,
                      wmOperatorType *ot,
                      wm::OpCallContext opcontext,
                      const StringRef str,
                      int x,
                      int y,
                      short width,
                      short height,
                      const std::optional<StringRef> tip)
{
  Button *but = def_but_operator_ptr(block, type, ot, opcontext, str, x, y, width, height, tip);
  button_update(but);
  return but;
}
Button *uiDefButO(Block *block,
                  ButtonType type,
                  const StringRefNull opname,
                  wm::OpCallContext opcontext,
                  std::optional<StringRef> str,
                  int x,
                  int y,
                  short width,
                  short height,
                  const std::optional<StringRef> tip)
{
  wmOperatorType *ot = WM_operatortype_find(opname.c_str(), false);
  if (!str && ot == nullptr) {
    str = opname;
  }
  return uiDefButO_ptr(block, type, ot, opcontext, *str, x, y, width, height, tip);
}

Button *uiDefIconBut(Block *block,
                     ButtonTypeWithPointerType but_and_ptr_type,
                     int icon,
                     int x,
                     int y,
                     short width,
                     short height,
                     void *poin,
                     float min,
                     float max,
                     const std::optional<StringRef> tip)
{
  Button *but = def_but(block, but_and_ptr_type, "", x, y, width, height, poin, min, max, tip);
  but_update_and_icon_set(but, icon);
  return but;
}
Button *uiDefIconPreviewBut(Block *block,
                            ButtonType type,
                            int icon,
                            int x,
                            int y,
                            short width,
                            short height,
                            void *poin,
                            float min,
                            float max,
                            const std::optional<StringRef> tip)
{
  Button *but = def_but(block, type, "", x, y, width, height, poin, min, max, tip);
  if (icon) {
    def_but_icon(but, icon, UI_HAS_ICON | BUT_ICON_PREVIEW);

    /* Use the exact button size for the preview. Or do we need to let the caller control this? */
    but->drawflag |= BUT_NO_PREVIEW_PADDING;
    but->drawflag &= ~BUT_ICON_LEFT;
  }

  button_update(but);
  return but;
}
Button *uiDefIconButR(Block *block,
                      ButtonType type,
                      int icon,
                      int x,
                      int y,
                      short width,
                      short height,
                      PointerRNA *ptr,
                      const StringRefNull propname,
                      int index,
                      float min,
                      float max,
                      const std::optional<StringRef> tip)
{
  Button *but = def_but_rna_propname(
      block, type, "", x, y, width, height, ptr, propname, index, min, max, tip);
  but_update_and_icon_set(but, icon);
  return but;
}
Button *uiDefIconButR_prop(Block *block,
                           ButtonType type,
                           int icon,
                           int x,
                           int y,
                           short width,
                           short height,
                           PointerRNA *ptr,
                           PropertyRNA *prop,
                           int index,
                           float min,
                           float max,
                           const std::optional<StringRef> tip)
{
  Button *but = def_but_rna(block, type, "", x, y, width, height, ptr, prop, index, min, max, tip);
  but_update_and_icon_set(but, icon);
  return but;
}

Button *uiDefIconButO_ptr(Block *block,
                          ButtonType type,
                          wmOperatorType *ot,
                          wm::OpCallContext opcontext,
                          int icon,
                          int x,
                          int y,
                          short width,
                          short height,
                          const std::optional<StringRef> tip)
{
  Button *but = def_but_operator_ptr(block, type, ot, opcontext, "", x, y, width, height, tip);
  but_update_and_icon_set(but, icon);
  return but;
}
Button *uiDefIconButO(Block *block,
                      ButtonType type,
                      const StringRefNull opname,
                      wm::OpCallContext opcontext,
                      int icon,
                      int x,
                      int y,
                      short width,
                      short height,
                      const std::optional<StringRef> tip)
{
  wmOperatorType *ot = WM_operatortype_find(opname.c_str(), false);
  return uiDefIconButO_ptr(block, type, ot, opcontext, icon, x, y, width, height, tip);
}

Button *uiDefIconTextBut(Block *block,
                         ButtonTypeWithPointerType but_and_ptr_type,
                         int icon,
                         const StringRef str,
                         int x,
                         int y,
                         short width,
                         short height,
                         void *poin,
                         const std::optional<StringRef> tip)
{
  Button *but = def_but(block, but_and_ptr_type, str, x, y, width, height, poin, 0.0f, 0.0f, tip);
  but_update_and_icon_set(but, icon);
  but->drawflag |= BUT_ICON_LEFT;
  return but;
}
Button *uiDefIconTextButR(Block *block,
                          ButtonType type,
                          int icon,
                          const std::optional<StringRefNull> str,
                          int x,
                          int y,
                          short width,
                          short height,
                          PointerRNA *ptr,
                          StringRefNull propname,
                          int index,
                          const std::optional<StringRef> tip)
{
  Button *but = def_but_rna_propname(
      block, type, str, x, y, width, height, ptr, propname, index, 0.0f, 0.0f, tip);
  but_update_and_icon_set(but, icon);
  but->drawflag |= BUT_ICON_LEFT;
  return but;
}
Button *uiDefIconTextButR_prop(Block *block,
                               ButtonType type,
                               int icon,
                               const std::optional<StringRef> str,
                               int x,
                               int y,
                               short width,
                               short height,
                               PointerRNA *ptr,
                               PropertyRNA *prop,
                               int index,
                               float min,
                               float max,
                               const std::optional<StringRef> tip)
{
  Button *but = def_but_rna(
      block, type, str, x, y, width, height, ptr, prop, index, min, max, tip);
  but_update_and_icon_set(but, icon);
  but->drawflag |= BUT_ICON_LEFT;
  return but;
}
Button *uiDefIconTextButO_ptr(Block *block,
                              ButtonType type,
                              wmOperatorType *ot,
                              wm::OpCallContext opcontext,
                              int icon,
                              const StringRef str,
                              int x,
                              int y,
                              short width,
                              short height,
                              const std::optional<StringRef> tip)
{
  Button *but = def_but_operator_ptr(block, type, ot, opcontext, str, x, y, width, height, tip);
  but_update_and_icon_set(but, icon);
  but->drawflag |= BUT_ICON_LEFT;
  return but;
}
Button *uiDefIconTextButO(Block *block,
                          ButtonType type,
                          const StringRefNull opname,
                          wm::OpCallContext opcontext,
                          int icon,
                          const StringRef str,
                          int x,
                          int y,
                          short width,
                          short height,
                          const std::optional<StringRef> tip)
{
  wmOperatorType *ot = WM_operatortype_find(opname.c_str(), false);
  if (str.is_empty()) {
    return uiDefIconButO_ptr(block, type, ot, opcontext, icon, x, y, width, height, tip);
  }
  return uiDefIconTextButO_ptr(block, type, ot, opcontext, icon, str, x, y, width, height, tip);
}

void button_operator_set(Button *but,
                         wmOperatorType *optype,
                         wm::OpCallContext opcontext,
                         const PointerRNA *opptr)
{
  but->optype = optype;
  but->opcontext = opcontext;
  but->flag &= ~BUT_UNDO; /* no need for but_is_rna_undo(), we never need undo here */

  if (but->opptr) {
    MEM_delete(but->opptr);
    but->opptr = nullptr;
  }
  if (opptr) {
    but->opptr = MEM_new<PointerRNA>(__func__, *opptr);
  }
}

void button_operator_set_never_call(Button *but)
{
  but->operator_never_call = true;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Block & Button Flags
 * \{ */

int blocklist_min_y_get(ListBaseT<Block> *lb)
{
  int min = 0;

  for (Block &block : *lb) {
    if (&block == lb->first_ || block.rect.ymin < min) {
      min = block.rect.ymin;
    }
  }

  return min;
}

void block_direction_set(Block *block, char direction)
{
  block->direction = direction;
}

void block_flag_enable(Block *block, int flag)
{
  block->flag |= flag;
}

void block_flag_disable(Block *block, int flag)
{
  block->flag &= ~flag;
}

void button_flag_enable(Button *but, int64_t flag)
{
  but->flag |= flag;
}

void button_flag_disable(Button *but, int64_t flag)
{
  but->flag &= ~flag;
}

bool button_flag_is_set(Button *but, int64_t flag)
{
  return (but->flag & flag) != 0;
}

void button_drawflag_enable(Button *but, int flag)
{
  but->drawflag |= flag;
}

void button_drawflag_disable(Button *but, int flag)
{
  but->drawflag &= ~flag;
}

void button_dragflag_enable(Button *but, int flag)
{
  but->dragflag |= flag;
}

void button_dragflag_disable(Button *but, int flag)
{
  but->dragflag &= ~flag;
}

void button_disable(Button *but, const char *disabled_hint)
{
  button_flag_enable(but, BUT_DISABLED);

  /* Only one disabled hint at a time currently. Don't override the previous one here. */
  if (but->disabled_info && but->disabled_info[0]) {
    return;
  }

  but->disabled_info = disabled_hint;
}

void button_color_set(Button *but, const uchar color[4])
{
  copy_v4_v4_uchar(but->col, color);
}

const ColorManagedDisplay *button_cm_display_get(Button &but)
{
  return block_cm_display_get(but.block);
}

bool button_is_color_gamma(Button &but)
{
  return button_is_color_gamma(&but);
}

void button_placeholder_set(Button *but, const StringRef placeholder_text)
{
  MEM_SAFE_DELETE(but->placeholder);
  if (placeholder_text.is_empty()) {
    but->placeholder = nullptr;
  }
  else {
    but->placeholder = BLI_strdupn(placeholder_text.data(), placeholder_text.size());
  }
}

const char *button_placeholder_get(Button *but)
{
  const char *placeholder = (but->placeholder) ? but->placeholder : nullptr;

  if (!placeholder && but->rnaprop) {
    if (but->type == ButtonType::SearchMenu) {
      StructRNA *type = RNA_property_pointer_type(&but->rnapoin, but->rnaprop);
      const short idcode = RNA_type_to_ID_code(type);
      if (idcode != 0) {
        RNA_enum_name(rna_enum_id_type_items, idcode, &placeholder);
        placeholder = CTX_IFACE_(BLT_I18NCONTEXT_ID_ID, placeholder);
      }
      else if (type && !STREQ(RNA_struct_identifier(type), "UnknownType")) {
        placeholder = RNA_struct_ui_name(type);
      }
    }
    else if (but->type == ButtonType::Text && but->icon == ICON_VIEWZOOM) {
      placeholder = CTX_IFACE_(BLT_I18NCONTEXT_ID_WINDOWMANAGER, "Search");
    }
  }

  return placeholder;
}

void button_type_set_menu_from_pulldown(Button *but)
{
  BLI_assert(but->type == ButtonType::Pulldown);
  but->type = ButtonType::Menu;
  button_drawflag_disable(but, BUT_TEXT_RIGHT);
  button_drawflag_enable(but, BUT_TEXT_LEFT);
}

int button_return_value_get(Button *but)
{
  return but->retval;
}

PointerRNA *button_operator_ptr_ensure(Button *but)
{
  if (but->optype && !but->opptr) {
    but->opptr = MEM_new<PointerRNA>(__func__, WM_operator_properties_create_ptr(but->optype));
  }

  return but->opptr;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Context & Callbacks
 * \{ */

void button_context_ptr_set(Block *block, Button *but, const StringRef name, const PointerRNA *ptr)
{
  bContextStore *ctx = CTX_store_add(block->contexts, name, ptr);
  ctx->used = true;
  but->context = ctx;
}

void button_context_int_set(Block *block, Button *but, const StringRef name, const int64_t value)
{
  bContextStore *ctx = CTX_store_add(block->contexts, name, value);
  ctx->used = true;
  but->context = ctx;
}

const PointerRNA *button_context_ptr_get(const Button *but,
                                         const StringRef name,
                                         const StructRNA *type)
{
  return CTX_store_ptr_lookup(but->context, name, type);
}

std::optional<StringRefNull> button_context_string_get(const Button *but, const StringRef name)
{
  if (!but->context) {
    return {};
  }
  return CTX_store_string_lookup(but->context, name);
}

std::optional<int64_t> button_context_int_get(const Button *but, const StringRef name)
{
  if (!but->context) {
    return {};
  }
  return CTX_store_int_lookup(but->context, name);
}

const bContextStore *button_context_get(const Button *but)
{
  return but->context;
}

void button_unit_type_set(Button *but, const int unit_type)
{
  but->unit_type = uchar(RNA_SUBTYPE_UNIT_VALUE(unit_type));
}

int button_unit_type_get(const Button *but)
{
  const int ownUnit = int(but->unit_type);

  /* own unit define always takes precedence over RNA provided, allowing for overriding
   * default value provided in RNA in a few special cases (i.e. Active Keyframe in Graph Edit)
   */
  /* XXX: this doesn't allow clearing unit completely, though the same could be said for icons */
  if ((ownUnit != 0) || (but->rnaprop == nullptr)) {
    return ownUnit << 16;
  }
  return RNA_SUBTYPE_UNIT(RNA_property_subtype(but->rnaprop));
}

void block_func_handle_set(Block *block, BlockHandleFunc func, void *arg)
{
  block->handle_func = func;
  block->handle_func_arg = arg;
}

void block_func_set(Block *block, ButtonHandleFunc func, void *arg1, void *arg2)
{
  block->func = func;
  block->func_arg1 = arg1;
  block->func_arg2 = arg2;
}

void block_funcN_set(Block *block,
                     ButtonHandleNFunc funcN,
                     void *argN,
                     void *arg2,
                     ButtonArgNFree func_argN_free_fn,
                     ButtonArgNCopy func_argN_copy_fn)
{
  if (block->func_argN) {
    block->func_argN_free_fn(block->func_argN);
  }

  block->funcN = funcN;
  block->func_argN = argN;
  block->func_argN_free_fn = func_argN_free_fn;
  block->func_argN_copy_fn = func_argN_copy_fn;
  block->func_arg2 = arg2;
}

void *button_func_argN_get(const Button *but)
{
  return but->func_argN;
}

void button_poin_menu_argN_set(Button *but,
                               void *poin,
                               void *argN,
                               ButtonArgNFree func_argN_free_fn,
                               ButtonArgNCopy func_argN_copy_fn)
{
  BLI_assert(but->type == ButtonType::Menu);
  but->poin = reinterpret_cast<char *>(poin);
  if (but->func_argN) {
    but->func_argN_free_fn(but->func_argN);
  }
  but->func_argN = argN;
  but->func_argN_free_fn = func_argN_free_fn;
  but->func_argN_copy_fn = func_argN_copy_fn;
}

void text_button_func_rename_set(
    Button *but, std::function<void(bContext &C, StringRefNull oldname)> rename_func)
{
  BLI_assert(but->type == ButtonType::Text);
  auto *text_button = static_cast<ButtonText *>(but);
  text_button->rename_func = std::move(rename_func);
}

void text_button_func_rename_full_set(Button *but,
                                      std::function<void(StringRefNull new_name)> rename_full_fun)
{
  BLI_assert(but->type == ButtonType::Text);
  auto *text_button = static_cast<ButtonText *>(but);
  text_button->rename_full_func = std::move(rename_full_fun);
}

void button_func_drawextra_set(Block *block,
                               std::function<void(const bContext *C, rcti *rect)> func)
{
  block->drawextra = std::move(func);
}

void button_func_set(Button *but, ButtonHandleFunc func, void *arg1, void *arg2)
{
  but->func = func;
  but->func_arg1 = arg1;
  but->func_arg2 = arg2;
}

void button_func_set(Button *but, std::function<void(bContext &)> func)
{
  but->apply_func = std::move(func);
}

void button_funcN_set(Button *but,
                      ButtonHandleNFunc funcN,
                      void *argN,
                      void *arg2,
                      ButtonArgNFree func_argN_free_fn,
                      ButtonArgNCopy func_argN_copy_fn)
{
  if (but->func_argN) {
    but->func_argN_free_fn(but->func_argN);
  }

  but->funcN = funcN;
  but->func_argN = argN;
  but->func_argN_free_fn = func_argN_free_fn;
  but->func_argN_copy_fn = func_argN_copy_fn;
  but->func_arg2 = arg2;
}

void button_func_complete_set(Button *but, ButtonCompleteFunc func, void *arg)
{
  but->autocomplete_func = func;
  but->autofunc_arg = arg;
}

void button_func_menu_step_set(Button *but, MenuStepFunc func)
{
  but->menu_step_func = func;
}

void button_menu_disable_hover_open(Button *but)
{
  but->menu_no_hover_open = true;
}

void button_func_quick_tooltip_set(Button *but, std::function<std::string(const Button *but)> func)
{
  but->tip_quick_func = std::move(func);
  button_drawflag_enable(but, BUT_HAS_QUICK_TOOLTIP);
}

void button_func_tooltip_set(Button *but, ButtonToolTipFunc func, void *arg, FreeArgFunc free_arg)
{
  but->tip_func = func;
  if (but->tip_arg_free) {
    but->tip_arg_free(but->tip_arg);
  }
  but->tip_arg = arg;
  but->tip_arg_free = free_arg;
}

void button_func_tooltip_custom_set(Button *but,
                                    ButtonToolTipCustomFunc func,
                                    void *arg,
                                    FreeArgFunc free_arg)
{
  but->tip_custom_func = func;
  if (but->tip_arg_free) {
    but->tip_arg_free(but->tip_arg);
  }
  but->tip_arg = arg;
  but->tip_arg_free = free_arg;
}

void button_func_pushed_state_set(Button *but, std::function<bool(const Button &)> func)
{
  but->pushed_state_func = std::move(func);
  button_update(but);
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Menu & Block Buttons
 * \{ */

Button *uiDefBlockBut(Block *block,
                      BlockCreateFunc func,
                      void *arg,
                      const StringRef str,
                      int x,
                      int y,
                      short width,
                      short height,
                      const std::optional<StringRef> tip)
{
  Button *but = def_but(block, ButtonType::Block, str, x, y, width, height, arg, 0.0, 0.0, tip);
  but->block_create_func = func;
  button_update(but);
  return but;
}

Button *uiDefBlockButN(Block *block,
                       BlockCreateFunc func,
                       void *argN,
                       const StringRef str,
                       int x,
                       int y,
                       short width,
                       short height,
                       const std::optional<StringRef> tip,
                       ButtonArgNFree func_argN_free_fn,
                       ButtonArgNCopy func_argN_copy_fn)
{
  Button *but = def_but(
      block, ButtonType::Block, str, x, y, width, height, nullptr, 0.0, 0.0, tip);
  but->block_create_func = func;
  if (but->func_argN) {
    but->func_argN_free_fn(but->func_argN);
  }
  but->func_argN = argN;
  but->func_argN_free_fn = func_argN_free_fn;
  but->func_argN_copy_fn = func_argN_copy_fn;
  button_update(but);
  return but;
}

Button *uiDefMenuBut(Block *block,
                     MenuCreateFunc func,
                     void *arg,
                     const StringRef str,
                     int x,
                     int y,
                     short width,
                     short height,
                     const std::optional<StringRef> tip)
{
  Button *but = def_but(block, ButtonType::Pulldown, str, x, y, width, height, arg, 0.0, 0.0, tip);
  but->menu_create_func = func;
  button_update(but);
  return but;
}

Button *uiDefIconTextMenuBut(Block *block,
                             MenuCreateFunc func,
                             void *arg,
                             int icon,
                             const StringRef str,
                             int x,
                             int y,
                             short width,
                             short height,
                             const std::optional<StringRef> tip)
{
  Button *but = def_but(block, ButtonType::Pulldown, str, x, y, width, height, arg, 0.0, 0.0, tip);

  def_but_icon(but, icon, UI_HAS_ICON);

  but->drawflag |= BUT_ICON_LEFT;
  but_submenu_enable(block, but);

  but->menu_create_func = func;
  button_update(but);

  return but;
}

Button *uiDefIconMenuBut(Block *block,
                         MenuCreateFunc func,
                         void *arg,
                         int icon,
                         int x,
                         int y,
                         short width,
                         short height,
                         const std::optional<StringRef> tip)
{
  Button *but = def_but(block, ButtonType::Pulldown, "", x, y, width, height, arg, 0.0, 0.0, tip);

  def_but_icon(but, icon, UI_HAS_ICON);
  but->drawflag &= ~BUT_ICON_LEFT;

  but->menu_create_func = func;
  button_update(but);

  return but;
}

Button *uiDefIconBlockBut(Block *block,
                          BlockCreateFunc func,
                          void *arg,
                          int icon,
                          int x,
                          int y,
                          short width,
                          short height,
                          const std::optional<StringRef> tip)
{
  Button *but = def_but(block, ButtonType::Block, "", x, y, width, height, arg, 0.0, 0.0, tip);

  def_but_icon(but, icon, UI_HAS_ICON);

  but->drawflag |= BUT_ICON_LEFT;

  but->block_create_func = func;
  button_update(but);

  return but;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Search Buttons
 * \{ */

Button *uiDefSearchBut(Block *block,
                       MutableCStr arg,
                       int icon,
                       int x,
                       int y,
                       short width,
                       short height,
                       const std::optional<StringRef> tip)
{
  Button *but = def_but(
      block, ButtonType::SearchMenu, "", x, y, width, height, arg.data(), 0.0, arg.size(), tip);

  def_but_icon(but, icon, UI_HAS_ICON);

  but->drawflag |= BUT_ICON_LEFT | BUT_TEXT_LEFT;

  button_update(but);

  return but;
}

void button_func_search_set(Button *but,
                            ButtonSearchCreateFn search_create_fn,
                            ButtonSearchUpdateFn search_update_fn,
                            void *arg,
                            FreeArgFunc search_arg_free_fn,
                            ButtonArgNCopy search_arg_copy_fn,
                            ButtonHandleFunc search_exec_fn,
                            void *active)
{
  ButtonSearch *search_but = static_cast<ButtonSearch *>(but);

  BLI_assert(but->type == ButtonType::SearchMenu);

  /* needed since callers don't have access to internal functions
   * (as an alternative we could expose it) */
  if (search_create_fn == nullptr) {
    search_create_fn = searchbox_create_generic;
  }

  search_but->popup_create_fn = search_create_fn;
  search_but->items_update_fn = search_update_fn;
  search_but->item_active = active;

  search_but->arg = std::shared_ptr<void>(
      arg,
      search_arg_free_fn ?
          search_arg_free_fn :
          [](void *) { /* Pointer does not need freeing, do nothing in the deleter callback. */ });

  if (search_exec_fn) {
#ifndef NDEBUG
    if (but->func) {
      /* watch this, can be cause of much confusion, see: #47691 */
      printf("%s: warning, overwriting button callback with search function callback!\n",
             __func__);
    }
#endif
    /* Handling will pass the active item as arg2 later, so keep it nullptr here. */
    if (search_arg_copy_fn) {
      /* XXX This is only done so `but_equals_old()` can recognize this button over redraws,
       * otherwise interaction breaks entirely. Unlike #button_funcN_set(), #button_func_set() sets
       * arg1, which takes part in the comparison, so the pointer needs to be stable over redraws.
       * #button_funcN_set() doesn't set it, but takes ownership of the memory and frees it later.
       * So give it a duplicate of the memory. */
      BLI_assert(search_arg_free_fn);
      button_funcN_set(but,
                       search_exec_fn,
                       search_arg_copy_fn(search_but->arg.get()),
                       nullptr,
                       search_arg_free_fn,
                       search_arg_copy_fn);
    }
    else {
      button_func_set(but, search_exec_fn, search_but->arg.get(), nullptr);
    }
  }

  /* search buttons show red-alert if item doesn't exist, not for menus. Don't do this for
   * buttons where any result is valid anyway, since any string will be valid anyway. */
  if (0 == (but->block->flag & BLOCK_LOOP) && !search_but->results_are_suggestions) {
    /* skip empty buttons, not all buttons need input, we only show invalid */
    if (!but->drawstr.empty()) {
      button_search_refresh(search_but);
    }
  }
}

void button_func_search_set_context_menu(Button *but, ButtonSearchContextMenuFn context_menu_fn)
{
  ButtonSearch *but_search = static_cast<ButtonSearch *>(but);
  BLI_assert(but->type == ButtonType::SearchMenu);

  but_search->item_context_menu_fn = context_menu_fn;
}

void button_func_search_set_sep_string(Button *but, const char *search_sep_string)
{
  ButtonSearch *but_search = static_cast<ButtonSearch *>(but);
  BLI_assert(but->type == ButtonType::SearchMenu);

  but_search->item_sep_string = search_sep_string;
}

void button_func_search_set_tooltip(Button *but, ButtonSearchTooltipFn tooltip_fn)
{
  ButtonSearch *but_search = static_cast<ButtonSearch *>(but);
  BLI_assert(but->type == ButtonType::SearchMenu);

  but_search->item_tooltip_fn = tooltip_fn;
}

void button_func_search_set_listen(Button *but, ButtonSearchListenFn listen_fn)
{
  ButtonSearch *but_search = static_cast<ButtonSearch *>(but);
  BLI_assert(but->type == ButtonType::SearchMenu);
  but_search->listen_fn = listen_fn;
}

void button_func_search_set_results_are_suggestions(Button *but, const bool value)
{
  ButtonSearch *but_search = static_cast<ButtonSearch *>(but);
  BLI_assert(but->type == ButtonType::SearchMenu);

  but_search->results_are_suggestions = value;
}

/* Callbacks for operator search button. */
static void operator_enum_search_update_fn(
    const bContext *C, void *but, const char *str, SearchItems *items, const bool /*is_first*/)
{
  wmOperatorType *ot = (static_cast<Button *>(but))->optype;
  PropertyRNA *prop = ot->prop;

  if (prop == nullptr) {
    printf("%s: %s has no enum property set\n", __func__, ot->idname);
  }
  else if (RNA_property_type(prop) != PROP_ENUM) {
    printf("%s: %s \"%s\" is not an enum property\n",
           __func__,
           ot->idname,
           RNA_property_identifier(prop));
  }
  else {
    /* Will create it if needed! */
    PointerRNA *ptr = button_operator_ptr_ensure(static_cast<Button *>(but));

    Vector<EnumPropertyItem> items_buffer;
    const Span<EnumPropertyItem> all_items = RNA_property_enum_items_gettexted(
        const_cast<bContext *>(C), ptr, prop, items_buffer);

    string_search::StringSearch<const EnumPropertyItem> search;

    for (const EnumPropertyItem &item : all_items) {
      search.add(item.name, &item);
    }

    const Vector<const EnumPropertyItem *> filtered_items = search.query(str);
    for (const EnumPropertyItem *item : filtered_items) {
      /* NOTE: need to give the index rather than the
       * identifier because the enum can be freed */
      if (!search_item_add(items, item->name, POINTER_FROM_INT(item->value), item->icon, 0, 0)) {
        break;
      }
    }
  }
}

static void operator_enum_search_exec_fn(bContext * /*C*/, void *but, void *arg2)
{
  wmOperatorType *ot = (static_cast<Button *>(but))->optype;
  /* Will create it if needed! */
  PointerRNA *opptr = button_operator_ptr_ensure(static_cast<Button *>(but));

  if (ot) {
    if (ot->prop) {
      RNA_property_enum_set(opptr, ot->prop, POINTER_AS_INT(arg2));
      /* We do not call op from here, will be called by button code.
       * apply_but_funcs_after() (in `interface_handlers.cc`)
       * called this func before checking operators,
       * because one of its parameters is the button itself! */
    }
    else {
      printf("%s: op->prop for '%s' is nullptr\n", __func__, ot->idname);
    }
  }
}

Button *uiDefSearchButO_ptr(Block *block,
                            wmOperatorType *ot,
                            IDProperty *properties,
                            MutableCStr arg,
                            int icon,
                            int x,
                            int y,
                            short width,
                            short height,
                            const std::optional<StringRef> tip)
{
  Button *but = uiDefSearchBut(block, arg, icon, x, y, width, height, tip);
  button_func_search_set(but,
                         searchbox_create_generic,
                         operator_enum_search_update_fn,
                         but,
                         nullptr,
                         nullptr,
                         operator_enum_search_exec_fn,
                         nullptr);

  but->optype = ot;
  but->opcontext = wm::OpCallContext::ExecDefault;

  if (properties) {
    PointerRNA *ptr = button_operator_ptr_ensure(but);
    /* Copy id-properties. */
    ptr->data = IDP_CopyProperty(properties);
  }

  return but;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Property Setters
 * \{ */

void button_hint_drawstr_set(Button *but, const char *string)
{
  button_add_shortcut(but, string, false);
}

void button_icon_scale_set(Button *but, const float scale)
{
  but->icon_scale = scale;
}

void button_icon_indicator_number_set(Button *but, const int indicator_number)
{
  icon_text_overlay_init_from_count(&but->icon_overlay_text, indicator_number);
}

void button_icon_indicator_set(Button *but, const char *string)
{
  STRNCPY_UTF8(but->icon_overlay_text.text, string);
}

void button_icon_indicator_color_set(Button *but, const uchar color[4])
{
  copy_v4_v4_uchar(but->icon_overlay_text.color, color);
}

void button_node_link_set(Button *but, bNodeSocket *socket, const float draw_color[4])
{
  but->flag |= BUT_NODE_LINK;
  but->custom_data = socket;
  rgba_float_to_uchar(but->col, draw_color);
}

void button_pushbutton_draw_as_overlay_set(Button *but, const bool value)
{
  ButtonPush *but_push = static_cast<ButtonPush *>(but);
  BLI_assert(but->type == ButtonType::But);

  but_push->draw_as_overlay = value;
}

void button_number_step_size_set(Button *but, float step_size)
{
  ButtonNumber *but_number = static_cast<ButtonNumber *>(but);
  BLI_assert(but->type == ButtonType::Num);

  but_number->step_size = step_size;
  BLI_assert(step_size > 0);
}

void button_number_precision_set(Button *but, float precision)
{
  ButtonNumber *but_number = static_cast<ButtonNumber *>(but);
  BLI_assert(but->type == ButtonType::Num);

  but_number->precision = precision;
  /* -1 is a valid value, UI code figures out an appropriate precision then. */
  BLI_assert(precision > -2);
}

void button_number_slider_step_size_set(Button *but, float step_size)
{
  ButtonNumberSlider *but_number = static_cast<ButtonNumberSlider *>(but);
  BLI_assert(but->type == ButtonType::NumSlider);

  but_number->step_size = step_size;
  BLI_assert(step_size > 0);
}

void button_number_slider_precision_set(Button *but, float precision)
{
  ButtonNumberSlider *but_number = static_cast<ButtonNumberSlider *>(but);
  BLI_assert(but->type == ButtonType::NumSlider);

  but_number->precision = precision;
  /* -1 is a valid value, UI code figures out an appropriate precision then. */
  BLI_assert(precision > -2);
}

void button_label_alpha_factor_set(Button *but, const float alpha_factor)
{
  ButtonLabel *but_label = reinterpret_cast<ButtonLabel *>(but);
  BLI_assert(but->type == ButtonType::Label);
  but_label->alpha_factor = alpha_factor;
}

void button_label_draw_icon_border_set(Button *but, const bool use_icon_border)
{
  ButtonLabel *but_label = reinterpret_cast<ButtonLabel *>(but);
  BLI_assert(but->type == ButtonType::Label);
  but_label->draw_icon_border = use_icon_border;
}

void button_search_preview_grid_size_set(Button *but, int rows, int cols)
{
  BLI_assert(but->type == ButtonType::SearchMenu);
  ButtonSearch *but_search = reinterpret_cast<ButtonSearch *>(but);
  but_search->preview_rows = rows;
  but_search->preview_cols = cols;
}

void button_view_item_draw_size_set(Button *but,
                                    const std::optional<int> draw_width,
                                    const std::optional<int> draw_height)
{
  BLI_assert(but->type == ButtonType::ViewItem);
  ButtonViewItem *but_view_item = reinterpret_cast<ButtonViewItem *>(but);
  but_view_item->draw_width = draw_width.value_or(0);
  but_view_item->draw_height = draw_height.value_or(0);
}

void button_focus_on_enter_event(wmWindow *win, Button *but)
{
  wmEvent event;
  wm_event_init_from_window(win, &event);

  event.type = EVT_BUT_OPEN;
  event.val = KM_PRESS;
  event.flag = static_cast<eWM_EventFlag>(0);
  event.customdata = but;
  event.customdata_free = false;

  WM_event_add(win, &event);
}

void button_func_hold_set(Button *but, ButtonHandleHoldFunc func, std::string arg)
{
  but->hold_func = func;
  MEM_delete(but->hold_arg);
  but->hold_arg = MEM_new<std::string>(__func__, std::move(arg));
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button String Access
 * \{ */

std::optional<EnumPropertyItem> button_rna_enum_item_get(bContext &C, Button &but)
{
  PointerRNA *ptr = nullptr;
  PropertyRNA *prop = nullptr;
  int value = 0;
  if (but.rnaprop && RNA_property_type(but.rnaprop) == PROP_ENUM) {
    ptr = &but.rnapoin;
    prop = but.rnaprop;
    value = ELEM(but.type, ButtonType::Row, ButtonType::Tab) ? int(but.hardmax) :
                                                               int(button_value_get(&but));
  }
  else if (but.optype) {
    wmOperatorType *ot = but.optype;

    /* So the context is passed to `itemf` functions. */
    PointerRNA *opptr = button_operator_ptr_ensure(&but);
    WM_operator_properties_sanitize(opptr, false);

    /* If the default property of the operator is an enum and is set, fetch the tooltip of the
     * selected value so that "Snap" and "Mirror" operator menus in the Animation Editors will
     * show tooltips for the different operations instead of the meaningless generic tooltip. */
    if (ot->prop && RNA_property_type(ot->prop) == PROP_ENUM) {
      if (RNA_struct_contains_property(opptr, ot->prop)) {
        ptr = opptr;
        prop = ot->prop;
        value = RNA_property_enum_get(opptr, ot->prop);
      }
    }
  }

  if (!ptr || !prop) {
    return std::nullopt;
  }

  EnumPropertyItem item;
  if (!RNA_property_enum_item_from_value_gettexted(&C, ptr, prop, value, &item)) {
    return std::nullopt;
  }

  return item;
}

std::string button_string_get_rna_property_identifier(const Button &but)
{
  if (!but.rnaprop) {
    return {};
  }
  return RNA_property_identifier(but.rnaprop);
}

std::string button_string_get_rna_struct_identifier(const Button &but)
{
  if (but.rnaprop && but.rnapoin) {
    return RNA_struct_identifier(but.rnapoin.type);
  }
  if (but.optype) {
    return but.optype->idname;
  }
  if (ELEM(but.type, ButtonType::Menu, ButtonType::Pulldown)) {
    if (MenuType *mt = button_menutype_get(&but)) {
      return mt->idname;
    }
  }
  if (but.type == ButtonType::Popover) {
    if (PanelType *pt = button_paneltype_get(&but)) {
      return pt->idname;
    }
  }
  return {};
}

std::string button_string_get_label(Button &but)
{
  if (!but.str.empty()) {
    size_t str_len = but.str.size();
    if (but.flag & BUT_HAS_SEP_CHAR) {
      const size_t sep_index = but.str.find_first_of(UI_SEP_CHAR);
      if (sep_index != std::string::npos) {
        str_len = sep_index;
      }
    }
    return but.str.substr(0, str_len);
  }

  return button_string_get_rna_label(but);
}

std::string button_context_menu_title_from_button(Button &but)
{
  if (but.type == ButtonType::ViewItem) {
    const auto &view_item_but = static_cast<const ButtonViewItem &>(but);
    if (view_item_but.view_item == nullptr) {
      return "";
    }
    const AbstractView &tree_view = view_item_but.view_item->get_view();
    return IFACE_(tree_view.get_context_menu_title());
  }
  return button_string_get_label(but);
}

std::string button_string_get_tooltip_label(const Button &but)
{
  if (!but.tip_quick_func) {
    return {};
  }
  return but.tip_quick_func(&but);
}

std::string button_string_get_rna_label(Button &but)
{
  if (but.rnaprop) {
    return RNA_property_ui_name(but.rnaprop, &but.rnapoin);
  }
  if (but.optype) {
    PointerRNA *opptr = button_operator_ptr_ensure(&but);
    return WM_operatortype_name(but.optype, opptr);
  }
  if (ELEM(but.type, ButtonType::Menu, ButtonType::Pulldown, ButtonType::Popover)) {
    if (MenuType *mt = button_menutype_get(&but)) {
      return CTX_TIP_(mt->translation_context, mt->label);
    }

    if (wmOperatorType *ot = button_operatortype_get_from_enum_menu(&but, nullptr)) {
      return WM_operatortype_name(ot, nullptr);
    }

    if (PanelType *pt = button_paneltype_get(&but)) {
      return CTX_TIP_(pt->translation_context, pt->label);
    }
  }
  return {};
}

std::string button_string_get_rna_label_context(const Button &but)
{
  if (but.rnaprop) {
    return RNA_property_translation_context(but.rnaprop);
  }
  if (but.optype) {
    return RNA_struct_translation_context(but.optype->srna);
  }
  if (ELEM(but.type, ButtonType::Menu, ButtonType::Pulldown)) {
    if (MenuType *mt = button_menutype_get(&but)) {
      return RNA_struct_translation_context(mt->rna_ext.srna);
    }
  }
  return BLT_I18NCONTEXT_DEFAULT_BPYRNA;
}

std::string button_string_get_tooltip(bContext &C, Button &but)
{
  if (but.tip_func) {
    return but.tip_func(&C, but.tip_arg, but.tip);
  }
  if (!but.tip.is_empty()) {
    return but.tip;
  }
  return button_string_get_rna_tooltip(C, but);
}

std::string button_string_get_rna_tooltip(bContext &C, Button &but)
{
  if (but.rnaprop) {
    const char *t = RNA_property_ui_description(but.rnaprop, &but.rnapoin);
    if (t && t[0]) {
      return t;
    }
  }
  else if (but.optype) {
    PointerRNA *opptr = button_operator_ptr_ensure(&but);
    const bContextStore *previous_ctx = CTX_store_get(&C);
    CTX_store_set(&C, but.context);
    std::string tmp = WM_operatortype_description(&C, but.optype, opptr);
    CTX_store_set(&C, previous_ctx);
    return tmp;
  }
  if (ELEM(but.type, ButtonType::Menu, ButtonType::Pulldown, ButtonType::Popover)) {
    if (MenuType *mt = button_menutype_get(&but)) {
      /* Not all menus are from Python. */
      if (mt->rna_ext.srna) {
        const char *t = RNA_struct_ui_description(mt->rna_ext.srna);
        if (t && t[0]) {
          return t;
        }
      }
    }

    if (wmOperatorType *ot = button_operatortype_get_from_enum_menu(&but, nullptr)) {
      return WM_operatortype_description(&C, ot, nullptr);
    }
  }

  return {};
}

std::string button_string_get_operator_keymap(bContext &C, Button &but)
{
  return but_event_operator_string(&C, &but).value_or("");
}

std::string button_string_get_property_keymap(bContext &C, Button &but)
{
  return but_event_property_operator_string(&C, &but).value_or("");
}

std::string button_extra_icon_string_get_label(const ButtonExtraOpIcon &extra_icon)
{
  wmOperatorType *optype = button_extra_operator_icon_optype_get(&extra_icon);
  PointerRNA *opptr = button_extra_operator_icon_opptr_get(&extra_icon);
  return WM_operatortype_name(optype, opptr);
}

std::string button_extra_icon_string_get_tooltip(bContext &C, const ButtonExtraOpIcon &extra_icon)
{
  wmOperatorType *optype = button_extra_operator_icon_optype_get(&extra_icon);
  PointerRNA *opptr = button_extra_operator_icon_opptr_get(&extra_icon);
  return WM_operatortype_description(&C, optype, opptr);
}

std::string button_extra_icon_string_get_operator_keymap(const bContext &C,
                                                         const ButtonExtraOpIcon &extra_icon)
{
  return but_extra_icon_event_operator_string(&C, &extra_icon).value_or("");
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Init / Exit
 * \{ */

void init()
{
  resources_init();
}

void init_userdef()
{
  /* Initialize UI variables from values set in the preferences. Fonts may
   * have been reloaded, so cached layouts using them are invalidated. */
  style_init();
  label_markdown_layout_invalidate();
}

void reinit_font()
{
  style_init();
  label_markdown_layout_invalidate();
}

void update_text_styles()
{
  const int fontid = BLF_default_style().fontid;
  if (BLF_has_variable_weight(fontid)) {
    return;
  }

  uiStyle *style = U.uistyles.first();
  const int weight = BLF_default_weight(fontid);
  const bool widget_weight_changed = (style->widget.character_weight != weight);
  style->paneltitle.character_weight = weight;
  style->grouplabel.character_weight = weight;
  style->widget.character_weight = weight;
  style->tooltip.character_weight = weight;

  /* The default style takes its weight from the widget style. */
  if (widget_weight_changed) {
    reinit_font();
  }
}

void exit()
{
  resources_free();
  button_clipboard_free();
}

void interface_tag_script_reload()
{
  interface_tag_script_reload_queries();
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Button Utilities
 * \{ */

int button_text_padding(const Button *button)
{
  return round_fl_to_int((UI_TEXT_MARGIN_X * U.widget_unit) / button->block->aspect);
}

std::string button_get_link(const Button *button, bContext *C)
{
  BLI_assert(button_opens_link(button));
  if (STREQ(button->optype->idname, "WM_OT_url_open")) {
    return RNA_string_get(button->opptr, "url");
  }
#ifdef WITH_PYTHON
  const char *expr_imports[] = {"bpy", nullptr};
  char expr[256];

  PropertyRNA *prop = RNA_struct_find_property(button->opptr, "type");

  const int active_item = RNA_property_enum_get(button->opptr, prop);
  EnumPropertyItem item;
  const bool found = RNA_property_enum_item_from_value(C, button->opptr, prop, active_item, &item);
  if (!found) {
    return "";
  }
  SNPRINTF_UTF8(
      expr, "bpy.types.WM_OT_url_open_preset.lookup_url_from_type('%s')", item.identifier);
  char *expr_result = nullptr;
  std::string link;
  if (BPY_run_string_as_string(C, expr_imports, expr, nullptr, &expr_result)) {
    link = expr_result;
    MEM_delete(expr_result);
  }
  return link;
#else
  return "";
#endif
}

void menutypes_ui()
{
  template_id_menu();
}

/** \} */

}  // namespace blender::ui
