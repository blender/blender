/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup spimage
 *
 * List of render slots in the Render Viewer sidebar.
 */

#include <fmt/format.h>

#include "DNA_image_types.h"
#include "DNA_scene_types.h"
#include "DNA_space_types.h"

#include "BLT_translation.hh"

#include "BKE_context.hh"
#include "BKE_image_render.hh"
#include "BKE_render_slots.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "ED_image.hh"

#include "UI_interface_c.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"
#include "UI_tree_view.hh"

#include "WM_api.hh"
#include "WM_types.hh"

namespace blender {

class RenderSlotTreeView : public ui::AbstractTreeView {
 private:
  Scene &scene_;

 public:
  RenderSlotTreeView(Scene &scene) : scene_(scene)
  {
    is_flat_ = true;
  }

  void build_tree() override;
};

struct RenderSlotDragData {
  Scene *scene;
  int index;
};

class RenderSlotDragController : public ui::AbstractViewItemDragController {
 private:
  RenderSlotDragData drag_data_;

 public:
  RenderSlotDragController(ui::AbstractTreeView &view, const RenderSlotDragData &drag_data)
      : AbstractViewItemDragController(view), drag_data_(drag_data)
  {
  }

  std::optional<eWM_DragDataType> get_drag_type() const override
  {
    return WM_DRAG_RENDER_SLOT;
  }

  void *create_drag_data() const override
  {
    return MEM_new<RenderSlotDragData>(__func__, drag_data_);
  }
};

class RenderSlotDropTarget : public ui::TreeViewItemDropTarget {
 private:
  Scene &scene_;
  int index_;

 public:
  RenderSlotDropTarget(ui::AbstractTreeViewItem &item, Scene &scene, const int index)
      : TreeViewItemDropTarget(item, ui::DropBehavior::Reorder), scene_(scene), index_(index)
  {
  }

  bool can_drop(const wmDrag &drag, const char ** /*r_disabled_hint*/) const override
  {
    if (drag.type != WM_DRAG_RENDER_SLOT) {
      return false;
    }
    const RenderSlotDragData &drag_data = *static_cast<const RenderSlotDragData *>(drag.poin);
    return drag_data.scene == &scene_ && drag_data.index != index_;
  }

  std::string drop_tooltip(const ui::DragInfo &drag_info) const override
  {
    const RenderSlotDragData &drag_data = *static_cast<const RenderSlotDragData *>(
        drag_info.drag_data.poin);
    const RenderSlot *drag_slot = BKE_render_slot_get(&scene_, drag_data.index);
    const RenderSlot *drop_slot = BKE_render_slot_get(&scene_, index_);
    if (drag_slot == nullptr || drop_slot == nullptr) {
      return "";
    }

    const char *text = (drag_info.drop_location == ui::DropLocation::Before) ?
                           TIP_("Move {} above {}") :
                           TIP_("Move {} below {}");
    return fmt::format(fmt::runtime(text), drag_slot->name, drop_slot->name);
  }

  bool on_drop(bContext *C, const ui::DragInfo &drag_info) const override
  {
    const int from = static_cast<const RenderSlotDragData *>(drag_info.drag_data.poin)->index;

    /* Index after the dragged slot is removed from its old place. */
    int to = index_;
    if (drag_info.drop_location == ui::DropLocation::Before) {
      to -= int(from < to);
    }
    else {
      to += int(from > to);
    }

    if (!BKE_render_slot_move_snapshot(&scene_, from, to)) {
      return false;
    }
    WM_event_add_notifier(C, NC_IMAGE | ND_DRAW, nullptr);
    return true;
  }
};

class RenderSlotItem : public ui::AbstractTreeViewItem {
 private:
  Scene &scene_;
  RenderSlot &slot_;
  int index_;

 public:
  RenderSlotItem(Scene &scene, RenderSlot &slot, const int index)
      : scene_(scene), slot_(slot), index_(index)
  {
    label_ = slot.name;
  }

  void build_row(ui::Layout &row) override
  {
    /* Gray out empty slots. */
    const bool has_result = BKE_render_slot_has_result(&scene_, index_);
    row.active_set(has_result);

    uiItemL_ex(&row, label_, ICON_NONE, false, false);
  }

