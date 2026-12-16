/* SPDX-FileCopyrightText: 2011 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BLI_index_range.hh"
#include "BLI_math_vector_types.hh"
#include "BLI_string_utf8.hh"

#include "DNA_movieclip_types.h"
#include "DNA_tracking_types.h"

#include "BKE_context.hh"
#include "BKE_lib_id.hh"
#include "BKE_movieclip.hh"
#include "BKE_tracking.hh"

#include "RNA_access.hh"
#include "RNA_prototypes.hh"

#include "UI_interface.hh"
#include "UI_interface_layout.hh"
#include "UI_resources.hh"

#include "COM_node_operation.hh"

#include "node_composite_util.hh"

namespace blender::nodes::node_composite_track_position_cc {

NODE_STORAGE_FUNCS(NodeTrackPosData)

static const EnumPropertyItem mode_items[] = {
    {CMP_NODE_TRACK_POSITION_ABSOLUTE,
     "ABSOLUTE",
     0,
     N_("Absolute"),
     N_("Returns the position and speed of the marker at the current scene frame relative to the "
        "zero origin of the tracking space")},
    {CMP_NODE_TRACK_POSITION_RELATIVE_START,
     "RELATIVE_START",
     0,
     N_("Relative Start"),
     N_("Returns the position and speed of the marker at the current scene frame relative to the "
        "position of the first non-disabled marker in the track")},
    {CMP_NODE_TRACK_POSITION_RELATIVE_FRAME,
     "RELATIVE_FRAME",
     0,
     N_("Relative Frame"),
     N_("Returns the position and speed of the marker at the current scene frame relative to the "
        "position of the marker at the current scene frame plus the user given relative frame")},
    {CMP_NODE_TRACK_POSITION_ABSOLUTE_FRAME,
     "ABSOLUTE_FRAME",
     0,
     N_("Absolute Frame"),
     N_("Returns the position and speed of the marker at the given absolute frame")},
};

static void node_declare(NodeDeclarationBuilder &b)
{
  b.add_input<decl::Menu>("Mode"_ustr)
      .default_value(CMP_NODE_TRACK_POSITION_ABSOLUTE)
      .static_items(mode_items)
      .optional_label();
  b.add_input<decl::Int>("Frame"_ustr)
      .usage_by_menu(
          "Mode"_ustr,
          {CMP_NODE_TRACK_POSITION_RELATIVE_FRAME, CMP_NODE_TRACK_POSITION_ABSOLUTE_FRAME});

  b.add_output<decl::Float>("X"_ustr);
  b.add_output<decl::Float>("Y"_ustr);
  b.add_output<decl::Vector>("Speed"_ustr).subtype(PROP_VELOCITY).dimensions(4);
}

static void node_init(bNodeTree * /*node_tree*/, bNode *node)
{
  NodeTrackPosData *data = MEM_new<NodeTrackPosData>(__func__);
  node->storage = data;
}

static void node_init_api(const bContext *C, PointerRNA *node_ptr)
{
  const Scene *scene = CTX_data_scene(C);
  MovieClip *movie_clip = scene->clip;
  if (!movie_clip) {
    return;
  }

  bNode *node = node_ptr->data_as<bNode>();
  node->id = &movie_clip->id;
  id_us_plus(&movie_clip->id);

  NodeTrackPosData &data = node_storage(*node);
  const MovieTrackingObject *tracking_object = BKE_tracking_object_get_active(
      &movie_clip->tracking);
  STRNCPY_UTF8(data.tracking_object, tracking_object->name);

  if (tracking_object->active_track) {
    STRNCPY_UTF8(data.track_name, tracking_object->active_track->name);
  }
}

static void node_draw_buttons(ui::Layout &layout, bContext *C, PointerRNA *ptr)
{
  bNode *node = static_cast<bNode *>(ptr->data);

  template_id(&layout, C, ptr, "clip", nullptr, "CLIP_OT_open", nullptr);

  if (node->id) {
    MovieClip *clip = id_cast<MovieClip *>(node->id);
    MovieTracking *tracking = &clip->tracking;
    MovieTrackingObject *tracking_object;
    NodeTrackPosData *data = (NodeTrackPosData *)node->storage;
    PointerRNA tracking_ptr = RNA_pointer_create_discrete(&clip->id, RNA_MovieTracking, tracking);

    ui::Layout &col = layout.column(false);
    col.prop_search(ptr, "tracking_object", &tracking_ptr, "objects", "", ICON_OBJECT_DATA);

    tracking_object = BKE_tracking_object_get_named(tracking, data->tracking_object);
    if (tracking_object) {
      PointerRNA object_ptr = RNA_pointer_create_discrete(
          &clip->id, RNA_MovieTrackingObject, tracking_object);

      col.prop_search(ptr, "track_name", &object_ptr, "tracks", "", ICON_ANIM_DATA);
    }
    else {
      layout.prop(ptr, "track_name", ui::ITEM_R_SPLIT_EMPTY_NAME, "", ICON_ANIM_DATA);
    }
  }
}

