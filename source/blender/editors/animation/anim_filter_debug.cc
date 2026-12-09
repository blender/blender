/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

#include "BKE_lib_id.hh"
#include "BKE_main_idmap.hh"

#include "ED_anim_filter_debug.hh"

#include "RNA_access.hh"

namespace blender::ed::animfilter {

std::ostream &operator<<(std::ostream &stream, const DataChannelType type)
{
  switch (type) {
    case DataChannelType::FCURVE:
      stream << "FCURVE";
      break;
    case DataChannelType::GREASE_PENCIL:
      stream << "GREASE_PENCIL";
      break;
    case DataChannelType::DRIVER:
      stream << "DRIVER";
      break;
    case DataChannelType::SENTINEL:
      stream << "SENTINEL";
      break;
  }
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const AnimationChannelType type)
{
  switch (type) {
    case AnimationChannelType::UNKNOWN:
      stream << "UNKNOWN";
      break;
    case AnimationChannelType::DATA:
      stream << "DATA";
      break;
    case AnimationChannelType::SUMMARY:
      stream << "SUMMARY";
      break;
  }
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const ChannelTagType type)
{
  switch (type) {
    case ChannelTagType::FCURVE_GROUP:
      stream << "FCURVE_GROUP";
      break;
    case ChannelTagType::ACTION_STRIP:
      stream << "ACTION_STRIP";
      break;
    case ChannelTagType::ACTION_LAYER:
      stream << "ACTION_LAYER";
      break;
    case ChannelTagType::ACTION_SLOT:
      stream << "ACTION_SLOT";
      break;
    case ChannelTagType::ACTION:
      stream << "ACTION";
      break;
    case ChannelTagType::BONE:
      stream << "BONE";
      break;
    case ChannelTagType::ANIMATED_ID:
      stream << "ANIMATED_ID";
      break;
    case ChannelTagType::SHAPE_KEY:
      stream << "SHAPE_KEY";
      break;
    case ChannelTagType::GREASEPENCIL_GROUP:
      stream << "GREASEPENCIL_GROUP";
      break;
    case ChannelTagType::ACTION_CHANNELBAG:
      stream << "ACTION_CHANNELBAG";
      break;
  }
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const ChannelTag &tag)
{
  stream << tag.tag_type() << " '" << tag.label() << "'";
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const ChannelTagSet &tagset)
{
  stream << "[";
  bool is_first = true;
  for (const ChannelTag &tag : tagset.all()) {
    if (!is_first) {
      stream << "; ";
    }
    is_first = false;
    stream << tag;
  }
  stream << "]";
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const ChannelTagStack &tagstack)
{
  stream << "[";
  bool is_first = true;
  for (const ChannelTag &tag : tagstack.snapshot()) {
    if (!is_first) {
      stream << "; ";
    }
    is_first = false;
    stream << tag;
  }
  stream << "]";
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const ParsedSourcePath &rna_path)
{
  if (rna_path.items.is_empty()) {
    stream << "-empty path-";
  }
  else {
    stream << rna_path.to_string();
  }
  return stream;
}

std::ostream &operator<<(std::ostream &stream, const CollectionFilters &filters)
{
  stream << "CollectionFilters("
         << "only_selected=" << filters.only_selected << ", "
         << "show_hidden=" << filters.show_hidden << ", "
         << "only_errors=" << filters.only_errors << ", "
         << "ignore_modifier_ids=" << filters.ignore_modifier_ids << ", "
         << "use_filter_text_invert=" << filters.use_filter_text_invert << ", "
         << "filter_text=" << filters.filter_text << ", "
         << "channel_type_allowlist=" << filters.channel_type_allowlist.size() << "items, "
         << "id_type_blocklist=" << filters.id_type_blocklist.size() << " items"
         << ")";
  return stream;
}
std::ostream &operator<<(std::ostream &stream, const GroupingParameters &params)
{
  stream << "GroupingParameters("
         << "tag_order=";
  for (const ChannelTagType tag_type : params.tag_order) {
    stream << tag_type << ", ";
  }
  stream << "use_minimal_grouping=" << params.use_minimal_grouping << ")";
  return stream;
}

static void channel_ident_stream_to(std::ostream &stream,
                                    const ChannelIdentifier &chan,
                                    const ID *owner_id)
{
  stream << "[";
  if (chan.owner_session_uid == MAIN_ID_SESSION_UID_UNSET) {
    stream << "-no-owner-";
  }
  else if (owner_id) {
    stream << owner_id->name;
  }
  else {
    stream << "-stale-" << chan.owner_session_uid << "-";
  }

  stream << " ";
  stream << chan.source_rna_path;
  stream << "]";
}

void ChannelIdentifier::stream_to(std::ostream &stream, Main *bmain) const
{
  const ID *owner_id = BKE_libblock_find_session_uid(bmain, this->owner_session_uid);
  channel_ident_stream_to(stream, *this, owner_id);
}

void ChannelIdentifier::stream_to(std::ostream &stream, IDNameLib_Map *idmap) const
{
  const ID *owner_id = BKE_main_idmap_lookup_uid(idmap, this->owner_session_uid);
  channel_ident_stream_to(stream, *this, owner_id);
}

void debug_stream_hierarchy(std::ostream &stream,
                            const AnimationChannel &channel,
                            const StringRef indent)
{
  /* Show the channel itself. */
  stream << indent << "\033[90m" << channel.type() << "\033[0m "
         << "\033[97m" << channel.label() << "\033[0m";
  if (channel.type() == AnimationChannelType::DATA) {
    const DataChannel &data = dynamic_cast<const DataChannel &>(channel);
    stream << " (\033[95m" << data.data_type() << "\033[0m)";
  }
  stream << std::endl;

  /* Show source and data type. */
  if (channel.source().has_data()) {
    const PointerRNA source_ptr = channel.source();
    stream << indent << "   Source: " << RNA_struct_ui_name(source_ptr.type);
    stream << std::endl;
  }
  stream << indent << "   Path  : ";
  if (const std::optional<ParsedRNAPathRef> source_rna_path = channel.source_rna_path()) {
    if (source_rna_path->is_empty()) {
      stream << "\033[90m-empty-\033[0m";
    }
    else {
      stream << "\033[38;5;214m\033[97m" << rna_path::to_string(*source_rna_path) << "\033[0m";
    }
  }
  else {
    stream << "\033[90m-none-\033[0m";
  }
  stream << std::endl;

  /* Show the tags. */
  stream << indent << "   Tags  : " << channel.tags() << std::endl;

  /* Recurse into children. */
  if (channel.type() == AnimationChannelType::SUMMARY) {
    const SummaryChannel &summary = dynamic_cast<const SummaryChannel &>(channel);
    std::string child_indent = indent + "  ";
    for (const AnimationChannel *child : summary.children()) {
      debug_stream_hierarchy(stream, *child, child_indent);
    }
  }
}

}  // namespace blender::ed::animfilter