  std::optional<bool> should_be_active() const override
  {
    return BKE_render_slot_active_index(&scene_) == index_;
  }

  void on_activate(bContext &C) override
  {
    BKE_render_slot_set_active(&scene_, index_);
    WM_event_add_notifier(&C, NC_IMAGE | ND_DRAW, nullptr);
  }

  bool supports_renaming() const override
  {
    return is_snapshot();
  }

  bool rename(const bContext &C, StringRefNull new_name) override
  {
    if (!is_snapshot()) {
      return false;
    }

    PointerRNA slot_ptr = RNA_pointer_create_discrete(
        &BKE_image_scene_render_get(&scene_)->id, RNA_RenderSlot, &slot_);
    PropertyRNA *prop = RNA_struct_find_property(&slot_ptr, "name");
    RNA_property_string_set(&slot_ptr, prop, new_name.c_str());
    RNA_property_update(&const_cast<bContext &>(C), &slot_ptr, prop);
    return true;
  }

  void delete_item(bContext *C) override
  {
    if (BKE_render_slot_get(&scene_, index_) != &slot_) {
      return;
    }

    /* Copy name for the report, as the slot is freed. */
    const std::string name = slot_.name;
    if (BKE_render_slot_remove(&scene_, index_)) {
      WM_global_reportf(RPT_INFO, "Removed %s", name.c_str());
      WM_event_add_notifier(C, NC_IMAGE | ND_DRAW, nullptr);
    }
  }

  std::unique_ptr<ui::AbstractViewItemDragController> create_drag_controller() const override
  {
    if (!is_snapshot()) {
      return nullptr;
    }
    return std::make_unique<RenderSlotDragController>(get_tree_view(),
                                                      RenderSlotDragData{&scene_, index_});
  }

  std::unique_ptr<ui::TreeViewItemDropTarget> create_drop_target() override
  {
    if (!is_snapshot()) {
      return nullptr;
    }
    return std::make_unique<RenderSlotDropTarget>(*this, scene_, index_);
  }

 private:
  bool is_snapshot() const
  {
    return slot_.flag & RENDER_SLOT_SNAPSHOT;
  }
};

/* Line between the last and previous renders, snapshots and the animation slot. */
class SeparatorItem : public ui::AbstractTreeViewItem {
 public:
  SeparatorItem()
  {
    this->disable_interaction();
    this->disable_activatable();
  }

  int height() const override
  {
    return UI_UNIT_Y * 0.4f;
  }

  void build_row(ui::Layout &row) override
  {
    /* Wide enough to stretch over the row, and the line is only drawn with emboss. */
    ui::Block *block = row.block();
    block_emboss_set(block, ui::EmbossType::Emboss);
    uiDefBut(block,
             ui::ButtonType::SeprLine,
             "",
             0,
             0,
             UI_UNIT_X * 10,
             this->height(),
             nullptr,
             0,
             0,
             "");
  }

  std::optional<bool> should_be_active() const override
  {
    return false;
  }
};

void RenderSlotTreeView::build_tree()
{
  constexpr int group_flags = RENDER_SLOT_SNAPSHOT | RENDER_SLOT_ANIMATION;

  for (const int index : IndexRange(BKE_render_slots_num(&scene_))) {
    RenderSlot &slot = *BKE_render_slot_get(&scene_, index);
    if (slot.prev && (slot.prev->flag & group_flags) != (slot.flag & group_flags)) {
      this->add_tree_item<SeparatorItem>();
    }
    this->add_tree_item<RenderSlotItem>(scene_, slot, index);
  }
}

void uiTemplateRenderSlots(ui::Layout *layout, bContext *C)
{
  const SpaceImage *sima = CTX_wm_space_image(C);
  if (sima == nullptr || !(sima->flag & SI_RENDER_VIEWER) || sima->iuser_scene == nullptr) {
    return;
  }

  ui::AbstractTreeView *tree_view = block_add_view(
      *layout->block(),
      "Render Slots Tree View",
      std::make_unique<RenderSlotTreeView>(*sima->iuser_scene));
  tree_view->set_context_menu_title("Render Slot");

  ui::TreeViewBuilder::build_tree_view(*C, *tree_view, *layout);
}

}  // namespace blender