using namespace blender::compositor;

class TrackPositionOperation : public NodeOperation {
 public:
  using NodeOperation::NodeOperation;

  void execute() override
  {
    MovieTrackingTrack *track = get_movie_tracking_track();

    if (!track) {
      execute_invalid();
      return;
    }

    const float2 current_marker_position = compute_marker_position_at_frame(track, get_frame());
    const int2 size = get_size();

    execute_position(track, current_marker_position, size);
    execute_speed(track, current_marker_position, size);
  }

  void execute_position(MovieTrackingTrack *track, float2 current_marker_position, int2 size)
  {
    if (!this->is_result_needed("X"_ustr) && !this->is_result_needed("Y"_ustr)) {
      return;
    }

    /* Compute the position relative to the reference marker position. Multiply by the size to get
     * the position in pixel space. */
    const float2 reference_marker_position = compute_reference_marker_position(track);
    const float2 position = (current_marker_position - reference_marker_position) * float2(size);

    if (this->is_result_needed("X"_ustr)) {
      Result &x_result = this->get_result("X"_ustr);
      x_result.allocate_single_value();
      x_result.set_single_value(position.x);
    }

    if (this->is_result_needed("Y"_ustr)) {
      Result &y_result = this->get_result("Y"_ustr);
      y_result.allocate_single_value();
      y_result.set_single_value(position.y);
    }
  }

  void execute_speed(MovieTrackingTrack *track, float2 current_marker_position, int2 size)
  {
    if (!this->is_result_needed("Speed"_ustr)) {
      return;
    }

    Result &result = this->get_result("Speed"_ustr);

    /* Compute the speed as the difference between the previous marker position and the current
     * marker position. Notice that we compute the speed from the current to the previous position,
     * not the other way around. */
    const float2 previous_marker_position = compute_temporally_neighboring_marker_position(
        track, current_marker_position, -1);
    const float2 speed_toward_previous = previous_marker_position - current_marker_position;

    /* Compute the speed as the difference between the current marker position and the next marker
     * position. */
    const float2 next_marker_position = compute_temporally_neighboring_marker_position(
        track, current_marker_position, 1);
    const float2 speed_toward_next = current_marker_position - next_marker_position;

    /* Encode both speeds in a 4D vector. Multiply by the size to get the speed in pixel space. */
    const float4 speed = float4(speed_toward_previous * float2(size),
                                speed_toward_next * float2(size));

    result.allocate_single_value();
    result.set_single_value(speed);
  }

  void execute_invalid()
  {
    if (this->is_result_needed("X"_ustr)) {
      Result &x_result = this->get_result("X"_ustr);
      x_result.allocate_single_value();
      x_result.set_single_value(0.0f);
    }
    if (this->is_result_needed("Y"_ustr)) {
      Result &y_result = this->get_result("Y"_ustr);
      y_result.allocate_single_value();
      y_result.set_single_value(0.0f);
    }
    if (this->is_result_needed("Speed"_ustr)) {
      Result &speed_result = this->get_result("Speed"_ustr);
      speed_result.allocate_single_value();
      speed_result.set_single_value(float4(0.0f));
    }
  }

  /* Compute the position of the marker that is delta time away from the evaluation frame. If no
   * marker exist for that particular frame or is disabled, the current marker position is
   * returned. This is useful for computing the speed by providing small negative and positive
   * delta times. */
  float2 compute_temporally_neighboring_marker_position(MovieTrackingTrack *track,
                                                        float2 current_marker_position,
                                                        int time_delta)
  {
    const int local_frame_number = BKE_movieclip_remap_scene_to_clip_frame(
        get_movie_clip(), get_frame() + time_delta);
    MovieTrackingMarker *marker = BKE_tracking_marker_get_exact(track, local_frame_number);

    if (marker == nullptr || marker->flag & MARKER_DISABLED) {
      return current_marker_position;
    }

    return float2(marker->pos);
  }

  /* Compute the position of the reference marker which the output position will be computed
   * relative to. For non-relative modes, this is just the zero origin or the tracking space. See
   * the get_mode() method for more information. */
  float2 compute_reference_marker_position(MovieTrackingTrack *track)
  {
    switch (get_mode()) {
      case CMP_NODE_TRACK_POSITION_RELATIVE_START:
        return compute_first_marker_position(track);
      case CMP_NODE_TRACK_POSITION_RELATIVE_FRAME:
        return compute_marker_position_at_frame(track, get_relative_frame());
      case CMP_NODE_TRACK_POSITION_ABSOLUTE:
      case CMP_NODE_TRACK_POSITION_ABSOLUTE_FRAME:
        return float2(0.0f);
    }

    return float2(0.0f);
  }

