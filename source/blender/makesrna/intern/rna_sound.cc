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

#include "DNA_sound_types.h"

#include "BKE_sound.hh"

namespace blender {

/* Enumeration for Audio Channels, compatible with eSoundChannels */
static const EnumPropertyItem rna_enum_audio_channels_items[] = {
    {SOUND_CHANNELS_INVALID, "INVALID", ICON_NONE, "Invalid", "Invalid"},
    {SOUND_CHANNELS_MONO, "MONO", ICON_NONE, "Mono", "Mono"},
    {SOUND_CHANNELS_STEREO, "STEREO", ICON_NONE, "Stereo", "Stereo"},
    {SOUND_CHANNELS_STEREO_LFE, "STEREO_LFE", ICON_NONE, "Stereo LFE", "Stereo FX"},
    {SOUND_CHANNELS_SURROUND4, "CHANNELS_4", ICON_NONE, "4 Channels", "4 Channels"},
    {SOUND_CHANNELS_SURROUND5, "CHANNELS_5", ICON_NONE, "5 Channels", "5 Channels"},
    {SOUND_CHANNELS_SURROUND51, "SURROUND_51", ICON_NONE, "5.1 Surround", "5.1 Surround"},
    {SOUND_CHANNELS_SURROUND61, "SURROUND_61", ICON_NONE, "6.1 Surround", "6.1 Surround"},
    {SOUND_CHANNELS_SURROUND71, "SURROUND_71", ICON_NONE, "7.1 Surround", "7.1 Surround"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "BKE_context.hh"
#  include "BKE_library.hh"

#  include "DEG_depsgraph.hh"

#  include "SEQ_sequencer.hh"
#  include "SEQ_utils.hh"

namespace blender {

static void rna_Sound_update(Main * /*bmain*/, Scene *scene, PointerRNA *ptr)
{
  bSound *sound = static_cast<bSound *>(ptr->data);
  seq::media_presence_invalidate_sound(scene, sound);
  DEG_id_tag_update(&sound->id, ID_RECALC_AUDIO);
}

static void rna_Sound_caching_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_Sound_update(bmain, scene, ptr);
  DEG_id_tag_update(&scene->id, ID_RECALC_SEQUENCER_STRIPS);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_sound(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Sound", "ID");
  srna.sdna("bSound")
      .label("Sound")
      .description("Sound data-block referencing an external or packed sound file")
      .icon(ICON_SOUND);

  // rna_def_ipo_common(srna);

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .path_supports_blend_relative()
      .label("File Path")
      .description("Sound sample file used by this Sound data-block")
      .update("rna_Sound_update");

  srna.add_pointer("packed_file").sdna("packedfile").label("Packed File");

  srna.add_bool("use_memory_cache")
      .sdna("flags", SOUND_FLAGS_CACHING)
      .label("Caching")
      .description("The sound file is decoded and loaded into RAM")
      .update("rna_Sound_caching_update");

  srna.add_bool("use_mono")
      .sdna("flags", SOUND_FLAGS_MONO)
      .label("Mono")
      .description(
          "If the file contains multiple audio channels they are rendered to a single one")
      .update("rna_Sound_update");

  srna.add_int("track_index")
      .sdna("stream_index")
      .range(0, 20)
      .label("Track Index")
      .description("For files with several audio tracks, use the track with the given index")
      .update("rna_Sound_update");

  srna.add_int("samplerate")
      .sdna("samplerate")
      .editable(false)
      .label("Sample Rate")
      .description("Sample rate of the audio in Hz");

  srna.add_enum("channels")
      .sdna("audio_channels")
      .items(rna_enum_audio_channels_items)
      .default_value(SOUND_CHANNELS_INVALID)
      .editable(false)
      .label("Audio channels")
      .description("Definition of audio channels");

  RNA_api_sound(srna);
}

void RNA_def_sound(BlenderRNA *brna)
{
  rna_def_sound(brna);
}

}  // namespace blender

#endif
