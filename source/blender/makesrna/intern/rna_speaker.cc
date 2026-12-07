/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <cstdlib>

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "DNA_speaker_types.h"

#include "BLT_translation.hh"

#ifdef RNA_RUNTIME

#  include "MEM_guardedalloc.h"

#  include "BKE_main.hh"

#  include "DEG_depsgraph.hh"

#  include "WM_api.hh"
#  include "WM_types.hh"

namespace blender {

static void rna_Speaker_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  DEG_id_tag_update(ptr->owner_id, ID_RECALC_AUDIO);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_speaker(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Speaker", "ID");
  srna.label("Speaker")
      .description("Speaker data-block for 3D audio speaker objects")
      .icon(ICON_SPEAKER);

  srna.add_bool("muted")
      .sdna("flag", SPK_MUTED)
      .animatable(false)
      .label("Mute")
      .description("Mute the speaker")
      .translation_context(BLT_I18NCONTEXT_ID_SOUND)
      .update("rna_Speaker_update");

  srna.add_pointer("sound")
      .struct_type("Sound")
      .editable()
      .animatable(false)
      .overridable_library()
      .label("Sound")
      .description("Sound data-block used by this speaker");
#  if 0
  rna::FloatPropertyBuilder(prop).funcs(nullptr, "rna_Speaker_sound_set", nullptr);
  rna::PropertyBuilder(prop).update("rna_Speaker_update");
#  endif

  srna.add_float("volume_max", PROP_FACTOR)
      .animatable(false)
      .range(0.0f, 1.0f)
      .label("Maximum Volume")
      .description("Maximum volume, no matter how near the object is")
      .update("rna_Speaker_update");

  srna.add_float("volume_min", PROP_FACTOR)
      .animatable(false)
      .range(0.0f, 1.0f)
      .label("Minimum Volume")
      .description("Minimum volume, no matter how far away the object is")
      .update("rna_Speaker_update");

  srna.add_float("distance_max")
      .animatable(false)
      .range(0.0f, FLT_MAX)
      .label("Maximum Distance")
      .description("Maximum distance for volume calculation, no matter how far away the object is")
      .update("rna_Speaker_update");

  srna.add_float("distance_reference")
      .animatable(false)
      .range(0.0f, FLT_MAX)
      .label("Reference Distance")
      .description("Reference distance at which volume is 100%")
      .update("rna_Speaker_update");

  srna.add_float("attenuation")
      .animatable(false)
      .range(0.0f, FLT_MAX)
      .label("Attenuation")
      .description("How strong the distance affects volume, depending on distance model")
      .update("rna_Speaker_update");

  srna.add_float("cone_angle_outer")
      .animatable(false)
      .range(0.0f, 360.0f)
      .label("Outer Cone Angle")
      .description(
          "Angle of the outer cone, in degrees, outside this cone the volume is "
          "the outer cone volume, between inner and outer cone the volume is interpolated")
      .update("rna_Speaker_update");

  srna.add_float("cone_angle_inner")
      .animatable(false)
      .range(0.0f, 360.0f)
      .label("Inner Cone Angle")
      .description("Angle of the inner cone, in degrees, inside the cone the volume is 100%")
      .update("rna_Speaker_update");

  srna.add_float("cone_volume_outer", PROP_FACTOR)
      .animatable(false)
      .range(0.0f, 1.0f)
      .label("Outer Cone Volume")
      .description("Volume outside the outer cone")
      .update("rna_Speaker_update");

  srna.add_float("volume", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Volume")
      .description("How loud the sound is")
      .translation_context(BLT_I18NCONTEXT_ID_SOUND)
      .update("rna_Speaker_update");

  srna.add_float("pitch")
      .range(0.1f, 10.0f)
      .label("Pitch")
      .description("Playback pitch of the sound")
      .translation_context(BLT_I18NCONTEXT_ID_SOUND)
      .update("rna_Speaker_update");

  /* common */
  rna_def_animdata_common(srna);
}

void RNA_def_speaker(BlenderRNA *brna)
{
  rna_def_speaker(brna);
}

}  // namespace blender

#endif