  /* Compute the position of the first non-disabled marker in the track. */
  float2 compute_first_marker_position(MovieTrackingTrack *track)
  {
    for (const int i : IndexRange(track->markersnr)) {
      MovieTrackingMarker &marker = track->markers[i];

      if (marker.flag & MARKER_DISABLED) {
        continue;
      }

      return float2(marker.pos);
    }

    return float2(0.0f);
  }

  /* Compute the marker position at the given frame, if no such marker exist, return the position
   * of the temporally nearest marker before it, if no such marker exist, return the position of
   * the temporally nearest marker after it. */
  float2 compute_marker_position_at_frame(MovieTrackingTrack *track, int frame)
  {
    const int local_frame_number = BKE_movieclip_remap_scene_to_clip_frame(get_movie_clip(),
                                                                           frame);
    MovieTrackingMarker *marker = BKE_tracking_marker_get(track, local_frame_number);
    return float2(marker->pos);
  }

  /* Get the movie tracking track corresponding to the given object and track names. If no such
   * track exist, return nullptr. */
  MovieTrackingTrack *get_movie_tracking_track()
  {
    MovieClip *movie_clip = get_movie_clip();
    if (!movie_clip) {
      return nullptr;
    }

    MovieTracking *movie_tracking = &movie_clip->tracking;

    MovieTrackingObject *movie_tracking_object = BKE_tracking_object_get_named(
        movie_tracking, node_storage(node()).tracking_object);
    if (!movie_tracking_object) {
      return nullptr;
    }

    return BKE_tracking_object_find_track_with_name(movie_tracking_object,
                                                    node_storage(node()).track_name);
  }

  /* Get the size of the movie clip at the evaluation frame. This is constant for all frames in
   * most cases. */
  int2 get_size()
  {
    MovieClipUser user = {};
    BKE_movieclip_user_set_frame(&user, get_frame());

    int2 size;
    BKE_movieclip_get_size(get_movie_clip(), &user, &size.x, &size.y);

    return size;
  }

  /* In the CMP_NODE_TRACK_POSITION_RELATIVE_FRAME mode, this represents the offset that will be
   * added to the current scene frame. See the get_mode() method for more information. */
  int get_relative_frame()
  {
    return this->get_input("Frame"_ustr).get_single_value_default<int>();
  }

  /* Get the frame where the marker will be retrieved. This is the absolute frame for the absolute
   * mode and the current scene frame otherwise. */
  int get_frame()
  {
    if (get_mode() == CMP_NODE_TRACK_POSITION_ABSOLUTE_FRAME) {
      return get_absolute_frame();
    }

    return context().get_frame_number();
  }

  /* In the CMP_NODE_TRACK_POSITION_ABSOLUTE_FRAME mode, this represents the frame where the marker
   * will be retrieved. See the get_mode() method for more information. */
  int get_absolute_frame()
  {
    return this->get_input("Frame"_ustr).get_single_value_default<int>();
  }

  CMPNodeTrackPositionMode get_mode()
  {
    return CMPNodeTrackPositionMode(
        this->get_input("Mode"_ustr).get_single_value_default<MenuValue>().value);
  }

  MovieClip *get_movie_clip()
  {
    return id_cast<MovieClip *>(node().id);
  }

  bool uses_asynchronous_execution() const override
  {
    return false;
  }
};

static NodeOperation *get_compositor_operation(Context &context, const bNode &node)
{
  return new TrackPositionOperation(context, node);
}

static void node_register()
{
  static bke::bNodeType ntype;

  cmp_node_type_base(&ntype, "CompositorNodeTrackPos"_ustr, CMP_NODE_TRACKPOS);
  ntype.ui_name = "Track Position";
  ntype.ui_description =
      "Provide information about motion tracking points, such as x and y values";
  ntype.enum_name_legacy = "TRACKPOS";
  ntype.nclass = NODE_CLASS_INPUT;
  ntype.declare = node_declare;
  ntype.draw_buttons = node_draw_buttons;
  ntype.initfunc = node_init;
  ntype.initfunc_api = node_init_api;
  bke::node_type_storage(ntype,
                         "NodeTrackPosData",
                         node_free_standard_storage<NodeTrackPosData>,
                         node_copy_standard_storage<NodeTrackPosData>);
  ntype.get_compositor_operation = get_compositor_operation;

  bke::node_register_type(ntype);
}
NOD_REGISTER_NODE(node_register)

}  // namespace blender::nodes::node_composite_track_position_cc
