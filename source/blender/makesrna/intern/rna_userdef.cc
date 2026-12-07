/* SPDX-FileCopyrightText: 2023 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include <climits>
#include <cstdlib>

#include "DNA_scene_types.h"
#include "DNA_sequence_types.h"
#include "DNA_userdef_types.h"

#include "BLI_math_base_c.hh"
#include "BLI_math_rotation_c.hh"
#include "BLI_string_utf8_symbols.hh"
#ifdef WIN32
#  include "BLI_winstuff.hh"
#endif

#include "BLT_date_string.hh"
#include "BLT_lang.hh"
#include "BLT_translation.hh"

#include "BKE_studiolight.h"

#include "BLF_enums.hh"

#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "GPU_platform.hh"

#include "IMB_imbuf.hh"

#include "rna_internal.hh"

#include "UI_interface_c.hh"

#include "WM_api.hh"
#include "WM_keymap.hh"
#include "WM_types.hh"

namespace blender {

const EnumPropertyItem rna_enum_preference_section_items[] = {
    {USER_SECTION_INTERFACE, "INTERFACE", 0, "Interface", ""},
    {USER_SECTION_VIEWPORT, "VIEWPORT", 0, "Viewport", ""},
    {USER_SECTION_LIGHT, "LIGHTS", 0, "Lights", ""},
    {USER_SECTION_EDITING, "EDITING", 0, "Editing", ""},
    {USER_SECTION_ANIMATION, "ANIMATION", 0, "Animation", ""},
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_EXTENSIONS,
     "EXTENSIONS",
     0,
     "Get Extensions",
     "Browse, install and manage extensions from remote and local repositories"},
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_ADDONS, "ADDONS", 0, "Add-ons", "Manage add-ons installed via Extensions"},
    {USER_SECTION_ASSETS,
     "ASSETS",
     0,
     "Asset Libraries",
     "Manage remote, local, and extension asset libraries"},
    {USER_SECTION_THEME, "THEMES", 0, "Themes", "Edit and save themes installed via Extensions"},
#if 0 /* def WITH_USERDEF_WORKSPACES */
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_WORKSPACE_CONFIG, "WORKSPACE_CONFIG", 0, "Configuration File", ""},
    {USER_SECTION_WORKSPACE_ADDONS, "WORKSPACE_ADDONS", 0, "Add-on Overrides", ""},
    {USER_SECTION_WORKSPACE_KEYMAPS, "WORKSPACE_KEYMAPS", 0, "Keymap Overrides", ""},
#endif
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_INPUT, "INPUT", 0, "Input", ""},
    {USER_SECTION_NAVIGATION, "NAVIGATION", 0, "Navigation", ""},
    {USER_SECTION_KEYMAP, "KEYMAP", 0, "Keymap", ""},
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_SYSTEM, "SYSTEM", 0, "System", ""},
    {USER_SECTION_SAVE_LOAD, "SAVE_LOAD", 0, "Save & Load", ""},
    {USER_SECTION_FILE_PATHS, "FILE_PATHS", 0, "File Paths", ""},
    RNA_ENUM_ITEM_SEPR,
    {USER_SECTION_DEVELOPER_TOOLS, "DEVELOPER_TOOLS", 0, "Developer Tools", ""},
    {USER_SECTION_EXPERIMENTAL, "EXPERIMENTAL", 0, "Experimental", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_date_format_items[] = {
    {int(date_string::DateFormat::Default),
     "DEFAULT",
     0,
     "Default",
     "Default date formatting based on output language"},
    {int(date_string::DateFormat::LE_Slash),
     "LE_SLASH",
     0,
     "dd/mm/yyyy",
     "Date format: dd/mm/yyyy, eg: 27/02/2019"},
    {int(date_string::DateFormat::LE_Dot),
     "LE_DOT",
     0,
     "dd.mm.yyyy",
     "Date format: dd.mm.yyyy, eg: 27.02.2019"},
    {int(date_string::DateFormat::LE_Dash),
     "LE_DASH",
     0,
     "dd-mm-yyyy",
     "Date format: dd-mm-yyyy, eg: 27-02-2019"},
    {int(date_string::DateFormat::ME_Slash),
     "ME_SLASH",
     0,
     "mm/dd/yyyy",
     "Date format: mm/dd/yyyy, eg: 02/27/2019"},
    {int(date_string::DateFormat::BE_Slash),
     "BE_SLASH",
     0,
     "yyyy/mm/dd",
     "Date format: yyyy/mm/dd, eg: 2019/02/27"},
    {int(date_string::DateFormat::BE_Dot),
     "BE_DOT",
     0,
     "yyyy.mm.dd",
     "Date format: yyyy.mm.dd, eg: 2019.02.27"},
    {int(date_string::DateFormat::BE_Dash),
     "BE_DASH",
     0,
     "yyyy-mm-dd",
     "Date format: yyyy-mm-dd, eg: 2019-02-27"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem audio_device_items[] = {
    {0, "None", 0, "None", "No device - there will be no audio output"},
    {0, nullptr, 0, nullptr, nullptr},
};

const EnumPropertyItem rna_enum_navigation_mode_items[] = {
    {VIEW_NAVIGATION_WALK,
     "WALK",
     0,
     "Walk",
     "Interactively walk or free navigate around the scene"},
    {VIEW_NAVIGATION_FLY, "FLY", 0, "Fly", "Use fly dynamics to navigate the scene"},
    {0, nullptr, 0, nullptr, nullptr},
};

#if defined(WITH_INTERNATIONAL) || !defined(RNA_RUNTIME)
static const EnumPropertyItem rna_enum_language_default_items[] = {
    {0,
     "DEFAULT",
     0,
     "Automatic (Automatic)",
     "Automatically choose the system-defined language if available, or fall-back to English "
     "(US)"},
    {0, nullptr, 0, nullptr, nullptr},
};
#endif

static const EnumPropertyItem rna_enum_studio_light_type_items[] = {
    {STUDIOLIGHT_TYPE_STUDIO, "STUDIO", 0, "Studio", ""},
    {STUDIOLIGHT_TYPE_WORLD, "WORLD", 0, "World", ""},
    {STUDIOLIGHT_TYPE_MATCAP, "MATCAP", 0, "MatCap", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_userdef_viewport_aa_items[] = {
    {SCE_DISPLAY_AA_OFF,
     "OFF",
     0,
     "No Anti-Aliasing",
     "Scene will be rendering without any anti-aliasing"},
    {SCE_DISPLAY_AA_FXAA,
     "FXAA",
     0,
     "Single Pass Anti-Aliasing",
     "Scene will be rendered using a single pass anti-aliasing method (FXAA)"},
    {SCE_DISPLAY_AA_SAMPLES_5,
     "5",
     0,
     "5 Samples",
     "Scene will be rendered using 5 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_8,
     "8",
     0,
     "8 Samples",
     "Scene will be rendered using 8 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_11,
     "11",
     0,
     "11 Samples",
     "Scene will be rendered using 11 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_16,
     "16",
     0,
     "16 Samples",
     "Scene will be rendered using 16 anti-aliasing samples"},
    {SCE_DISPLAY_AA_SAMPLES_32,
     "32",
     0,
     "32 Samples",
     "Scene will be rendered using 32 anti-aliasing samples"},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_key_insert_channels[] = {
    {USER_ANIM_KEY_CHANNEL_LOCATION, "LOCATION", 0, "Location", ""},
    {USER_ANIM_KEY_CHANNEL_ROTATION, "ROTATION", 0, "Rotation", ""},
    {USER_ANIM_KEY_CHANNEL_SCALE, "SCALE", 0, "Scale", ""},
    {USER_ANIM_KEY_CHANNEL_ROTATION_MODE, "ROTATE_MODE", 0, "Rotation Mode", ""},
    {USER_ANIM_KEY_CHANNEL_CUSTOM_PROPERTIES, "CUSTOM_PROPS", 0, "Custom Properties", ""},
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_preference_gpu_backend_items[] = {
    {GPU_BACKEND_OPENGL, "OPENGL", 0, "OpenGL", "Use OpenGL backend"},
    {GPU_BACKEND_METAL, "METAL", 0, "Metal", "Use Metal backend"},
    {GPU_BACKEND_VULKAN, "VULKAN", 0, "Vulkan", "Use Vulkan backend"},
    {0, nullptr, 0, nullptr, nullptr},
};
static const EnumPropertyItem rna_enum_preference_video_decoding_device_items[] = {
    {USER_VIDEO_DECODING_DEVICE_AUTOMATIC,
     "AUTOMATIC",
     0,
     "Automatic",
     "Use the first device that supports the video"},
    {USER_VIDEO_DECODING_DEVICE_VIDEOTOOLBOX, "VIDEOTOOLBOX", 0, "VideoToolbox", ""},
    {USER_VIDEO_DECODING_DEVICE_D3D11VA, "D3D11VA", 0, "Direct3D 11", ""},
    {USER_VIDEO_DECODING_DEVICE_CUDA, "CUDA", 0, "CUDA", ""},
    {USER_VIDEO_DECODING_DEVICE_VULKAN, "VULKAN", 0, "Vulkan", ""},
    {0, nullptr, 0, nullptr, nullptr},
};
static const EnumPropertyItem rna_enum_preference_gpu_preferred_device_items[] = {
    {0, "AUTO", 0, "Auto", "Auto detect best GPU for running Blender"},
    RNA_ENUM_ITEM_SEPR,
    {0, nullptr, 0, nullptr, nullptr},
};

static const EnumPropertyItem rna_enum_preferences_extension_repo_source_type_items[] = {
    {USER_EXTENSION_REPO_SOURCE_USER,
     "USER",
     0,
     "User",
     "Repository managed by the user, stored in user directories"},
    {USER_EXTENSION_REPO_SOURCE_SYSTEM,
     "SYSTEM",
     0,
     "System",
     "Read-only repository provided by the system"},
    {0, nullptr, 0, nullptr, nullptr},
};

}  // namespace blender

#ifdef RNA_RUNTIME

#  include "AS_remote_library.hh"

#  include "BLI_listbase.hh"
#  include "BLI_math_vector_c.hh"
#  include "BLI_memory_cache.hh"
#  include "BLI_rand_c.hh"
#  include "BLI_string.hh"
#  include "BLI_string_utf8.hh"
#  include "BLI_string_utils.hh"

#  include "DNA_object_types.h"
#  include "DNA_screen_types.h"

#  include "BKE_addon.h"
#  include "BKE_appdir.hh"
#  include "BKE_blender.hh"
#  include "BKE_blender_project.hh"
#  include "BKE_blender_version.h"
#  include "BKE_callbacks.hh"
#  include "BKE_global.hh"
#  include "BKE_idprop.hh"
#  include "BKE_image.hh"
#  include "BKE_image_gpu.hh"
#  include "BKE_main.hh"
#  include "BKE_mesh_runtime.hh"
#  include "BKE_object.hh"
#  include "BKE_object_types.hh"
#  include "BKE_paint.hh"
#  include "BKE_preferences.h"
#  include "BKE_scene.hh"
#  include "BKE_screen.hh"
#  include "BKE_sound.hh"

#  include "DEG_depsgraph.hh"

#  include "GPU_capabilities.hh"
#  include "GPU_select.hh"
#  include "GPU_texture.hh"

#  include "BLF_api.hh"

#  include "BLI_path_utils.hh"

#  include "MEM_CacheLimiterC-Api.h"
#  include "MEM_guardedalloc.h"

#  include "ED_asset_library.hh"
#  include "ED_asset_list.hh"
#  include "ED_screen.hh"
#  include "ED_userpref.hh"

#  include "UI_interface.hh"

#  include "AS_asset_library.hh"

namespace blender {

static void rna_userdef_version_get(PointerRNA *ptr, int *value)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  value[0] = userdef->versionfile / 100;
  value[1] = userdef->versionfile % 100;
  value[2] = userdef->subversionfile;
}

/** Mark the preferences as being changed so they are saved on exit. */
#  define USERDEF_TAG_DIRTY rna_userdef_is_dirty_update_impl()

void rna_userdef_is_dirty_update_impl()
{
  /* We can't use 'ptr->data' because this update function
   * is used for themes and other nested data. */
  if (U.runtime.is_dirty == false) {
    U.runtime.is_dirty = true;
    WM_main_add_notifier(NC_WINDOW, nullptr);
  }
}

void rna_userdef_is_dirty_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  /* WARNING: never use 'ptr' unless its type is checked. */
  rna_userdef_is_dirty_update_impl();
}

/** Take care not to use this if we expect 'is_dirty' to be tagged. */
static void rna_userdef_ui_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

static void rna_userdef_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_WINDOW, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_update_compact_tabs(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_userdef_update(bmain, scene, ptr);
  auto *wm = bmain->wm.first();
  if (!wm) {
    return;
  }
  for (wmWindow &win : wm->windows) {
    /* Notify regions so they can update its category tab width when showing only tabs. */
    WM_event_add_notifier_ex(wm, &win, NC_SCREEN | NA_EDITED, nullptr);
  }
}

static void rna_userdef_theme_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  /* Recreate gizmos when changing themes. */
  WM_reinit_gizmomap_all(bmain);

  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_gizmo_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  WM_reinit_gizmomap_all(bmain);

  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_theme_update_icons(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_userdef_theme_update(bmain, scene, ptr);
}

/* also used by buffer swap switching */
static void rna_userdef_gpu_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  /* font's are stored at each DPI level, without this we can easy load 100's of fonts */
  BLF_cache_clear();

  WM_main_add_notifier(NC_WINDOW, nullptr);             /* full redraw */
  WM_main_add_notifier(NC_SCREEN | NA_EDITED, nullptr); /* refresh region sizes */
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_gpu_and_text_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_userdef_gpu_update(bmain, scene, ptr);
  WM_main_add_notifier(NC_UI | ND_UI_FONT, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_screen_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_WINDOW, nullptr);
  WM_main_add_notifier(NC_SCREEN | NA_EDITED, nullptr); /* refresh region sizes */
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_screen_update_header_default(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  if (U.uiflag & USER_HEADER_FROM_PREF) {
    for (bScreen *screen = bmain->screens.first(); screen;
         screen = static_cast<bScreen *>(screen->id.next))
    {
      BKE_screen_header_alignment_reset(screen);
    }
    rna_userdef_screen_update(bmain, scene, ptr);
  }
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_font_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  BLF_cache_clear();
  ui::reinit_font();
  ui::update_text_styles();
}

static void rna_userdef_language_update(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  BLT_lang_set(nullptr);

  if (!bke::preferences::exists()) {
    /* If changing language without current userprefs, enable all usage options. */
    U.transopts |= (USER_TR_IFACE | USER_TR_TOOLTIPS | USER_TR_REPORTS | USER_TR_NEWDATANAME);
  }

  BKE_callback_exec_null(bmain, BKE_CB_EVT_TRANSLATION_UPDATE_POST);
  WM_main_add_notifier(NC_UI | ND_UI_LANG, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_translation_update(Main *bmain, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  BKE_callback_exec_null(bmain, BKE_CB_EVT_TRANSLATION_UPDATE_POST);
  WM_main_add_notifier(NC_WINDOW, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_asset_library_name_set(PointerRNA *ptr, const char *value)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  BKE_preferences_asset_library_name_set(&U, library, value);
}

static StructRNA *rna_UserAssetLibrary_refine(PointerRNA *ptr)
{
  const bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  return (library->flag & ASSET_LIBRARY_PROJECT_DEFINED) ? RNA_ProjectAssetLibrary :
                                                           RNA_PreferencesAssetLibrary;
}

static void rna_userdef_asset_library_path_set(PointerRNA *ptr, const char *value)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  BKE_preferences_asset_library_path_set(library, value);
}

int rna_userdef_asset_library_path_editable(const PointerRNA *ptr, const char **r_info)
{
  bUserAssetLibrary *library = (bUserAssetLibrary *)ptr->data;
  if ((library->flag & ASSET_LIBRARY_USE_REMOTE_URL) != 0) {
    *r_info = N_("The download cache directory of remote asset libraries cannot be changed");
    return PropertyFlag(0);
  }

  return PROP_EDITABLE;
}

static void rna_userdef_asset_libraries_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  if (RNA_struct_is_a(ptr->type, RNA_ProjectAssetLibrary)) {
    bke::BlenderProject *project = BKE_blender_project_get(bmain);
    bke::with_blender_project_write_lock([&] { project->is_dirty = true; });
    WM_main_add_notifier(NC_WINDOW, nullptr);
    return;
  }
  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_asset_libraries_refresh(bContext *C, PointerRNA *ptr)
{
  ed::asset::list::clear_all_library(C);

  /* Trigger refresh for the Asset Browser. */
  WM_event_add_notifier(C, NC_SPACE | ND_SPACE_ASSET_PARAMS, nullptr);

  if (RNA_struct_is_a(ptr->type, RNA_ProjectAssetLibrary)) {
    Main *bmain = CTX_data_main(C);
    bke::BlenderProject *project = BKE_blender_project_get(bmain);
    bke::with_blender_project_write_lock([&] { project->is_dirty = true; });
    WM_main_add_notifier(NC_WINDOW, nullptr);
    return;
  }
  rna_userdef_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

static void rna_userdef_asset_library_remote_url_set(PointerRNA *ptr, const char *value)
{
  bUserAssetLibrary *library = (bUserAssetLibrary *)ptr->data;
  BKE_preferences_remote_asset_library_url_set(library, value);
}

static void rna_userdef_asset_library_remote_url_update(bContext *C, PointerRNA *ptr)
{
  bUserAssetLibrary *library = (bUserAssetLibrary *)ptr->data;
  AssetLibraryReference library_ref = blender::ed::asset::user_library_to_library_ref(*library);
  /* Make sure all visible instances of this asset library will be refreshed. */
  blender::ed::asset::list::clear(&library_ref, C);
  blender::asset_system::remote_library_request_download(*library);
  rna_userdef_asset_libraries_refresh(C, ptr);
}

static void rna_userdef_asset_library_uuid_get(PointerRNA *ptr, char *value)
{
  const bUserAssetLibrary *library = (bUserAssetLibrary *)ptr->data;
  if (!library->invalid_uuid) {
    BLI_uuid_format(value, library->uuid);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_userdef_asset_library_uuid_length(PointerRNA *ptr)
{
  const bUserAssetLibrary *library = (bUserAssetLibrary *)ptr->data;
  /* UUID_STRING_SIZE - 1 as we exclude the null terminator. */
  return (!library->invalid_uuid) ? UUID_STRING_SIZE - 1 : 0;
}

static void rna_userdef_asset_libraries_use_online_essentials_update(bContext *C, PointerRNA *ptr)
{
  const AssetLibraryReference essentials = asset_system::essentials_library_reference();
  ed::asset::list::clear(&essentials, C);
  rna_userdef_update(CTX_data_main(C), CTX_data_scene(C), ptr);
}

static void rna_userdef_asset_library_auth_token_get(PointerRNA *ptr, char *value)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  if (library->auth_token) {
    strcpy(value, library->auth_token);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_userdef_asset_library_auth_token_length(PointerRNA *ptr)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  return (library->auth_token) ? strlen(library->auth_token) : 0;
}

static void rna_userdef_asset_library_auth_token_set(PointerRNA *ptr, const char *value)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);

  if (library->auth_token) {
    /* Replace the existing token with random characters to avoid leaving it in memory. */
    RNG *rng = BLI_rng_new_srandom(uint(intptr_t(library->auth_token)));
    BLI_rng_get_char_n(rng, library->auth_token, strlen(library->auth_token));
    BLI_rng_free(rng);
    /* Now we can more comfortably delete the token. */
    MEM_delete(library->auth_token);
    library->auth_token = nullptr;
  }

  if (value[0]) {
    BKE_preferences_remote_asset_library_auth_token_set(library, value);
  }
}

static void rna_userdef_asset_library_use_auth_token_update(bContext * /*C*/, PointerRNA *ptr)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  const bool use_auth_token = (library->flag & ASSET_LIBRARY_USE_AUTH_TOKEN) != 0;

  if (!use_auth_token && library->auth_token) {
    /* Make sure the token is wiped if we are not using it. */
    rna_userdef_asset_library_auth_token_set(ptr, "");
  }
}

/**
 * Use sparingly as a sync may be time consuming.
 * Any change that may cause loading remote data to change behavior
 * (such as the URL or access token) must use this update function.
 */
static void rna_userdef_extension_sync_update(Main *bmain, Scene * /*scene*/, PointerRNA *ptr)
{
  BKE_callback_exec(bmain, &ptr, 1, BKE_CB_EVT_EXTENSION_REPOS_SYNC);
  WM_main_add_notifier(NC_WINDOW, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_extension_repo_name_set(PointerRNA *ptr, const char *value)
{
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_preferences_extension_repo_name_set(&U, repo, value);
}

static void rna_userdef_extension_repo_module_set(PointerRNA *ptr, const char *value)
{
  Main *bmain = G.main;
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);
  BKE_preferences_extension_repo_module_set(&U, repo, value);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
}

static void rna_userdef_extension_repo_custom_directory_set(PointerRNA *ptr, const char *value)
{
  Main *bmain = G.main;
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);
  BKE_preferences_extension_repo_custom_dirpath_set(repo, value);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
}

static void rna_userdef_extension_repo_directory_get(PointerRNA *ptr, char *value)
{
  const bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_preferences_extension_repo_dirpath_get(repo, MutableCStr(value, FILE_MAX));
}

static int rna_userdef_extension_repo_directory_length(PointerRNA *ptr)
{
  const bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  char dirpath[FILE_MAX];
  return BKE_preferences_extension_repo_dirpath_get(repo, dirpath);
}

static void rna_userdef_extension_repo_access_token_get(PointerRNA *ptr, char *value)
{
  const bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  if (repo->access_token) {
    strcpy(value, repo->access_token);
  }
  else {
    value[0] = '\0';
  }
}

static int rna_userdef_extension_repo_access_token_length(PointerRNA *ptr)
{
  const bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  return (repo->access_token) ? strlen(repo->access_token) : 0;
}

static void rna_userdef_extension_repo_access_token_set(PointerRNA *ptr, const char *value)
{
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  if (repo->access_token) {
    MEM_delete(repo->access_token);
  }
  repo->access_token = value[0] ? BLI_strdup(value) : nullptr;
}

static void rna_userdef_extension_repo_generic_flag_set_impl(PointerRNA *ptr,
                                                             const bool value,
                                                             const eUserExtensionRepo_Flag flag)
{
  Main *bmain = G.main;
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);
  SET_FLAG_FROM_TEST(repo->flag, value, flag);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
}

static void rna_userdef_extension_repo_enabled_set(PointerRNA *ptr, bool value)
{
  rna_userdef_extension_repo_generic_flag_set_impl(ptr, !value, USER_EXTENSION_REPO_FLAG_DISABLED);
}

static void rna_userdef_extension_repo_use_custom_directory_set(PointerRNA *ptr, bool value)
{
  rna_userdef_extension_repo_generic_flag_set_impl(
      ptr, value, USER_EXTENSION_REPO_FLAG_USE_CUSTOM_DIRECTORY);
}

static void rna_userdef_extension_repo_use_remote_url_set(PointerRNA *ptr, bool value)
{
  rna_userdef_extension_repo_generic_flag_set_impl(
      ptr, value, USER_EXTENSION_REPO_FLAG_USE_REMOTE_URL);
}

static void rna_userdef_extension_repo_source_set(PointerRNA *ptr, int value)
{
  Main *bmain = G.main;
  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);
  repo->source = eUserExtensionRepo_Source(value);
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
}

static void rna_userdef_script_autoexec_update(Main * /*bmain*/,
                                               Scene * /*scene*/,
                                               PointerRNA *ptr)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  /* The command line takes precedence over the preference. */
  if (!G.autoexec_override.has_value()) {
    if (userdef->flag & USER_SCRIPT_AUTOEXEC_DISABLE) {
      G.f &= ~G_FLAG_SCRIPT_AUTOEXEC;
    }
    else {
      G.f |= G_FLAG_SCRIPT_AUTOEXEC;
    }
  }

  USERDEF_TAG_DIRTY;
}

static void rna_userdef_use_online_access_set(PointerRNA *ptr, bool value)
{
  /* A `set` function is needed to clear the override flags. */
  UserDef *userdef = static_cast<UserDef *>(ptr->data);

  if ((G.f & G_FLAG_INTERNET_ALLOW) == 0) {
    if (G.f & G_FLAG_INTERNET_OVERRIDE_PREF_OFFLINE) {
      /* The `editable` check should account for this, assert since this is security related. */
      BLI_assert_unreachable();
      return;
    }
  }

  const eUserPref_Flag old_flag = userdef->flag;

  if (value) {
    userdef->flag |= USER_INTERNET_ALLOW;
    G.f |= G_FLAG_INTERNET_ALLOW;
  }
  else {
    userdef->flag &= ~USER_INTERNET_ALLOW;
    G.f &= ~G_FLAG_INTERNET_ALLOW;
  }

  if (old_flag != userdef->flag) {
    /* Also clear the "User pressed 'Continue Offline' once"-flag when toggling internet access.
     * Otherwise users are forever stuck with the 'Continue Offline' choice. */
    userdef->extension_flag &= ~USER_EXTENSION_FLAG_ONLINE_ACCESS_HANDLED;
  }

  /* Once the user edits this option (even to set it to the value it was)
   * it's no longer considered overridden. */
  G.f &= ~G_FLAG_INTERNET_OVERRIDE_PREF_ANY;
}

static int rna_userdef_use_online_access_editable(const PointerRNA * /*ptr*/, const char **r_info)
{
  if ((G.f & G_FLAG_INTERNET_ALLOW) == 0) {
    /* Return 0 when blender was invoked with `--offline-mode` "forced". */
    if (G.f & G_FLAG_INTERNET_OVERRIDE_PREF_OFFLINE) {
      *r_info = N_("Launched with \"--offline-mode\", cannot be changed");
      return 0;
    }
  }
  return PROP_EDITABLE;
}

static void rna_userdef_script_directory_name_set(PointerRNA *ptr, const char *value)
{
  bUserScriptDirectory *script_dir = static_cast<bUserScriptDirectory *>(ptr->data);
  bool value_invalid = false;

  if (!value[0]) {
    value_invalid = true;
  }
  if (STREQ(value, "DEFAULT")) {
    value_invalid = true;
  }

  if (value_invalid) {
    value = DATA_("Untitled");
  }

  STRNCPY_UTF8(script_dir->name, value);
  BLI_uniquename(&U.script_directories,
                 script_dir,
                 value,
                 '.',
                 offsetof(bUserScriptDirectory, name),
                 sizeof(script_dir->name));
}

static bUserScriptDirectory *rna_userdef_script_directory_new()
{
  bUserScriptDirectory *script_dir = MEM_new<bUserScriptDirectory>(__func__);
  BLI_addtail(&U.script_directories, script_dir);
  USERDEF_TAG_DIRTY;
  return script_dir;
}

static void rna_userdef_script_directory_remove(ReportList *reports, PointerRNA *ptr)
{
  bUserScriptDirectory *script_dir = static_cast<bUserScriptDirectory *>(ptr->data);
  if (BLI_findindex(&U.script_directories, script_dir) == -1) {
    BKE_report(reports, RPT_ERROR, "Script directory not found");
    return;
  }

  BLI_freelinkN(&U.script_directories, script_dir);
  ptr->invalidate();
  USERDEF_TAG_DIRTY;
}

static bUserAssetLibrary *rna_userdef_asset_library_new(const bContext *C,
                                                        ReportList *reports,
                                                        const char *name,
                                                        const char *directory,
                                                        const char *remote_url,
                                                        const char *extension_id)
{
  const bool is_remote = remote_url && remote_url[0];
  const bool is_extension = extension_id && extension_id[0];
  if (is_extension && !is_remote) {
    BKE_report(reports, RPT_ERROR, "Extension defined asset libraries require a remote URL");
    return nullptr;
  }
  bUserAssetLibrary *new_library;
  if (is_extension) {
    /* NOTE: don't use #ED_userpref_asset_library_new which activates the library in the UI
     * and requests a download, the extension system manages these libraries. */
    new_library = BKE_preferences_remote_asset_library_add(
        &U, name ? name : "", remote_url, nullptr);
    STRNCPY(new_library->extension_id, extension_id);
    WM_main_add_notifier(NC_WINDOW | ND_SPACE_ASSET_PARAMS, nullptr);
    ed::asset::list::clear_all_library(C);
  }
  else {
    new_library = ED_userpref_asset_library_new(
        C,
        name ? name : "",
        is_remote ? remote_url : (directory ? directory : ""),
        is_remote ? bUserAssetLibraryAddType::Remote : bUserAssetLibraryAddType::Local,
        false,
        {},
        {});
  }

  USERDEF_TAG_DIRTY;
  return new_library;
}

static PointerRNA rna_AssetLibraryCollection_active_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(
      *ptr, RNA_UserAssetLibrary, ED_userpref_asset_library_active_get());
}

static void rna_AssetLibraryCollection_active_set(PointerRNA * /*ptr*/,
                                                  PointerRNA value,
                                                  ReportList * /*reports*/)
{
  if (const bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(value.data)) {
    ED_userpref_asset_library_active_set(*library);
  }
}

static bool rna_userdef_asset_library_is_available(bUserAssetLibrary *library)
{
  return BKE_preferences_asset_library_is_available(&U, library);
}

static void rna_userdef_asset_library_remove(bContext *C, ReportList *reports, PointerRNA *ptr)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);

  if (BLI_findindex(&U.asset_libraries, library) == -1) {
    BKE_report(reports, RPT_ERROR, "Asset Library not found");
    return;
  }

  ED_userpref_asset_library_remove(C, library);

  ptr->invalidate();
  USERDEF_TAG_DIRTY;
}

static bUserExtensionRepo *rna_userdef_extension_repo_new(const char *name,
                                                          const char *module,
                                                          const char *custom_directory,
                                                          const char *remote_url,
                                                          const int source)
{
  Main *bmain = G.main;
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);

  bUserExtensionRepo *repo = BKE_preferences_extension_repo_add(
      &U, name ? name : "", module ? module : "", custom_directory ? custom_directory : "");

  if (remote_url) {
    STRNCPY(repo->remote_url, remote_url);
  }

  if (repo->remote_url[0]) {
    repo->flag |= USER_EXTENSION_REPO_FLAG_USE_REMOTE_URL;
  }
  if (repo->custom_dirpath[0]) {
    repo->flag |= USER_EXTENSION_REPO_FLAG_USE_CUSTOM_DIRECTORY;
  }

  repo->source = eUserExtensionRepo_Source(source);

  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
  USERDEF_TAG_DIRTY;
  return repo;
}

static void rna_userdef_extension_repo_remove(ReportList *reports, PointerRNA *ptr)
{
  Main *bmain = G.main;
  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_PRE);

  bUserExtensionRepo *repo = static_cast<bUserExtensionRepo *>(ptr->data);
  if (BLI_findindex(&U.extension_repos, repo) == -1) {
    BKE_report(reports, RPT_ERROR, "Extension repository not found");
    return;
  }
  BKE_preferences_extension_repo_remove(&U, repo);
  ptr->invalidate();

  BKE_callback_exec_null(bmain, BKE_CB_EVT_EXTENSION_REPOS_UPDATE_POST);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_load_ui_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  if (userdef->flag & USER_FILENOUI) {
    G.fileflags |= G_FILE_NO_UI;
  }
  else {
    G.fileflags &= ~G_FILE_NO_UI;
  }

  USERDEF_TAG_DIRTY;
}

static void rna_userdef_window_csd_params_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
#  ifdef WITH_GHOST_CSD
  WM_window_csd_params_update();
#  endif
  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_anisotropic_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  /* The anisotropic filtering level is set on textures when they are created. */
  BKE_image_free_all_gpu_texture_caches(bmain);
  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_gl_texture_limit_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  BKE_image_free_all_gpu_texture_caches(bmain);
  rna_userdef_update(bmain, scene, ptr);
}

static void rna_userdef_undo_steps_set(PointerRNA *ptr, int value)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);

  /* Do not allow 1 undo steps, useless and breaks undo/redo process (see #42531). */
  userdef->undosteps = (value == 1) ? 2 : value;
}

static int rna_userdef_autokeymode_get(PointerRNA *ptr)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  short retval = userdef->autokey_mode;

  if (!(userdef->autokey_mode & AUTOKEY_ON)) {
    retval |= AUTOKEY_ON;
  }

  return retval;
}

static void rna_userdef_autokeymode_set(PointerRNA *ptr, int value)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);

  if (value == AUTOKEY_MODE_NORMAL) {
    userdef->autokey_mode |= eAutokey_Mode(AUTOKEY_MODE_NORMAL - AUTOKEY_ON);
    userdef->autokey_mode &= ~eAutokey_Mode(AUTOKEY_MODE_EDITKEYS - AUTOKEY_ON);
  }
  else if (value == AUTOKEY_MODE_EDITKEYS) {
    userdef->autokey_mode |= eAutokey_Mode(AUTOKEY_MODE_EDITKEYS - AUTOKEY_ON);
    userdef->autokey_mode &= ~eAutokey_Mode(AUTOKEY_MODE_NORMAL - AUTOKEY_ON);
  }
}

static void rna_userdef_anim_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_main_add_notifier(NC_SPACE | ND_SPACE_GRAPH, nullptr);
  WM_main_add_notifier(NC_SPACE | ND_SPACE_DOPESHEET, nullptr);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_input_devices(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  WM_init_input_devices();
  USERDEF_TAG_DIRTY;
}

#  ifdef WITH_INPUT_NDOF
static void rna_userdef_ndof_deadzone_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  WM_ndof_deadzone_set(userdef->ndof_deadzone);
  USERDEF_TAG_DIRTY;
}
#  endif

static void rna_userdef_keyconfig_reload_update(bContext *C, PointerRNA * /*ptr*/)
{
  WM_keyconfig_reload(C);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_timecode_style_set(PointerRNA *ptr, int value)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  int required_size = userdef->v2d_min_gridsize;

  /* Set the time-code style. */
  userdef->timecode_style = eTimecodeStyles(value);

  /* Adjust the v2d grid-size if needed so that time-codes don't overlap
   * NOTE: most of these have been hand-picked to avoid overlaps while still keeping
   * things from getting too blown out. */
  switch (value) {
    case USER_TIMECODE_MINIMAL:
    case USER_TIMECODE_SECONDS_ONLY:
      /* 35 is great most of the time, but not that great for full-blown */
      required_size = 35;
      break;
    case USER_TIMECODE_SMPTE_MSF:
      required_size = 50;
      break;
    case USER_TIMECODE_SMPTE_FULL:
      /* the granddaddy! */
      required_size = 65;
      break;
    case USER_TIMECODE_MILLISECONDS:
      required_size = 45;
      break;
  }

  if (U.v2d_min_gridsize < required_size) {
    U.v2d_min_gridsize = required_size;
  }
}

static int rna_UserDef_mouse_emulate_3_button_modifier_get(PointerRNA *ptr)
{
#  if !defined(WIN32)
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  return userdef->mouse_emulate_3_button_modifier;
#  else
  UNUSED_VARS(ptr);
  return USER_EMU_MMB_MOD_ALT;
#  endif
}

static const EnumPropertyItem *rna_UseDef_active_section_itemf(bContext * /*C*/,
                                                               PointerRNA *ptr,
                                                               PropertyRNA * /*prop*/,
                                                               bool *r_free)
{
  UserDef *userdef = static_cast<UserDef *>(ptr->data);
  return BKE_preferences_active_section_itemf(userdef, r_free);
}

static PointerRNA rna_UserDef_view_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesView, ptr->data);
}

static PointerRNA rna_UserDef_edit_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesEdit, ptr->data);
}

static PointerRNA rna_UserDef_input_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesInput, ptr->data);
}

static PointerRNA rna_UserDef_keymap_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesKeymap, ptr->data);
}

static PointerRNA rna_UserDef_filepaths_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesFilePaths, ptr->data);
}

static PointerRNA rna_UserDef_asset_libraries_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesAssetLibraries, ptr->data);
}

static PointerRNA rna_UserDef_extensions_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesExtensions, ptr->data);
}

static PointerRNA rna_UserDef_system_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesSystem, ptr->data);
}

static PointerRNA rna_UserDef_apps_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_PreferencesApps, ptr->data);
}

/* Reevaluate objects with a subsurf modifier as the last in their modifiers stacks. */
static void rna_UserDef_subdivision_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob;

  for (ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    if (BKE_object_get_last_subsurf_modifier(ob) != nullptr) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }
  }

  rna_userdef_update(bmain, scene, ptr);
}

static void rna_UserDef_audio_update(bContext *C, PointerRNA * /*ptr*/)
{
  ED_reset_audio_device(C);
  USERDEF_TAG_DIRTY;
}

static void rna_Userdef_memcache_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  const int64_t new_limit = int64_t(U.memcachelimit) * 1024 * 1024;
  MEM_CacheLimiter_set_maximum(new_limit);
  memory_cache::set_approximate_size_limit(new_limit);
  IMB_pixel_pool_set_limit(size_t(new_limit / 6));
  USERDEF_TAG_DIRTY;
}

static void rna_UserDef_weight_color_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  Object *ob;

  for (ob = bmain->objects.first(); ob; ob = static_cast<Object *>(ob->id.next)) {
    if (ob->mode & OB_MODE_WEIGHT_PAINT) {
      DEG_id_tag_update(&ob->id, ID_RECALC_GEOMETRY);
    }
  }

  rna_userdef_update(bmain, scene, ptr);
}

static void rna_UserDef_viewport_lights_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  /* If all lights are off gpu_draw resets them all, see: #27627,
   * so disallow them all to be disabled. */
  if (U.light_param[0].flag == 0 && U.light_param[1].flag == 0 && U.light_param[2].flag == 0 &&
      U.light_param[3].flag == 0)
  {
    SolidLight *light = static_cast<SolidLight *>(ptr->data);
    light->flag |= 1;
  }

  WM_main_add_notifier(NC_SPACE | ND_SPACE_VIEW3D | NS_VIEW3D_GPU, nullptr);
  rna_userdef_update(bmain, scene, ptr);
}

static bool rna_userdef_is_microsoft_store_install_get(PointerRNA * /*ptr*/)
{
#  ifdef WIN32
  return BLI_windows_is_store_install();
#  endif
  return false;
}

static void rna_userdef_autosave_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  wmWindowManager *wm = bmain->wm.first();

  if (wm) {
    WM_file_autosave_init(wm);
  }
  rna_userdef_update(bmain, scene, ptr);
}

#  define RNA_USERDEF_EXPERIMENTAL_BOOLEAN_GET(member) \
    static bool rna_userdef_experimental_##member##_get(PointerRNA *ptr) \
    { \
      UserDef *userdef = POINTER_OFFSET(ptr->data, -offsetof(UserDef, experimental)); \
      return USER_EXPERIMENTAL_TEST(userdef, member); \
    }

static bAddon *rna_userdef_addon_new()
{
  ListBaseT<bAddon> *addons_list = &U.addons;
  bAddon *addon = BKE_addon_new();
  BLI_addtail(addons_list, addon);
  USERDEF_TAG_DIRTY;
  return addon;
}

static void rna_userdef_addon_remove(ReportList *reports, PointerRNA *addon_ptr)
{
  ListBaseT<bAddon> *addons_list = &U.addons;
  bAddon *addon = static_cast<bAddon *>(addon_ptr->data);
  if (BLI_findindex(addons_list, addon) == -1) {
    BKE_report(reports, RPT_ERROR, "Add-on is no longer valid");
    return;
  }
  BLI_remlink(addons_list, addon);
  BKE_addon_free(addon);
  addon_ptr->invalidate();
  USERDEF_TAG_DIRTY;
}

static bPathCompare *rna_userdef_pathcompare_new()
{
  bPathCompare *path_cmp = MEM_new<bPathCompare>("bPathCompare");
  BLI_addtail(&U.autoexec_paths, path_cmp);
  USERDEF_TAG_DIRTY;
  return path_cmp;
}

static void rna_userdef_pathcompare_remove(ReportList *reports, PointerRNA *path_cmp_ptr)
{
  bPathCompare *path_cmp = static_cast<bPathCompare *>(path_cmp_ptr->data);
  if (BLI_findindex(&U.autoexec_paths, path_cmp) == -1) {
    BKE_report(reports, RPT_ERROR, "Excluded path is no longer valid");
    return;
  }

  BLI_freelinkN(&U.autoexec_paths, path_cmp);
  path_cmp_ptr->invalidate();
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_temp_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  BKE_tempdir_init(U.tempdir);
  USERDEF_TAG_DIRTY;
}

static void rna_userdef_text_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  BLF_cache_clear();
  ui::reinit_font();
  WM_main_add_notifier(NC_WINDOW, nullptr);
  WM_main_add_notifier(NC_UI | ND_UI_FONT, nullptr);
  USERDEF_TAG_DIRTY;
}

static PointerRNA rna_Theme_space_generic_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_ThemeSpaceGeneric, ptr->data);
}

static PointerRNA rna_Theme_gradient_colors_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_ThemeGradientColors, ptr->data);
}

static PointerRNA rna_Theme_space_gradient_get(PointerRNA *ptr)
{
  return RNA_pointer_create_with_parent(*ptr, RNA_ThemeSpaceGradient, ptr->data);
}

static const EnumPropertyItem *rna_userdef_audio_device_itemf(bContext * /*C*/,
                                                              PointerRNA * /*ptr*/,
                                                              PropertyRNA * /*prop*/,
                                                              bool *r_free)
{
  int index = 0;
  int totitem = 0;
  EnumPropertyItem *item = nullptr;

  int i;

  char **names = BKE_sound_get_device_names();

  for (i = 0; names[i]; i++) {
    EnumPropertyItem new_item = {i, names[i], 0, names[i], names[i]};
    RNA_enum_item_add(&item, &totitem, &new_item);
  }

#  if !defined(NDEBUG) || !defined(WITH_AUDASPACE)
  if (i == 0) {
    EnumPropertyItem new_item = {i, "SOUND_NONE", 0, "No Sound", ""};
    RNA_enum_item_add(&item, &totitem, &new_item);
  }
#  endif

  /* may be unused */
  UNUSED_VARS(index, audio_device_items);

  RNA_enum_item_end(&item, &totitem);
  *r_free = true;

  return item;
}

#  ifdef WITH_INTERNATIONAL
static const EnumPropertyItem *rna_lang_enum_properties_itemf(bContext * /*C*/,
                                                              PointerRNA * /*ptr*/,
                                                              PropertyRNA * /*prop*/,
                                                              bool * /*r_free*/)
{
  const EnumPropertyItem *items = BLT_lang_RNA_enum_properties();
  if (items == nullptr) {
    items = rna_enum_language_default_items;
  }
  return items;
}
#  else
static int rna_lang_enum_properties_get_no_international(PointerRNA * /*ptr*/)
{
  /* This simply prevents warnings when accessing language
   * (since the actual value wont be in the enum, unless already `DEFAULT`). */
  return 0;
}
#  endif

static void rna_Theme_name_set(PointerRNA *ptr, const char *value)
{
  bTheme *btheme = static_cast<bTheme *>(ptr->data);
  STRNCPY_UTF8(btheme->name, value);
  BLI_uniquename(&U.themes, btheme, "Theme", '.', offsetof(bTheme, name), sizeof(btheme->name));
}

static void rna_Addon_module_set(PointerRNA *ptr, const char *value)
{
  bAddon *addon = static_cast<bAddon *>(ptr->data);

  /* The module may be empty (for newly created data), skip the preferences search.
   * Note that changing existing add-ons module isn't a common operation.
   * Support this to allow for an extension repositories module to change at run-time. */
  bAddonPrefType *apt = addon->module[0] ? BKE_addon_pref_type_find(addon->module, true) : nullptr;

  size_t module_len = STRNCPY_UTF8_RLEN(addon->module, value);

  /* Reserve half of `bAddon::module` for a package component.
   * Ensure the trailing component is less than half `sizeof(bAddon::module)`.
   * This is needed because the size of the add-on name should never work on not depending on
   * the user defined module prefix. Trimming off the trailing characters is a silent failure
   * however there isn't a practical way to notify the user an over long name was used.
   * In practice this is something only add-on developers should run into,
   * so it's more of a paper cut for developers. */
  const size_t submodule_len_limit = sizeof(bAddon::module) / 2;
  if (module_len >= submodule_len_limit) [[unlikely]] {
    char *submodule_end = addon->module + module_len;
    char *submodule_beg = addon->module;
    for (size_t i = module_len - 1; i > 0; i--) {
      if (addon->module[i] == '.') {
        submodule_beg = addon->module + i;
        break;
      }
    }
    if ((submodule_end - submodule_beg) > submodule_len_limit) {
      submodule_beg[submodule_len_limit] = '\0';
      BLI_str_utf8_invalid_strip(submodule_beg, submodule_len_limit);
    }
  }

  if (apt) {
    /* Keep the associated preferences. */
    STRNCPY(apt->idname, addon->module);
  }
}

static IDProperty **rna_AddonPref_idprops(PointerRNA *ptr)
{
  return reinterpret_cast<IDProperty **>(&ptr->data);
}

static PointerRNA rna_Addon_preferences_get(PointerRNA *ptr)
{
  bAddon *addon = static_cast<bAddon *>(ptr->data);
  bAddonPrefType *apt = BKE_addon_pref_type_find(addon->module, true);
  if (apt) {
    if (addon->prop == nullptr) {
      /* name is unimportant. */
      addon->prop = bke::idprop::create_group(addon->module, IDP_FLAG_STATIC_TYPE).release();
    }
    return RNA_pointer_create_with_parent(*ptr, apt->rna_ext.srna, addon->prop);
  }
  else {
    return {};
  }
}

static bool rna_AddonPref_unregister(Main *bmain, StructRNA *type)
{
  bAddonPrefType *apt = static_cast<bAddonPrefType *>(RNA_struct_blender_type_get(type));

  if (!apt) {
    return false;
  }
  ui::refresh_for_srna_unregister(bmain, type);
  RNA_struct_free_extension(type, &apt->rna_ext);
  RNA_struct_free(&RNA_blender_rna_get(), type);

  BKE_addon_pref_type_remove(apt);

  /* update while blender is running */
  WM_main_add_notifier(NC_WINDOW, nullptr);
  return true;
}

static StructRNA *rna_AddonPref_register(Main *bmain,
                                         ReportList *reports,
                                         void *data,
                                         const char *identifier,
                                         StructValidateFunc validate,
                                         StructCallbackFunc call,
                                         StructFreeFunc free)
{
  const char *error_prefix = "Registering add-on preferences class:";
  bAddonPrefType *apt, dummy_apt = {{'\0'}};
  bAddon dummy_addon = {nullptr};
  // bool have_function[1];

  /* Setup dummy add-on preference and it's type to store static properties in. */
  PointerRNA dummy_addon_ptr = RNA_pointer_create_discrete(
      nullptr, RNA_AddonPreferences, &dummy_addon);

  /* validate the python class */
  if (validate(&dummy_addon_ptr, data, nullptr /*have_function*/) != 0) {
    return nullptr;
  }

  STRNCPY(dummy_apt.idname, dummy_addon.module);
  if (strlen(identifier) >= sizeof(dummy_apt.idname)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "%s '%s' is too long, maximum length is %d",
                error_prefix,
                identifier,
                int(sizeof(dummy_apt.idname)));
    return nullptr;
  }

  /* Check if we have registered this add-on preference type before, and remove it. */
  apt = BKE_addon_pref_type_find(dummy_addon.module, true);
  if (apt) {
    BKE_reportf(reports,
                RPT_INFO,
                "%s '%s', bl_idname '%s' has been registered before, unregistering previous",
                error_prefix,
                identifier,
                dummy_apt.idname);

    StructRNA *srna = apt->rna_ext.srna;
    if (!(srna && rna_AddonPref_unregister(bmain, srna))) {
      BKE_reportf(reports,
                  RPT_ERROR,
                  "%s '%s', bl_idname '%s' %s",
                  error_prefix,
                  identifier,
                  dummy_apt.idname,
                  srna ? "is built-in" : "could not be unregistered");

      return nullptr;
    }
  }

  /* Create a new add-on preference type. */
  apt = MEM_new_uninitialized<bAddonPrefType>("addonpreftype");
  memcpy(apt, &dummy_apt, sizeof(dummy_apt));
  BKE_addon_pref_type_add(apt);

  apt->rna_ext.srna = rna::add_struct(&RNA_blender_rna_get(), identifier, RNA_AddonPreferences);
  apt->rna_ext.data = data;
  apt->rna_ext.call = call;
  apt->rna_ext.free = free;
  RNA_struct_blender_type_set(apt->rna_ext.srna, apt);

  //  apt->draw = (have_function[0]) ? header_draw : nullptr;

  /* update while blender is running */
  WM_main_add_notifier(NC_WINDOW, nullptr);

  return apt->rna_ext.srna;
}

/* placeholder, doesn't do anything useful yet */
static StructRNA *rna_AddonPref_refine(PointerRNA *ptr)
{
  return (ptr->type) ? ptr->type : RNA_AddonPreferences;
}

static float rna_ThemeUI_roundness_get(PointerRNA *ptr)
{
  /* Remap from relative radius to 0..1 range. */
  uiWidgetColors *tui = static_cast<uiWidgetColors *>(ptr->data);
  return tui->roundness * 2.0f;
}

static void rna_ThemeUI_roundness_set(PointerRNA *ptr, float value)
{
  uiWidgetColors *tui = static_cast<uiWidgetColors *>(ptr->data);
  tui->roundness = value * 0.5f;
}

/* Studio Light */
static void rna_UserDef_studiolight_begin(CollectionPropertyIterator *iter, PointerRNA *ptr)
{
  rna_iterator_listbase_begin(iter, ptr, &BKE_studiolight_listbase(), nullptr);
}

static void rna_StudioLights_refresh(UserDef * /*userdef*/)
{
  BKE_studiolight_refresh();
}

static void rna_StudioLights_remove(UserDef * /*userdef*/, StudioLight *studio_light)
{
  BKE_studiolight_remove(studio_light);
}

static StudioLight *rna_StudioLights_load(UserDef * /*userdef*/, const char *filepath, int type)
{
  return BKE_studiolight_load(filepath, type);
}

/* TODO: Make it accept arguments. */
static StudioLight *rna_StudioLights_new(UserDef *userdef, const char *filepath)
{
  return BKE_studiolight_create(filepath, userdef->light_param, userdef->light_ambient);
}

/* StudioLight.name */
static void rna_UserDef_studiolight_name_get(PointerRNA *ptr, char *value)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  strcpy(value, sl->name);
}

static int rna_UserDef_studiolight_name_length(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return strlen(sl->name);
}

/* StudioLight.path */
static void rna_UserDef_studiolight_path_get(PointerRNA *ptr, char *value)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  strcpy(value, sl->filepath);
}

static int rna_UserDef_studiolight_path_length(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return strlen(sl->filepath);
}

/* StudioLight.index */
static int rna_UserDef_studiolight_index_get(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return sl->index;
}

/* StudioLight.is_user_defined */
static bool rna_UserDef_studiolight_is_user_defined_get(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return (sl->flag & STUDIOLIGHT_USER_DEFINED) != 0;
}

/* StudioLight.is_user_defined */
static bool rna_UserDef_studiolight_has_specular_highlight_pass_get(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return sl->flag & STUDIOLIGHT_SPECULAR_HIGHLIGHT_PASS;
}

/* StudioLight.type */

static int rna_UserDef_studiolight_type_get(PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  return sl->flag & STUDIOLIGHT_FLAG_ORIENTATIONS;
}

/* StudioLight.solid_lights */

static void rna_UserDef_studiolight_solid_lights_begin(CollectionPropertyIterator *iter,
                                                       PointerRNA *ptr)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  rna_iterator_array_begin(
      iter, ptr, sl->light, sizeof(*sl->light), ARRAY_SIZE(sl->light), 0, nullptr);
}

static int rna_UserDef_studiolight_solid_lights_length(PointerRNA * /*ptr*/)
{
  return ARRAY_SIZE((static_cast<StudioLight *>(nullptr))->light);
}

/* StudioLight.light_ambient */

static void rna_UserDef_studiolight_light_ambient_get(PointerRNA *ptr, float *values)
{
  StudioLight *sl = static_cast<StudioLight *>(ptr->data);
  copy_v3_v3(values, sl->light_ambient);
}

static const EnumPropertyItem *rna_userdef_date_format_itemf(bContext * /*C*/,
                                                             PointerRNA * /*ptr*/,
                                                             PropertyRNA * /*prop*/,
                                                             bool *r_free)
{
  int totitem = 0;
  EnumPropertyItem *result = nullptr;
  static std::string date_format_names[8];
  const char *lang = BLT_lang_get();
  for (int i = 0; rna_enum_date_format_items[i].identifier != nullptr; i++) {
    const EnumPropertyItem *item = &rna_enum_date_format_items[i];
    constexpr std::tm test = {59, 59, 11, 20, 2, 60, 5, 139, 0}; /* March 20, 1960 11:59:59 */
    BLI_assert(i <= ARRAY_SIZE(date_format_names) - 1);
    date_format_names[i] = date_string::date(
        test, (i == 0) ? lang : nullptr, date_string::DateFormat(item->value));
    EnumPropertyItem new_item = {
        item->value, item->identifier, 0, date_format_names[i].c_str(), item->description};
    RNA_enum_item_add(&result, &totitem, &new_item);
  }
  RNA_enum_item_end(&result, &totitem);
  *r_free = true;
  return result;
}

int rna_show_statusbar_vram_editable(const PointerRNA * /*ptr*/, const char ** /*r_info*/)
{
  return GPU_mem_stats_supported() ? PROP_EDITABLE : PropertyFlag(0);
}

static const EnumPropertyItem *rna_preference_gpu_backend_itemf(bContext * /*C*/,
                                                                PointerRNA * /*ptr*/,
                                                                PropertyRNA * /*prop*/,
                                                                bool *r_free)
{
  int totitem = 0;
  EnumPropertyItem *result = nullptr;
  for (int i = 0; rna_enum_preference_gpu_backend_items[i].identifier != nullptr; i++) {
    const EnumPropertyItem *item = &rna_enum_preference_gpu_backend_items[i];
#  ifndef WITH_OPENGL_BACKEND
    if (item->value == GPU_BACKEND_OPENGL) {
      continue;
    }
#  endif
#  ifndef WITH_METAL_BACKEND
    if (item->value == GPU_BACKEND_METAL) {
      continue;
    }
#  endif
#  ifndef WITH_VULKAN_BACKEND
    if (item->value == GPU_BACKEND_VULKAN) {
      continue;
    }
#  endif
    RNA_enum_item_add(&result, &totitem, item);
  }

  RNA_enum_item_end(&result, &totitem);
  *r_free = true;
  return result;
}

static const EnumPropertyItem *rna_preference_video_decoding_device_itemf(bContext * /*C*/,
                                                                          PointerRNA * /*ptr*/,
                                                                          PropertyRNA * /*prop*/,
                                                                          bool *r_free)
{
  int totitem = 0;
  EnumPropertyItem *result = nullptr;
  for (int i = 0; rna_enum_preference_video_decoding_device_items[i].identifier != nullptr; i++) {
    const EnumPropertyItem *item = &rna_enum_preference_video_decoding_device_items[i];
#  ifdef __APPLE__
    if (ELEM(item->value,
             USER_VIDEO_DECODING_DEVICE_D3D11VA,
             USER_VIDEO_DECODING_DEVICE_CUDA,
             USER_VIDEO_DECODING_DEVICE_VULKAN))
    {
      continue;
    }
#  elif defined(_WIN32)
    if (item->value == USER_VIDEO_DECODING_DEVICE_VIDEOTOOLBOX) {
      continue;
    }
#  else
    if (ELEM(item->value,
             USER_VIDEO_DECODING_DEVICE_VIDEOTOOLBOX,
             USER_VIDEO_DECODING_DEVICE_D3D11VA))
    {
      continue;
    }
#  endif
    RNA_enum_item_add(&result, &totitem, item);
  }

  RNA_enum_item_end(&result, &totitem);
  *r_free = true;
  return result;
}

static const EnumPropertyItem *rna_preference_gpu_preferred_device_itemf(bContext * /*C*/,
                                                                         PointerRNA * /*ptr*/,
                                                                         PropertyRNA * /*prop*/,
                                                                         bool *r_free)
{
  int totitem = 0;
  EnumPropertyItem *result = nullptr;

  for (int i = 0; rna_enum_preference_gpu_preferred_device_items[i].identifier != nullptr; i++) {
    const EnumPropertyItem *item = &rna_enum_preference_gpu_preferred_device_items[i];
    RNA_enum_item_add(&result, &totitem, item);
  }
  int index = 1;
  for (const GPUDevice &gpu_device : GPU_platform_devices_list()) {
    EnumPropertyItem item = {};
    item.value = index;
    item.identifier = gpu_device.identifier.c_str();
    item.name = gpu_device.name.c_str();
    item.description = gpu_device.name.c_str();
    RNA_enum_item_add(&result, &totitem, &item);
    index += 1;
  }

  RNA_enum_item_end(&result, &totitem);
  *r_free = true;
  return result;
}

static int rna_preference_gpu_preferred_device_get(PointerRNA *ptr)
{
  UserDef *preferences = static_cast<UserDef *>(ptr->data);
  int index = 1;
  for (const GPUDevice &gpu_device : GPU_platform_devices_list()) {
    if (gpu_device.index == preferences->gpu_preferred_index &&
        gpu_device.vendor_id == preferences->gpu_preferred_vendor_id &&
        gpu_device.device_id == preferences->gpu_preferred_device_id)
    {
      /* Offset by one as first item in the list is always auto-detection. */
      return index;
    }
    index += 1;
  }

  return 0;
}

static void rna_preference_gpu_preferred_device_set(PointerRNA *ptr, int value)
{
  UserDef *preferences = static_cast<UserDef *>(ptr->data);
  if (value > 0) {
    value -= 1;
    Span<GPUDevice> devices = GPU_platform_devices_list();
    if (value < devices.size()) {
      const GPUDevice &device = devices[value];
      preferences->gpu_preferred_index = device.index;
      preferences->gpu_preferred_vendor_id = device.vendor_id;
      preferences->gpu_preferred_device_id = device.device_id;
      return;
    }
  }
  preferences->gpu_preferred_index = 0;
  preferences->gpu_preferred_vendor_id = 0u;
  preferences->gpu_preferred_device_id = 0u;
}

static const EnumPropertyItem *rna_preference_asset_libray_import_method_itemf(
    bContext * /*C*/, PointerRNA *ptr, PropertyRNA * /*prop*/, bool *r_free)
{
  const bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);

  EnumPropertyItem *items = nullptr;
  int items_num = 0;
  for (const EnumPropertyItem *item = rna_enum_asset_import_method_items; item->identifier; item++)
  {
    if ((library->flag & ASSET_LIBRARY_USE_REMOTE_URL) != 0) {
      if (item->value == ASSET_IMPORT_LINK) {
        /* Don't allow linking with remote libraries. */
        continue;
      }
    }

    switch (eAssetImportMethod(item->value)) {
      case ASSET_IMPORT_APPEND_REUSE: {
        if (U.experimental.no_data_block_packing) {
          RNA_enum_item_add(&items, &items_num, item);
        }
        break;
      }
      case ASSET_IMPORT_PACK: {
        if (!U.experimental.no_data_block_packing) {
          RNA_enum_item_add(&items, &items_num, item);
        }
        break;
      }
      default: {
        RNA_enum_item_add(&items, &items_num, item);
        break;
      }
    }
  }
  RNA_enum_item_end(&items, &items_num);
  *r_free = true;
  return items;
}

int rna_preference_asset_libray_import_method_default(PointerRNA *ptr, PropertyRNA * /*prop*/)
{
  if (RNA_struct_is_a(ptr->type, RNA_ProjectAssetLibrary)) {
    return ASSET_IMPORT_LINK;
  }
  return U.experimental.no_data_block_packing ? ASSET_IMPORT_APPEND_REUSE : ASSET_IMPORT_PACK;
}

static void rna_experimental_no_data_block_packing_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  rna_userdef_update(bmain, scene, ptr);
  AS_asset_library_import_method_ensure_valid(*bmain);
  rna_userdef_asset_libraries_refresh(C, ptr);
}

static void rna_experimental_use_3d_texture_paint_update(bContext *C, PointerRNA *ptr)
{
  Main *bmain = CTX_data_main(C);
  Scene *scene = CTX_data_scene(C);
  rna_userdef_update(bmain, scene, ptr);

  Depsgraph *depsgraph = CTX_data_depsgraph_pointer(C);
  Object *object = CTX_data_active_object(C);
  if (!object || (object->mode & OB_MODE_TEXTURE_PAINT) == 0) {
    return;
  }

  PropertyRNA *prop = RNA_struct_find_property(ptr, "use_3d_texture_paint");
  const bool new_value = RNA_property_boolean_get(ptr, prop);

  if (new_value) {
    if (object->runtime->sculpt_session == nullptr) {
      BKE_object_sculpt_data_create(object);
      DEG_id_tag_update(&object->id, ID_RECALC_GEOMETRY);
      BKE_scene_graph_evaluated_ensure(depsgraph, bmain);
      BKE_sculptsession_update_for_edit(depsgraph, object, true);
    }
  }
  else {
    BKE_sculptsession_free(object);
  }
}

}  // namespace blender

#else

namespace blender {

#  define USERDEF_TAG_DIRTY_PROPERTY_UPDATE_ENABLE \
    RNA_define_fallback_property_update(0, "rna_userdef_is_dirty_update")

#  define USERDEF_TAG_DIRTY_PROPERTY_UPDATE_DISABLE RNA_define_fallback_property_update(0, nullptr)

/* TODO(@sergey): This technically belongs to `blenlib`, but we don't link
 * makesrna against it.
 */

/* Get maximum addressable memory in megabytes, */
static size_t max_memory_in_megabytes()
{
  /* Maximum addressable bytes on this platform. */
  const size_t limit_bytes = size_t(1) << (sizeof(size_t[8]) - 1);
  /* Convert it to megabytes and return. */
  return (limit_bytes >> 20);
}

/* Same as #max_memory_in_megabytes, but clipped to int capacity. */
static int max_memory_in_megabytes_int()
{
  const size_t limit_megabytes = max_memory_in_megabytes();
  /* NOTE: The result will fit into integer. */
  return int(min_zz(limit_megabytes, size_t(INT_MAX)));
}

static void rna_def_userdef_theme_ui_font_style(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeFontStyle");
  srna.sdna("uiFontStyle").label("Font Style").description("Theme settings for Font");

  srna.add_float("points", PROP_UNSIGNED)
      .default_value(UI_DEFAULT_TEXT_POINTS)
      .range(6.0f, 32.0f)
      .soft_range(8.0f, 20.0f)
      .precision(1)
      .label("Points")
      .description("Font size in points")
      .update("rna_userdef_gpu_and_text_update");

  srna.add_int("character_weight")
      .default_value(400)
      .range(100.0f, 900.0f)
      .step(50)
      .label("Character Weight")
      .description("Weight of the characters. 100-900, 400 is normal.")
      .update("rna_userdef_text_update");
}

static void rna_def_userdef_theme_ui_style(BlenderRNA *brna)
{
  rna_def_userdef_theme_ui_font_style(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeStyle");
  srna.sdna("uiStyle").label("Style").description("Interface settings for style sets");

  srna.add_pointer("panel_title")
      .never_null()
      .sdna("paneltitle")
      .struct_type("ThemeFontStyle")
      .label("Panel Title Font")
      .update("rna_userdef_theme_update");

  srna.add_pointer("widget")
      .never_null()
      .sdna("widget")
      .struct_type("ThemeFontStyle")
      .label("Widget Style")
      .update("rna_userdef_theme_update");

  srna.add_pointer("tooltip")
      .never_null()
      .sdna("tooltip")
      .struct_type("ThemeFontStyle")
      .label("Tooltip Style")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_ui_wcol(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeWidgetColors");
  srna.sdna("uiWidgetColors")
      .label("Theme Widget Color Set")
      .description("Theme settings for widget color sets");

  srna.add_float_array("outline", 4, PROP_COLOR_GAMMA)
      .label("Outline")
      .update("rna_userdef_theme_update");

  srna.add_float_array("outline_sel", 4, PROP_COLOR_GAMMA)
      .label("Outline Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner", 4, PROP_COLOR_GAMMA)
      .label("Inner")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_sel", 4, PROP_COLOR_GAMMA)
      .label("Inner Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("item", 4, PROP_COLOR_GAMMA)
      .label("Item")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text", 3, PROP_COLOR_GAMMA)
      .label("Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_sel", 3, PROP_COLOR_GAMMA)
      .label("Text Selected")
      .update("rna_userdef_theme_update");

  srna.add_bool("show_shaded")
      .sdna("shaded", 1)
      .label("Shaded")
      .update("rna_userdef_theme_update");

  srna.add_int("shadetop").range(-100, 100).label("Shade Top").update("rna_userdef_theme_update");

  srna.add_int("shadedown")
      .range(-100, 100)
      .label("Shade Down")
      .update("rna_userdef_theme_update");

  srna.add_float("roundness", PROP_FACTOR)
      .funcs("rna_ThemeUI_roundness_get", "rna_ThemeUI_roundness_set")
      .label("Roundness")
      .description("Amount of edge rounding")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_ui_wcol_state(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeWidgetStateColors");
  srna.sdna("uiWidgetStateColors")
      .label("Theme Widget State Color")
      .description("Theme settings for widget state colors");

  srna.add_float_array("error", 4, PROP_COLOR_GAMMA)
      .label("Error")
      .description("Color for error items")
      .update("rna_userdef_theme_update");

  srna.add_float_array("warning", 4, PROP_COLOR_GAMMA)
      .label("Warning")
      .description("Color for warning items")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info", 4, PROP_COLOR_GAMMA)
      .label("Info")
      .description("Color for informational items")
      .update("rna_userdef_theme_update");

  srna.add_float_array("success", 4, PROP_COLOR_GAMMA)
      .label("Success")
      .description("Color for successful items")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_anim", 3, PROP_COLOR_GAMMA)
      .label("Animated")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_anim_sel", 3, PROP_COLOR_GAMMA)
      .label("Animated Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_key", 3, PROP_COLOR_GAMMA)
      .label("Keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_key_sel", 3, PROP_COLOR_GAMMA)
      .label("Keyframe Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_driven", 3, PROP_COLOR_GAMMA)
      .label("Driven")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_driven_sel", 3, PROP_COLOR_GAMMA)
      .label("Driven Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_overridden", 3, PROP_COLOR_GAMMA)
      .label("Overridden")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_overridden_sel", 3, PROP_COLOR_GAMMA)
      .label("Overridden Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_changed", 3, PROP_COLOR_GAMMA)
      .label("Changed")
      .update("rna_userdef_theme_update");

  srna.add_float_array("inner_changed_sel", 3, PROP_COLOR_GAMMA)
      .label("Changed Selected")
      .update("rna_userdef_theme_update");

  srna.add_float("blend", PROP_FACTOR).label("Blend").update("rna_userdef_theme_update");
}

static const EnumPropertyItem rna_enum_userdef_theme_background_types_items[] = {
    {TH_BACKGROUND_SINGLE_COLOR,
     "SINGLE_COLOR",
     0,
     "Single Color",
     "Use a solid color as viewport background"},
    {TH_BACKGROUND_GRADIENT_LINEAR,
     "LINEAR",
     0,
     "Linear Gradient",
     "Use a screen space vertical linear gradient as viewport background"},
    {TH_BACKGROUND_GRADIENT_RADIAL,
     "RADIAL",
     0,
     "Vignette",
     "Use a radial gradient as viewport background"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_userdef_theme_ui_gradient(BlenderRNA *brna)
{
  /* Fake struct, keep this for compatible theme presets. */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeGradientColors");
  srna.sdna("ThemeSpace")
      .label("Theme Background Color")
      .description("Theme settings for background colors and gradient");

  srna.add_enum("background_type")
      .sdna("background_type")
      .items(rna_enum_userdef_theme_background_types_items)
      .label("Background Type")
      .description("Type of background in the 3D viewport")
      .update("rna_userdef_theme_update");

  srna.add_float_array("high_gradient", 3, PROP_COLOR_GAMMA)
      .sdna("back")
      .label("Gradient High/Off")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gradient", 3, PROP_COLOR_GAMMA)
      .sdna("back_grad")
      .label("Gradient Low")
      .update("rna_userdef_theme_update");
}

static const EnumPropertyItem rna_enum_userdef_theme_text_shadow_type_items[] = {
    {int(FontShadowType::None), "NONE", 0, "None", "Draw text without a shadow"},
    {int(FontShadowType::Blur3x3), "SMALL", 0, "Small", "Soft shadow with a small blur"},
    {int(FontShadowType::Blur5x5), "LARGE", 0, "Large", "Soft shadow with a large blur"},
    {int(FontShadowType::Outline), "OUTLINE", 0, "Outline", "Outline around the text"},
    {0, nullptr, 0, nullptr, nullptr},
};

static void rna_def_userdef_theme_ui(BlenderRNA *brna)
{
  rna_def_userdef_theme_ui_wcol(brna);
  rna_def_userdef_theme_ui_wcol_state(brna);
  rna_def_userdef_theme_ui_gradient(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeUserInterface");
  srna.sdna("ThemeUI")
      .label("Theme User Interface")
      .description("Theme settings for user interface elements");

  srna.add_pointer("wcol_regular")
      .never_null()
      .label("Regular Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_tool")
      .never_null()
      .label("Tool Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_toolbar_item")
      .never_null()
      .label("Toolbar Item Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_radio")
      .never_null()
      .label("Radio Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_text")
      .never_null()
      .label("Text Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_option")
      .never_null()
      .label("Option Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_toggle")
      .never_null()
      .label("Toggle Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_num")
      .never_null()
      .label("Number Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_numslider")
      .never_null()
      .label("Slider Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_box")
      .never_null()
      .label("Box Backdrop Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_curve")
      .never_null()
      .label("Curve Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_menu")
      .never_null()
      .label("Menu Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_pulldown")
      .never_null()
      .label("Pulldown Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_menu_back")
      .never_null()
      .label("Menu Backdrop Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_pie_menu")
      .never_null()
      .label("Pie Menu Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_tooltip")
      .never_null()
      .label("Tooltip Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_menu_item")
      .never_null()
      .label("Menu Item Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_scroll")
      .never_null()
      .label("Scroll Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_progress")
      .never_null()
      .label("Progress Bar Widget Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_list_item")
      .never_null()
      .label("List Item Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_state")
      .never_null()
      .label("State Colors")
      .update("rna_userdef_theme_update");

  srna.add_pointer("wcol_tab").never_null().label("Tab Colors").update("rna_userdef_theme_update");

  srna.add_float("menu_shadow_fac", PROP_FACTOR)
      .label("Panel/Menu Shadow Strength")
      .description("Blending factor for panel and menu shadows")
      .range(0.01f, 1.0f)
      .update("rna_userdef_theme_update");

  srna.add_int("menu_shadow_width", PROP_PIXEL)
      .label("Panel/Menu Shadow Width")
      .description("Width of panel and menu shadows, set to zero to disable")
      .range(0.0f, 24.0f)
      .update("rna_userdef_theme_update");

  srna.add_float("icon_alpha", PROP_FACTOR)
      .label("Icon Alpha")
      .description("Transparency of icons in the interface, to reduce contrast")
      .update("rna_userdef_theme_update");

  srna.add_float("icon_saturation", PROP_FACTOR)
      .label("Icon Saturation")
      .description("Saturation of icons in the interface")
      .update("rna_userdef_theme_update");

  srna.add_float_array("widget_emboss", 4, PROP_COLOR_GAMMA)
      .sdna("widget_emboss")
      .label("Widget Emboss")
      .description("Color of the 1px shadow line underlying widgets")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_shadow_color", 4, PROP_COLOR_GAMMA)
      .sdna("text_shadow_color")
      .label("Text Shadow Color")
      .description("Color of the shadow underlying text")
      .update("rna_userdef_theme_update");

  srna.add_enum("text_shadow_type")
      .items(rna_enum_userdef_theme_text_shadow_type_items)
      .label("Text Shadow Type")
      .description("Size and type of the shadow underlying text")
      .update("rna_userdef_theme_update");

  srna.add_int_array("text_shadow_offset", 2, PROP_PIXEL)
      .range(-10, 10)
      .label("Text Shadow Offset")
      .description("Shadow offset in pixels")
      .update("rna_userdef_theme_update");

  srna.add_float_array("link", 4, PROP_COLOR_GAMMA)
      .sdna("link")
      .label("Link")
      .description("Color of link widgets")
      .update("rna_userdef_theme_update");

  srna.add_float_array("editor_border", 3, PROP_COLOR_GAMMA)
      .sdna("editor_border")
      .label("Editor Border")
      .description("Color of the border between editors")
      .update("rna_userdef_theme_update");

  srna.add_float_array("editor_outline", 4, PROP_COLOR_GAMMA)
      .sdna("editor_outline")
      .label("Editor Outline")
      .description("Color of the outline of each editor, except the active one")
      .update("rna_userdef_theme_update");

  srna.add_float_array("editor_outline_active", 4, PROP_COLOR_GAMMA)
      .sdna("editor_outline_active")
      .label("Active Editor Outline")
      .description("Color of the outline of the active editor")
      .update("rna_userdef_theme_update");

  srna.add_float_array("widget_text_cursor", 3, PROP_COLOR_GAMMA)
      .sdna("widget_text_cursor")
      .label("Text Cursor")
      .description("Color of the text insertion cursor (caret)")
      .update("rna_userdef_theme_update");

  srna.add_float("panel_roundness", PROP_FACTOR)
      .label("Panel Roundness")
      .description("Roundness of the corners of panels and sub-panels")
      .range(0.0f, 1.0f)
      .default_value(0.4f)
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_header", 4, PROP_COLOR_GAMMA)
      .label("Panel Header")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_title", 3, PROP_COLOR_GAMMA)
      .label("Panel Title")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_text", 3, PROP_COLOR_GAMMA)
      .label("Panel Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_back", 4, PROP_COLOR_GAMMA)
      .label("Panel Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_sub_back", 4, PROP_COLOR_GAMMA)
      .label("Sub-Panel Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_outline", 4, PROP_COLOR_GAMMA)
      .label("Panel Outline")
      .description("Color of the outline of top-level panels")
      .update("rna_userdef_theme_update");

  srna.add_float_array("panel_active", 4, PROP_COLOR_GAMMA)
      .label("Active Panel Outline")
      .description("Color of the outline of top-level panels that are active")
      .update("rna_userdef_theme_update");

  /* Transparent Grid */
  srna.add_float_array("transparent_checker_primary", 3, PROP_COLOR_GAMMA)
      .sdna("transparent_checker_primary")
      .label("Primary Color")
      .description("Primary color of checkerboard pattern indicating transparent areas")
      .update("rna_userdef_theme_update");

  srna.add_float_array("transparent_checker_secondary", 3, PROP_COLOR_GAMMA)
      .sdna("transparent_checker_secondary")
      .label("Secondary Color")
      .description("Secondary color of checkerboard pattern indicating transparent areas")
      .update("rna_userdef_theme_update");

  srna.add_int("transparent_checker_size", PROP_PIXEL)
      .label("Checkerboard Size")
      .description("Size of checkerboard pattern indicating transparent areas")
      .range(2, 48)
      .update("rna_userdef_theme_update");

  /* axis */
  srna.add_float_array("axis_x", 3, PROP_COLOR_GAMMA)
      .sdna("xaxis")
      .label("X Axis")
      .update("rna_userdef_theme_update");

  srna.add_float_array("axis_y", 3, PROP_COLOR_GAMMA)
      .sdna("yaxis")
      .label("Y Axis")
      .update("rna_userdef_theme_update");

  srna.add_float_array("axis_z", 3, PROP_COLOR_GAMMA)
      .sdna("zaxis")
      .label("Z Axis")
      .update("rna_userdef_theme_update");

  srna.add_float_array("axis_w", 3, PROP_COLOR_GAMMA)
      .sdna("waxis")
      .label("W Axis")
      .description("W-axis for quaternion and axis-angle rotations")
      .update("rna_userdef_theme_update");

  /* Generic gizmo colors. */
  srna.add_float_array("gizmo_hi", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_hi")
      .label("Gizmo Highlight")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gizmo_primary", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_primary")
      .label("Gizmo Primary")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gizmo_secondary", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_secondary")
      .label("Gizmo Secondary")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gizmo_view_align", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_view_align")
      .label("Gizmo View Align")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gizmo_a", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_a")
      .label("Gizmo A")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gizmo_b", 3, PROP_COLOR_GAMMA)
      .sdna("gizmo_b")
      .label("Gizmo B")
      .update("rna_userdef_theme_update");

  /* Icon colors. */
  srna.add_float_array("icon_scene", 4, PROP_COLOR_GAMMA)
      .sdna("icon_scene")
      .label("Scene")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_collection", 4, PROP_COLOR_GAMMA)
      .sdna("icon_collection")
      .label("Collection")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("icon_object", 4, PROP_COLOR_GAMMA)
      .sdna("icon_object")
      .label("Object")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_object_data", 4, PROP_COLOR_GAMMA)
      .sdna("icon_object_data")
      .label("Object Data")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_modifier", 4, PROP_COLOR_GAMMA)
      .sdna("icon_modifier")
      .label("Modifier")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_shading", 4, PROP_COLOR_GAMMA)
      .sdna("icon_shading")
      .label("Shading")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_folder", 4, PROP_COLOR_GAMMA)
      .sdna("icon_folder")
      .label("File Folders")
      .description("Color of folders in the file browser")
      .update("rna_userdef_theme_update");

  srna.add_float_array("icon_autokey", 4, PROP_COLOR_GAMMA)
      .sdna("icon_autokey")
      .label("Auto Keying Indicator")
      .description("Color of Auto Keying indicator when enabled")
      .update("rna_userdef_gpu_update");

  srna.add_float("icon_border_intensity", PROP_FACTOR)
      .sdna("icon_border_intensity")
      .label("Icon Border")
      .description("Control the intensity of the border around themes icons")
      .soft_range(0.0, 1.0)
      .step(0.1)
      .precision(2)
      .update("rna_userdef_theme_update_icons");
}

/* Asset Shelf region */
static void rna_def_userdef_theme_regions_asset_shelf(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeRegionsAssetShelf");
  srna.label("Asset Shelf Region Theme").description("Theme settings for asset shelves");

  srna.add_float_array("back", 4, PROP_COLOR_GAMMA)
      .label("Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("header_back", 4, PROP_COLOR_GAMMA)
      .label("Header Background")
      .update("rna_userdef_theme_update");
}

/* Channels region */
static void rna_def_userdef_theme_regions_channels(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeRegionsChannels");
  srna.label("Source List Region Settings");

  srna.add_float_array("back", 3, PROP_COLOR_GAMMA)
      .label("Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text", 3, PROP_COLOR_GAMMA)
      .label("Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_selected", 3, PROP_COLOR_GAMMA)
      .label("Selected Text")
      .update("rna_userdef_theme_update");
}

/* Scrubbing / Markers region */
static void rna_def_userdef_theme_regions_scrubbing(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeRegionsScrubbing");
  srna.label("Scrubbing & Markers Region Settings");

  srna.add_float_array("back", 4, PROP_COLOR_GAMMA)
      .label("Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text", 3, PROP_COLOR_GAMMA)
      .label("Timestamp")
      .update("rna_userdef_theme_update");

  /* Marker properties */
  srna.add_float_array("time_marker", 4, PROP_COLOR_GAMMA)
      .label("Marker")
      .update("rna_userdef_theme_update");

  srna.add_float_array("time_marker_selected", 4, PROP_COLOR_GAMMA)
      .label("Marker Selected")
      .update("rna_userdef_theme_update");
}

/* Sidebar & Toolbar region */
static void rna_def_userdef_theme_regions_sidebars(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeRegionsSidebars");
  srna.label("Sidebar & Toolbar Region Settings");

  srna.add_float_array("back", 4, PROP_COLOR_GAMMA)
      .label("Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("tab_back", 4, PROP_COLOR_GAMMA)
      .label("Navigation/Tabs Background")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_regions(BlenderRNA *brna)
{
  rna_def_userdef_theme_regions_channels(brna);
  rna_def_userdef_theme_regions_asset_shelf(brna);
  rna_def_userdef_theme_regions_scrubbing(brna);
  rna_def_userdef_theme_regions_sidebars(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeRegions");
  srna.label("Shared Region Properties")
      .description("Theme settings for regions that are common among editors");

  srna.add_pointer("asset_shelf")
      .never_null()
      .label("Asset Shelf")
      .update("rna_userdef_theme_update");

  srna.add_pointer("channels").never_null().label("Channels").update("rna_userdef_theme_update");

  srna.add_pointer("scrubbing")
      .never_null()
      .label("Scrubbing / Markers")
      .update("rna_userdef_theme_update");

  srna.add_pointer("sidebars")
      .never_null()
      .label("Toolbar / Sidebar")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_common_anim(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeCommonAnim");
  srna.sdna("ThemeCommonAnim")
      .label("Common Animation Properties")
      .description("Shared animation theme properties");

  srna.add_float_array("playhead", 4, PROP_COLOR_GAMMA)
      .sdna("playhead")
      .label("Playhead")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_range", 4, PROP_COLOR_GAMMA)
      .sdna("preview_range")
      .label("Preview Range")
      .description("Color of preview range overlay")
      .update("rna_userdef_theme_update");

  srna.add_float_array("scene_strip_range", 4, PROP_COLOR_GAMMA)
      .sdna("scene_strip_range")
      .label("Scene Strip Range")
      .description("Color of scene strip range overlay")
      .update("rna_userdef_theme_update");

  /* Channel properties */
  srna.add_float_array("channels", 4, PROP_COLOR_GAMMA)
      .label("Channels")
      .update("rna_userdef_theme_update");

  srna.add_float_array("channels_sub", 4, PROP_COLOR_GAMMA)
      .label("Sub-channels")
      .update("rna_userdef_theme_update");

  srna.add_float_array("channel_group", 4, PROP_COLOR_GAMMA)
      .sdna("channel_group")
      .label("Channel Group")
      .update("rna_userdef_theme_update");

  srna.add_float_array("channel_group_active", 4, PROP_COLOR_GAMMA)
      .sdna("channel_group_active")
      .label("Active Channel Group")
      .update("rna_userdef_theme_update");

  srna.add_float_array("channel", 4, PROP_COLOR_GAMMA)
      .label("Channel")
      .update("rna_userdef_theme_update");

  srna.add_float_array("channel_selected", 4, PROP_COLOR_GAMMA)
      .label("Selected Channel")
      .update("rna_userdef_theme_update");

  /* Keyframe properties */
  srna.add_float_array("keyframe", 3, PROP_COLOR_GAMMA)
      .label("Keyframe")
      .description("Color of regular keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_selected", 3, PROP_COLOR_GAMMA)
      .label("Keyframe Selected")
      .description("Color of selected keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_extreme", 3, PROP_COLOR_GAMMA)
      .label("Extreme Keyframe")
      .description("Color of extreme keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_extreme_selected", 3, PROP_COLOR_GAMMA)
      .label("Extreme Keyframe Selected")
      .description("Color of selected extreme keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_breakdown", 3, PROP_COLOR_GAMMA)
      .label("Breakdown Keyframe")
      .description("Color of breakdown keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_breakdown_selected", 3, PROP_COLOR_GAMMA)
      .label("Breakdown Keyframe Selected")
      .description("Color of selected breakdown keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_jitter", 3, PROP_COLOR_GAMMA)
      .label("Jitter Keyframe")
      .description("Color of jitter keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_jitter_selected", 3, PROP_COLOR_GAMMA)
      .label("Jitter Keyframe Selected")
      .description("Color of selected jitter keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_moving_hold", 3, PROP_COLOR_GAMMA)
      .label("Moving Hold Keyframe")
      .description("Color of moving hold keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_moving_hold_selected", 3, PROP_COLOR_GAMMA)
      .label("Moving Hold Keyframe Selected")
      .description("Color of selected moving hold keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_generated", 3, PROP_COLOR_GAMMA)
      .label("Generated Keyframe")
      .description("Color of generated keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_generated_selected", 3, PROP_COLOR_GAMMA)
      .label("Generated Keyframe Selected")
      .description("Color of selected generated keyframe")
      .update("rna_userdef_theme_update");

  srna.add_float_array("long_key", 4, PROP_COLOR_GAMMA)
      .label("Long Key")
      .update("rna_userdef_theme_update");

  srna.add_float_array("long_key_selected", 4, PROP_COLOR_GAMMA)
      .label("Long Key Selected")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_common_curves(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeCommonCurves");
  srna.sdna("ThemeCommonCurves")
      .label("Common Curve Properties")
      .description("Shared curve theme properties");

  /* Curve handle colors. */
  srna.add_float_array("handle_free", 3, PROP_COLOR_GAMMA)
      .sdna("handle_free")
      .label("Free Handle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_sel_free", 3, PROP_COLOR_GAMMA)
      .sdna("handle_sel_free")
      .label("Free Handle Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_auto", 3, PROP_COLOR_GAMMA)
      .sdna("handle_auto")
      .label("Auto Handle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_sel_auto", 3, PROP_COLOR_GAMMA)
      .sdna("handle_sel_auto")
      .label("Auto Handle Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_vect", 3, PROP_COLOR_GAMMA)
      .sdna("handle_vect")
      .label("Vector Handle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_sel_vect", 3, PROP_COLOR_GAMMA)
      .sdna("handle_sel_vect")
      .label("Vector Handle Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_align", 3, PROP_COLOR_GAMMA)
      .sdna("handle_align")
      .label("Align Handle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_sel_align", 3, PROP_COLOR_GAMMA)
      .sdna("handle_sel_align")
      .label("Align Handle Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_auto_clamped", 3, PROP_COLOR_GAMMA)
      .sdna("handle_auto_clamped")
      .label("Auto-Clamped Handle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_sel_auto_clamped", 3, PROP_COLOR_GAMMA)
      .sdna("handle_sel_auto_clamped")
      .label("Auto-Clamped Handle Selected")
      .update("rna_userdef_theme_update");

  /* Curve handle point colors & size. */
  srna.add_float_array("handle_vertex", 3, PROP_COLOR_GAMMA)
      .label("Handle Vertex")
      .update("rna_userdef_theme_update");

  srna.add_float_array("handle_vertex_select", 3, PROP_COLOR_GAMMA)
      .label("Handle Vertex Select")
      .update("rna_userdef_theme_update");

  srna.add_int("handle_vertex_size", PROP_PIXEL)
      .range(1, 100)
      .label("Handle Vertex Size")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_common(BlenderRNA *brna)
{
  rna_def_userdef_theme_common_anim(brna);
  rna_def_userdef_theme_common_curves(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeCommon");
  srna.label("Common Theme Properties")
      .description("Theme properties shared by different editors");

  srna.add_pointer("anim").never_null().label("Animation").update("rna_userdef_theme_update");

  srna.add_pointer("curves").never_null().label("Curves").update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_common(rna::StructBuilder srna)
{
  /* header */
  srna.add_float_array("header", 4, PROP_COLOR_GAMMA)
      .label("Header")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("text", 3, PROP_COLOR_GAMMA)
      .label("Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_hi", 3, PROP_COLOR_GAMMA)
      .label("Text Highlight")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_gradient(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeSpaceGradient");
  srna.sdna("ThemeSpace").label("Theme Space Settings");

  /* gradient/background settings */
  srna.add_pointer("gradients")
      .never_null()
      .struct_type("ThemeGradientColors")
      .funcs("rna_Theme_gradient_colors_get")
      .label("Gradient Colors")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_space_common(srna);
}

static void rna_def_userdef_theme_space_generic(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeSpaceGeneric");
  srna.sdna("ThemeSpace").label("Theme Space Settings");

  srna.add_float_array("back", 3, PROP_COLOR_GAMMA)
      .label("Window Background")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_space_common(srna);
}

static void rna_def_userdef_theme_spaces_main(rna::StructBuilder srna)
{
  srna.add_pointer("space")
      .never_null()
      .struct_type("ThemeSpaceGeneric")
      .funcs("rna_Theme_space_generic_get")
      .label("Theme Space")
      .description("Settings for space");
}

static void rna_def_userdef_theme_spaces_gradient(rna::StructBuilder srna)
{
  srna.add_pointer("space")
      .never_null()
      .struct_type("ThemeSpaceGradient")
      .funcs("rna_Theme_space_gradient_get")
      .label("Theme Space")
      .description("Settings for space");
}

static void rna_def_userdef_theme_spaces_vertex(rna::StructBuilder srna,
                                                const bool has_vertex_active)
{
  srna.add_float_array("vertex", 3, PROP_COLOR_GAMMA)
      .label("Vertex")
      .update("rna_userdef_theme_update");

  srna.add_float_array("vertex_select", 3, PROP_COLOR_GAMMA)
      .label("Vertex Select")
      .update("rna_userdef_theme_update");

  if (has_vertex_active) {
    srna.add_float_array("vertex_active", 3, PROP_COLOR_GAMMA)
        .label("Active Vertex")
        .update("rna_userdef_theme_update");
  }

  srna.add_int("vertex_size", PROP_PIXEL)
      .range(1, 32)
      .label("Vertex Size")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_spaces_edge(rna::StructBuilder srna)
{
  srna.add_float_array("edge_select", 3, PROP_COLOR_GAMMA)
      .label("Edge Selection")
      .update("rna_userdef_theme_update");

  srna.add_float_array("edge_mode_select", 3, PROP_COLOR_GAMMA)
      .label("Edge Mode Selection")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_spaces_face(rna::StructBuilder srna,
                                              const bool has_face_orientation)
{
  srna.add_float_array("face", 4, PROP_COLOR_GAMMA)
      .label("Face")
      .update("rna_userdef_theme_update");

  srna.add_float_array("face_select", 4, PROP_COLOR_GAMMA)
      .label("Face Selection")
      .update("rna_userdef_theme_update");

  srna.add_float_array("face_mode_select", 4, PROP_COLOR_GAMMA)
      .label("Face Mode Selection")
      .update("rna_userdef_theme_update");

  srna.add_int("facedot_size", PROP_PIXEL)
      .range(1, 10)
      .label("Face Dot Size")
      .update("rna_userdef_theme_update");

  if (has_face_orientation) {
    srna.add_float_array("face_back", 4, PROP_COLOR_GAMMA)
        .label("Face Orientation Back")
        .update("rna_userdef_theme_update");

    srna.add_float_array("face_front", 4, PROP_COLOR_GAMMA)
        .label("Face Orientation Front")
        .update("rna_userdef_theme_update");
  }
}

static void rna_def_userdef_theme_spaces_gpencil(rna::StructBuilder srna)
{
  srna.add_float_array("gp_wire_edit", 4, PROP_COLOR_GAMMA)
      .label("Grease Pencil Wire Edit")
      .description("Grease Pencil wireframe color when in edit mode")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gp_vertex", 3, PROP_COLOR_GAMMA)
      .label("Grease Pencil Vertex")
      .update("rna_userdef_theme_update");

  srna.add_float_array("gp_vertex_select", 3, PROP_COLOR_GAMMA)
      .label("Grease Pencil Vertex Select")
      .update("rna_userdef_theme_update");

  srna.add_int("gp_vertex_size", PROP_PIXEL)
      .range(1, 10)
      .label("Grease Pencil Vertex Size")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_view3d(BlenderRNA *brna)
{
  /* space_view3d */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeView3D");
  srna.sdna("ThemeSpace")
      .label("Theme 3D Viewport")
      .description("Theme settings for the 3D viewport");

  rna_def_userdef_theme_spaces_gradient(srna);

  /* General Viewport options */

  srna.add_float_array("grid", 4, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("grid_major", 4, PROP_COLOR_GAMMA)
      .label("Major Grid Lines")
      .update("rna_userdef_theme_update");

  srna.add_float("grid_axis_brightness", PROP_FACTOR)
      .sdna("grid_axis_brightness")
      .default_value(0.46)
      .label("Grid Axis Brightness")
      .description("Brightness of the grid axis lines")
      .range(0.0f, 1.0f)
      .update("rna_userdef_theme_update");

  srna.add_float_array("clipping_border_3d", 4, PROP_COLOR_GAMMA)
      .label("Clipping Border")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire", 3, PROP_COLOR_GAMMA)
      .label("Wire")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire_edit", 3, PROP_COLOR_GAMMA)
      .label("Wire Edit")
      .description("Color for wireframe when in edit mode, but edge selection is active")
      .update("rna_userdef_theme_update");

  srna.add_int("edge_width", PROP_PIXEL)
      .range(1, 32)
      .label("Edge Width")
      .update("rna_userdef_theme_update");

  /* Grease Pencil */

  rna_def_userdef_theme_spaces_gpencil(srna);

  srna.add_float_array("text_grease_pencil", 3, PROP_COLOR_GAMMA)
      .sdna("time_gp_keyframe")
      .label("Grease Pencil Keyframe")
      .description("Color for indicating Grease Pencil keyframes")
      .update("rna_userdef_theme_update");

  /* Object specific options */

  srna.add_float_array("object_selected", 3, PROP_COLOR_GAMMA)
      .sdna("select")
      .label("Object Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("object_active", 3, PROP_COLOR_GAMMA)
      .sdna("active")
      .label("Active Object")
      .update("rna_userdef_theme_update");

  /* Object type options */

  srna.add_float_array("camera", 3, PROP_COLOR_GAMMA)
      .label("Camera")
      .update("rna_userdef_theme_update");

  srna.add_float_array("empty", 3, PROP_COLOR_GAMMA)
      .label("Empty")
      .translation_context(BLT_I18NCONTEXT_ID_ID)
      .update("rna_userdef_theme_update");

  srna.add_float_array("light", 4, PROP_COLOR_GAMMA)
      .sdna("lamp")
      .label("Light")
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
      .update("rna_userdef_theme_update");

  srna.add_float_array("speaker", 3, PROP_COLOR_GAMMA)
      .label("Speaker")
      .update("rna_userdef_theme_update");

  /* Mesh Object specific */

  rna_def_userdef_theme_spaces_vertex(srna, false);
  rna_def_userdef_theme_spaces_edge(srna);
  rna_def_userdef_theme_spaces_face(srna, true);

  srna.add_float_array("bevel", 3, PROP_COLOR_GAMMA)
      .label("Bevel")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("seam", 3, PROP_COLOR_GAMMA).label("Seam").update("rna_userdef_gpu_update");

  srna.add_float_array("sharp", 3, PROP_COLOR_GAMMA)
      .label("Sharp")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("crease", 3, PROP_COLOR_GAMMA)
      .label("Crease")
      .translation_context(BLT_I18NCONTEXT_ID_WINDOWMANAGER)
      .update("rna_userdef_gpu_update");

  srna.add_float_array("freestyle", 4, PROP_COLOR_GAMMA)
      .label("Freestyle")
      .update("rna_userdef_theme_update");

  srna.add_float_array("extra_edge_len", 3, PROP_COLOR_GAMMA)
      .label("Edge Length Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("extra_edge_angle", 3, PROP_COLOR_GAMMA)
      .label("Edge Angle Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("extra_face_angle", 3, PROP_COLOR_GAMMA)
      .label("Face Angle Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("extra_face_area", 3, PROP_COLOR_GAMMA)
      .label("Face Area Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("editmesh_active", 4, PROP_COLOR_GAMMA)
      .label("Active Vertex/Edge/Face")
      .update("rna_userdef_theme_update");

  srna.add_float_array("normal", 3, PROP_COLOR_GAMMA)
      .label("Face Normal")
      .update("rna_userdef_theme_update");

  srna.add_float_array("vertex_normal", 3, PROP_COLOR_GAMMA)
      .label("Vertex Normal")
      .update("rna_userdef_theme_update");

  srna.add_float_array("split_normal", 3, PROP_COLOR_GAMMA)
      .sdna("loop_normal")
      .label("Custom Normal")
      .update("rna_userdef_update");

  srna.add_float_array("vertex_unreferenced", 3, PROP_COLOR_GAMMA)
      .label("Vertex Group Unreferenced")
      .update("rna_userdef_theme_update");

  srna.add_float_array("face_retopology", 4, PROP_COLOR_GAMMA)
      .label("Face Retopology")
      .update("rna_userdef_theme_update");

  /* Curve Object specific */

  srna.add_float_array("nurb_uline", 3, PROP_COLOR_GAMMA)
      .sdna("nurb_uline")
      .label("NURBS U Lines")
      .update("rna_userdef_theme_update");

  srna.add_float_array("nurb_vline", 3, PROP_COLOR_GAMMA)
      .sdna("nurb_vline")
      .label("NURBS V Lines")
      .update("rna_userdef_theme_update");

  srna.add_float_array("nurb_sel_uline", 3, PROP_COLOR_GAMMA)
      .sdna("nurb_sel_uline")
      .label("NURBS Active U Lines")
      .update("rna_userdef_theme_update");

  srna.add_float_array("nurb_sel_vline", 3, PROP_COLOR_GAMMA)
      .sdna("nurb_sel_vline")
      .label("NURBS Active V Lines")
      .update("rna_userdef_theme_update");

  /* Armature Object specific. */

  srna.add_float_array("bone_pose", 3, PROP_COLOR_GAMMA)
      .label("Bone Pose Selected")
      .description("Outline color of selected pose bones")
      .update("rna_userdef_theme_update");

  srna.add_float_array("bone_pose_active", 3, PROP_COLOR_GAMMA)
      .label("Bone Pose Active")
      .description("Outline color of active pose bones")
      .update("rna_userdef_theme_update");

  srna.add_float_array("bone_solid", 3, PROP_COLOR_GAMMA)
      .label("Bone Solid")
      .description("Default color of the solid shapes of bones")
      .update("rna_userdef_theme_update");

  srna.add_float_array("bone_locked_weight", 4, PROP_COLOR_GAMMA)
      .label("Bone Locked Weight")
      .description("Shade for bones corresponding to a locked weight group during painting")
      .update("rna_userdef_theme_update");

  /* Time specific. */
  srna.add_float_array("before_current_frame", 3, PROP_COLOR_GAMMA)
      .label("Before Current Frame")
      .description(
          "The color for things before the current frame (for onion skinning, motion paths, etc.)")
      .update("rna_userdef_theme_update");

  srna.add_float_array("after_current_frame", 3, PROP_COLOR_GAMMA)
      .label("After Current Frame")
      .description(
          "The color for things after the current frame (for onion skinning, motion paths, etc.)")
      .update("rna_userdef_theme_update");

  /* misc */

  srna.add_float_array("bundle_solid", 3, PROP_COLOR_GAMMA)
      .sdna("bundle_solid")
      .label("Bundle Solid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("camera_path", 3, PROP_COLOR_GAMMA)
      .sdna("camera_path")
      .label("Camera Path")
      .update("rna_userdef_theme_update");

  srna.add_float_array("camera_passepartout", 3, PROP_COLOR_GAMMA)
      .label("Camera Passepartout")
      .update("rna_userdef_theme_update");

  srna.add_float_array("skin_root", 3, PROP_COLOR_GAMMA)
      .label("Skin Root")
      .update("rna_userdef_theme_update");

  srna.add_float_array("view_overlay", 3, PROP_COLOR_GAMMA)
      .label("View Overlay")
      .update("rna_userdef_theme_update");

  srna.add_float_array("transform", 3, PROP_COLOR_GAMMA)
      .label("Transform")
      .update("rna_userdef_theme_update");

  srna.add_int("outline_width", PROP_PIXEL)
      .range(1, 5)
      .label("Outline Width")
      .update("rna_userdef_theme_update");

  srna.add_int("object_origin_size", PROP_PIXEL)
      .sdna("obcenter_dia")
      .range(4, 10)
      .label("Object Origin Size")
      .description("Diameter in pixels for object/light origin display")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_graph(BlenderRNA *brna)
{
  /* space_graph */
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeGraphEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Graph Editor")
      .description("Theme settings for the graph editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 3, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_spaces_vertex(srna, true);
}

static void rna_def_userdef_theme_space_file(BlenderRNA *brna)
{
  /* space_file */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeFileBrowser");
  srna.sdna("ThemeSpace")
      .label("Theme File Browser")
      .description("Theme settings for the File Browser");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("row_alternate", 4, PROP_COLOR_GAMMA)
      .label("Alternate Rows")
      .description("Overlay color on every other row")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_outliner(BlenderRNA *brna)
{
  /* space_outliner */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeOutliner");
  srna.sdna("ThemeSpace").label("Theme Outliner").description("Theme settings for the Outliner");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("match", 3, PROP_COLOR_GAMMA)
      .label("Filter Match")
      .update("rna_userdef_theme_update");

  srna.add_float_array("selected_highlight", 3, PROP_COLOR_GAMMA)
      .label("Selected Highlight")
      .update("rna_userdef_theme_update");

  srna.add_float_array("active", 3, PROP_COLOR_GAMMA)
      .label("Active Highlight")
      .update("rna_userdef_theme_update");

  srna.add_float_array("selected_object", 3, PROP_COLOR_GAMMA)
      .label("Selected Objects")
      .update("rna_userdef_theme_update");

  srna.add_float_array("active_object", 3, PROP_COLOR_GAMMA)
      .label("Active Object")
      .update("rna_userdef_theme_update");

  srna.add_float_array("edited_object", 4, PROP_COLOR_GAMMA)
      .label("Edited Object")
      .update("rna_userdef_theme_update");

  srna.add_float_array("row_alternate", 4, PROP_COLOR_GAMMA)
      .label("Alternate Rows")
      .description("Overlay color on every other row")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_userpref(BlenderRNA *brna)
{
  /* space_userpref */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemePreferences");
  srna.sdna("ThemeSpace")
      .label("Theme Preferences")
      .description("Theme settings for the Blender Preferences");

  srna.add_float_array("match", 3, PROP_COLOR_GAMMA)
      .label("Search Match")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_spaces_main(srna);
}

static void rna_def_userdef_theme_space_console(BlenderRNA *brna)
{
  /* space_console */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeConsole");
  srna.sdna("ThemeSpace").label("Theme Console").description("Theme settings for the Console");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("line_output", 3, PROP_COLOR_GAMMA)
      .sdna("console_output")
      .label("Line Output")
      .update("rna_userdef_theme_update");

  srna.add_float_array("line_input", 3, PROP_COLOR_GAMMA)
      .sdna("console_input")
      .label("Line Input")
      .update("rna_userdef_theme_update");

  srna.add_float_array("line_info", 3, PROP_COLOR_GAMMA)
      .sdna("console_info")
      .label("Line Info")
      .update("rna_userdef_theme_update");

  srna.add_float_array("line_error", 3, PROP_COLOR_GAMMA)
      .sdna("console_error")
      .label("Line Error")
      .update("rna_userdef_theme_update");

  srna.add_float_array("cursor", 3, PROP_COLOR_GAMMA)
      .sdna("console_cursor")
      .label("Cursor")
      .update("rna_userdef_theme_update");

  srna.add_float_array("select", 4, PROP_COLOR_GAMMA)
      .sdna("console_select")
      .label("Selection")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_info(BlenderRNA *brna)
{
  /* space_info */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeInfo");
  srna.sdna("ThemeSpace").label("Theme Info").description("Theme settings for Info");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("info_selected", 3, PROP_COLOR_GAMMA)
      .label("Selected Line Background")
      .description("Background color of selected line")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_selected_text", 3, PROP_COLOR_GAMMA)
      .label("Selected Line Text Color")
      .description("Text color of selected line")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_error_text", 3, PROP_COLOR_GAMMA)
      .label("Error Icon Foreground")
      .description("Foreground color of Error icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_warning_text", 3, PROP_COLOR_GAMMA)
      .label("Warning Icon Foreground")
      .description("Foreground color of Warning icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_info_text", 3, PROP_COLOR_GAMMA)
      .label("Info Icon Foreground")
      .description("Foreground color of Info icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_debug", 4, PROP_COLOR_GAMMA)
      .label("Debug Icon Background")
      .description("Background color of Debug icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_debug_text", 3, PROP_COLOR_GAMMA)
      .label("Debug Icon Foreground")
      .description("Foreground color of Debug icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_property", 4, PROP_COLOR_GAMMA)
      .label("Property Icon Background")
      .description("Background color of Property icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_property_text", 3, PROP_COLOR_GAMMA)
      .label("Property Icon Foreground")
      .description("Foreground color of Property icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_operator", 4, PROP_COLOR_GAMMA)
      .label("Operator Icon Background")
      .description("Background color of Operator icon")
      .update("rna_userdef_theme_update");

  srna.add_float_array("info_operator_text", 3, PROP_COLOR_GAMMA)
      .label("Operator Icon Foreground")
      .description("Foreground color of Operator icon")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_text(BlenderRNA *brna)
{
  /* space_text */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeTextEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Text Editor")
      .description("Theme settings for the Text Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("line_numbers", 3, PROP_COLOR_GAMMA)
      .sdna("line_numbers")
      .label("Line Numbers")
      .update("rna_userdef_theme_update");

  srna.add_float_array("line_numbers_background", 3, PROP_COLOR_GAMMA)
      .sdna("grid")
      .label("Line Numbers Background")
      .update("rna_userdef_theme_update");

  /* no longer used */
#  if 0
  srna.add_float_array("scroll_bar", 3, PROP_COLOR_GAMMA)
      .sdna("shade1")
      .label("Scroll Bar")
      .update("rna_userdef_theme_update");
#  endif

  srna.add_float_array("selected_text", 3, PROP_COLOR_GAMMA)
      .sdna("shade2")
      .label("Selected Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("cursor", 3, PROP_COLOR_GAMMA)
      .sdna("hilite")
      .label("Cursor")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_builtin", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxb")
      .label("Syntax Built-In")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_symbols", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxs")
      .label("Syntax Symbols")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_special", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxv")
      .label("Syntax Special")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_preprocessor", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxd")
      .label("Syntax Preprocessor")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_reserved", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxr")
      .label("Syntax Reserved")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_comment", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxc")
      .label("Syntax Comment")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_string", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxl")
      .label("Syntax String")
      .update("rna_userdef_theme_update");

  srna.add_float_array("syntax_numbers", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxn")
      .label("Syntax Numbers")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_node(BlenderRNA *brna)
{
  /* space_node */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeNodeEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Node Editor")
      .description("Theme settings for the Node Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 3, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("node_outline", 4, PROP_COLOR_GAMMA)
      .sdna("node_outline")
      .label("Node Outline")
      .update("rna_userdef_theme_update");

  srna.add_float_array("node_selected", 3, PROP_COLOR_GAMMA)
      .sdna("select")
      .label("Node Selected")
      .update("rna_userdef_theme_update");

  srna.add_float_array("node_active", 3, PROP_COLOR_GAMMA)
      .sdna("active")
      .label("Active Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire", 4, PROP_COLOR_GAMMA)
      .sdna("wire")
      .label("Wires")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire_inner", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxr")
      .label("Wire Color")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire_select", 4, PROP_COLOR_GAMMA)
      .sdna("edge_select")
      .label("Wire Select")
      .update("rna_userdef_theme_update");

  srna.add_float_array("node_backdrop", 4, PROP_COLOR_GAMMA)
      .sdna("syntaxl")
      .label("Node Backdrop")
      .update("rna_userdef_theme_update");

  srna.add_float_array("converter_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxv")
      .label("Converter Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("color_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxb")
      .label("Color Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("group_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxc")
      .label("Group Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("group_socket_node", 3, PROP_COLOR_GAMMA)
      .sdna("console_output")
      .label("Group Socket Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("frame_node", 4, PROP_COLOR_GAMMA)
      .sdna("movie")
      .label("Frame Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("matte_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxs")
      .label("Matte Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("distor_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxd")
      .label("Distort Node")
      .update("rna_userdef_theme_update");

  srna.add_int("grid_levels")
      .sdna("grid_levels")
      .default_value(3)
      .range(0, 3)
      .label("Grid Levels")
      .description("Number of subdivisions for the dot grid displayed in the background")
      .update("rna_userdef_theme_update");

  srna.add_float("dash_alpha", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .default_value(0.5f)
      .label("Dashed Lines Opacity")
      .description("Opacity for the dashed lines in wires")
      .update("rna_userdef_theme_update");

  srna.add_float_array("input_node", 3, PROP_COLOR_GAMMA)
      .sdna("syntaxn")
      .label("Input Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("output_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_output")
      .label("Output Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("filter_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_filter")
      .label("Filter Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("vector_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_vector")
      .label("Vector Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("texture_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_texture")
      .label("Texture Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("shader_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_shader")
      .label("Shader Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("script_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_script")
      .label("Script Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("geometry_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_geometry")
      .label("Geometry Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("attribute_node", 3, PROP_COLOR_GAMMA)
      .sdna("nodeclass_attribute")
      .label("Attribute Node")
      .update("rna_userdef_theme_update");

  srna.add_float_array("simulation_zone", 4, PROP_COLOR_GAMMA)
      .sdna("node_zone_simulation")
      .label("Simulation Zone")
      .update("rna_userdef_theme_update");

  srna.add_float_array("repeat_zone", 4, PROP_COLOR_GAMMA)
      .sdna("node_zone_repeat")
      .label("Repeat Zone")
      .update("rna_userdef_theme_update");

  srna.add_float_array("foreach_geometry_element_zone", 4, PROP_COLOR_GAMMA)
      .sdna("node_zone_foreach_geometry_element")
      .label("For Each Geometry Element Zone")
      .update("rna_userdef_theme_update");

  srna.add_float_array("closure_zone", 4, PROP_COLOR_GAMMA)
      .sdna("node_zone_closure")
      .label("Closure Zone")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_buts(BlenderRNA *brna)
{
  /* space_buts */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeProperties");
  srna.sdna("ThemeSpace")
      .label("Theme Properties")
      .description("Theme settings for the Properties");

  srna.add_float_array("match", 3, PROP_COLOR_GAMMA)
      .label("Search Match")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_spaces_main(srna);
}

static void rna_def_userdef_theme_space_image(BlenderRNA *brna)
{
  /* space_image */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeImageEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Image Editor")
      .description("Theme settings for the Image Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 4, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_spaces_vertex(srna, false);
  rna_def_userdef_theme_spaces_face(srna, false);

  srna.add_float_array("editmesh_active", 4, PROP_COLOR_GAMMA)
      .label("Active Vertex/Edge/Face")
      .update("rna_userdef_theme_update");

  srna.add_float_array("wire_edit", 3, PROP_COLOR_GAMMA)
      .label("Wire Edit")
      .update("rna_userdef_theme_update");

  srna.add_int("edge_width", PROP_PIXEL)
      .range(1, 32)
      .label("Edge Width")
      .update("rna_userdef_theme_update");

  srna.add_float_array("edge_select", 3, PROP_COLOR_GAMMA)
      .label("Edge Select")
      .update("rna_userdef_theme_update");

  srna.add_float_array("scope_back", 4, PROP_COLOR_GAMMA)
      .sdna("preview_back")
      .label("Scope Region Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_face", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_face")
      .label("Stitch Preview Face")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_edge", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_edge")
      .label("Stitch Preview Edge")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_vert", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_vert")
      .label("Stitch Preview Vertex")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_stitchable", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_stitchable")
      .label("Stitch Preview Stitchable")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_unstitchable", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_unstitchable")
      .label("Stitch Preview Unstitchable")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_stitch_active", 4, PROP_COLOR_GAMMA)
      .sdna("preview_stitch_active")
      .label("Stitch Preview Active Island")
      .update("rna_userdef_theme_update");

  srna.add_float_array("uv_shadow", 4, PROP_COLOR_GAMMA)
      .sdna("uv_shadow")
      .label("Texture Paint/Modifier UVs")
      .update("rna_userdef_theme_update");

  srna.add_float_array("metadatabg", 3, PROP_COLOR_GAMMA)
      .sdna("metadatabg")
      .label("Metadata Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("metadatatext", 3, PROP_COLOR_GAMMA)
      .sdna("metadatatext")
      .label("Metadata Text")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_seq(BlenderRNA *brna)
{
  /* space_seq */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeSequenceEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Sequence Editor")
      .description("Theme settings for the Sequence Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 3, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("movie_strip", 3, PROP_COLOR_GAMMA)
      .sdna("movie")
      .label("Movie Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("movieclip_strip", 3, PROP_COLOR_GAMMA)
      .sdna("movieclip")
      .label("Clip Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("image_strip", 3, PROP_COLOR_GAMMA)
      .sdna("image")
      .label("Image Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("scene_strip", 3, PROP_COLOR_GAMMA)
      .sdna("scene")
      .label("Scene Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("audio_strip", 3, PROP_COLOR_GAMMA)
      .sdna("audio")
      .label("Audio Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("effect_strip", 3, PROP_COLOR_GAMMA)
      .sdna("effect")
      .label("Effect Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("transition_strip", 3, PROP_COLOR_GAMMA)
      .sdna("transition")
      .label("Transition Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("color_strip", 3, PROP_COLOR_GAMMA)
      .label("Color Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("meta_strip", 3, PROP_COLOR_GAMMA)
      .sdna("meta")
      .label("Meta Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("mask_strip", 3, PROP_COLOR_GAMMA)
      .sdna("mask")
      .label("Mask Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_strip", 3, PROP_COLOR_GAMMA)
      .label("Text Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("active_strip", 3, PROP_COLOR_GAMMA)
      .label("Active Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("selected_strip", 3, PROP_COLOR_GAMMA)
      .label("Selected Strips")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder")
      .label("Keyframe Border")
      .description("Color of keyframe border")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border_selected", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder_select")
      .label("Keyframe Border Selected")
      .description("Color of selected keyframe border")
      .update("rna_userdef_theme_update");

  srna.add_float_array("preview_back", 3, PROP_COLOR_GAMMA)
      .sdna("preview_back")
      .label("Preview Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("metadatabg", 3, PROP_COLOR_GAMMA)
      .sdna("metadatabg")
      .label("Metadata Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("metadatatext", 3, PROP_COLOR_GAMMA)
      .sdna("metadatatext")
      .label("Metadata Text")
      .update("rna_userdef_theme_update");

  srna.add_float_array("row_alternate", 4, PROP_COLOR_GAMMA)
      .label("Alternate Rows")
      .description("Overlay color on every other row")
      .update("rna_userdef_theme_update");

  srna.add_float_array("text_strip_cursor", 4, PROP_COLOR_GAMMA)
      .sdna("text_strip_cursor")
      .label("Text Strip Cursor")
      .description("Text strip editing cursor")
      .update("rna_userdef_theme_update");

  srna.add_float_array("selected_text", 4, PROP_COLOR_GAMMA)
      .sdna("selected_text")
      .label("Selected Text")
      .description("Text strip editing selection")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_action(BlenderRNA *brna)
{
  /* space_action */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeDopeSheet");
  srna.sdna("ThemeSpace")
      .label("Theme Dope Sheet")
      .description("Theme settings for the Dope Sheet");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 3, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder")
      .label("Keyframe Border")
      .description("Color of keyframe border")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border_selected", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder_select")
      .label("Keyframe Border Selected")
      .description("Color of selected keyframe border")
      .update("rna_userdef_theme_update");

  srna.add_float("keyframe_scale_factor")
      .sdna("keyframe_scale_fac")
      .default_value(1.0f)
      .label("Keyframe Scale Factor")
      .description("Scale factor for adjusting the height of keyframes")
      /* NOTE: These limits prevent buttons overlapping (min), and excessive size... (max). */
      .range(0.8f, 5.0f)
      .update(NC_SPACE | ND_SPACE_DOPESHEET, "rna_userdef_theme_update");

  srna.add_float_array("summary", 4, PROP_COLOR_GAMMA)
      .sdna("anim_active")
      .label("Summary")
      .description("Color of summary channel")
      .update("rna_userdef_theme_update");

  srna.add_float_array("anim_interpolation_linear", 4, PROP_COLOR_GAMMA)
      .label("Linear Interpolation")
      .description("Color of lines showing linear interpolation mode")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("anim_interpolation_constant", 4, PROP_COLOR_GAMMA)
      .label("Constant Interpolation")
      .description("Color of lines showing constant interpolation mode")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("anim_interpolation_other", 4, PROP_COLOR_GAMMA)
      .label("Other Interpolation")
      .description("Color of lines showing easings & dynamic interpolation mode")
      .update("rna_userdef_gpu_update");

  srna.add_float_array("simulated_frames", 4, PROP_COLOR_GAMMA)
      .sdna("simulated_frames")
      .label("Simulated Frames")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_nla(BlenderRNA *brna)
{
  /* space_nla */
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeNLAEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Nonlinear Animation")
      .description("Theme settings for the NLA Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 3, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("active_action", 4, PROP_COLOR_GAMMA)
      .sdna("anim_active")
      .label("Active Action")
      .description("Animation data-block has active action")
      .update("rna_userdef_theme_update");

  srna.add_float_array("active_action_unset", 4, PROP_COLOR_GAMMA)
      .sdna("anim_non_active")
      .label("No Active Action")
      .description("Animation data-block does not have active action")
      .update("rna_userdef_theme_update");

  srna.add_float_array("strips", 3, PROP_COLOR_GAMMA)
      .sdna("strip")
      .label("Strips")
      .description("Unselected Action-Clip Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("strips_selected", 3, PROP_COLOR_GAMMA)
      .sdna("strip_select")
      .label("Strips Selected")
      .description("Selected Action-Clip Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("transition_strips", 3, PROP_COLOR_GAMMA)
      .sdna("nla_transition")
      .label("Transitions")
      .description("Unselected Transition Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("transition_strips_selected", 3, PROP_COLOR_GAMMA)
      .sdna("nla_transition_sel")
      .label("Transitions Selected")
      .description("Selected Transition Strip")
      .update("rna_userdef_theme_update");

  srna.add_float_array("meta_strips", 3, PROP_COLOR_GAMMA)
      .sdna("nla_meta")
      .label("Meta Strips")
      .description("Unselected Meta Strip (for grouping related strips)")
      .update("rna_userdef_theme_update");

  srna.add_float_array("meta_strips_selected", 3, PROP_COLOR_GAMMA)
      .sdna("nla_meta_sel")
      .label("Meta Strips Selected")
      .description("Selected Meta Strip (for grouping related strips)")
      .update("rna_userdef_update");

  srna.add_float_array("sound_strips", 3, PROP_COLOR_GAMMA)
      .sdna("nla_sound")
      .label("Sound Strips")
      .description("Unselected Sound Strip (for timing speaker sounds)")
      .update("rna_userdef_theme_update");

  srna.add_float_array("sound_strips_selected", 3, PROP_COLOR_GAMMA)
      .sdna("nla_sound_sel")
      .label("Sound Strips Selected")
      .description("Selected Sound Strip (for timing speaker sounds)")
      .update("rna_userdef_theme_update");

  srna.add_float_array("tweak", 3, PROP_COLOR_GAMMA)
      .sdna("nla_tweaking")
      .label("Tweak")
      .description("Color for strip/action being \"tweaked\" or edited")
      .update("rna_userdef_theme_update");

  srna.add_float_array("tweak_duplicate", 3, PROP_COLOR_GAMMA)
      .sdna("nla_tweakdupli")
      .label("Tweak Duplicate Flag")
      .description("Warning/error indicator color for strips referencing the strip being tweaked")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder")
      .label("Keyframe Border")
      .description("Color of keyframe border")
      .update("rna_userdef_theme_update");

  srna.add_float_array("keyframe_border_selected", 4, PROP_COLOR_GAMMA)
      .sdna("keyborder_select")
      .label("Keyframe Border Selected")
      .description("Color of selected keyframe border")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_colorset(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeBoneColorSet");
  srna.sdna("ThemeWireColor")
      .label("Theme Bone Color Set")
      .description("Theme settings for bone color sets");

  srna.add_float_array("normal", 3, PROP_COLOR_GAMMA)
      .sdna("solid")
      .label("Regular")
      .description("Color used for the surface of bones")
      .update("rna_userdef_theme_update")
      .overridable_library();

  srna.add_float_array("select", 3, PROP_COLOR_GAMMA)
      .sdna("select")
      .label("Select")
      .description("Color used for selected bones")
      .update("rna_userdef_theme_update")
      .overridable_library();

  srna.add_float_array("active", 3, PROP_COLOR_GAMMA)
      .label("Active")
      .description("Color used for active bones")
      .update("rna_userdef_theme_update")
      .overridable_library();

  srna.add_bool("show_colored_constraints")
      .sdna("flag", TH_WIRECOLOR_CONSTCOLS)
      .label("Colored Constraints")
      .description("Allow the use of colors indicating constraints/keyed status")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_collection_color(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeCollectionColor");
  srna.sdna("ThemeCollectionColor")
      .label("Theme Collection Color")
      .description("Theme settings for collection colors");

  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .sdna("color")
      .label("Color")
      .description("Collection Color Tag")
      .update("rna_userdef_gpu_update");
}

static void rna_def_userdef_theme_strip_color(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ThemeStripColor");
  srna.sdna("ThemeStripColor")
      .label("Theme Strip Color")
      .description("Theme settings for strip colors");

  srna.add_float_array("color", 3, PROP_COLOR_GAMMA)
      .sdna("color")
      .label("Color")
      .description("Strip Color")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_clip(BlenderRNA *brna)
{
  /* space_clip */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeClipEditor");
  srna.sdna("ThemeSpace")
      .label("Theme Clip Editor")
      .description("Theme settings for the Movie Clip Editor");

  rna_def_userdef_theme_spaces_main(srna);

  srna.add_float_array("grid", 4, PROP_COLOR_GAMMA)
      .label("Grid")
      .update("rna_userdef_theme_update");

  srna.add_float_array("marker_outline", 3, PROP_COLOR_GAMMA)
      .sdna("marker_outline")
      .label("Marker Outline")
      .description("Color of marker's outline")
      .update("rna_userdef_theme_update");

  srna.add_float_array("marker", 3, PROP_COLOR_GAMMA)
      .sdna("marker")
      .label("Marker")
      .description("Color of marker")
      .translation_context(BLT_I18NCONTEXT_ID_MOVIECLIP)
      .update("rna_userdef_theme_update");

  srna.add_float_array("active_marker", 3, PROP_COLOR_GAMMA)
      .sdna("act_marker")
      .label("Active Marker")
      .description("Color of active marker")
      .update("rna_userdef_theme_update");

  srna.add_float_array("selected_marker", 3, PROP_COLOR_GAMMA)
      .sdna("sel_marker")
      .label("Selected Marker")
      .description("Color of selected marker")
      .update("rna_userdef_theme_update");

  srna.add_float_array("disabled_marker", 3, PROP_COLOR_GAMMA)
      .sdna("dis_marker")
      .label("Disabled Marker")
      .description("Color of disabled marker")
      .update("rna_userdef_theme_update");

  srna.add_float_array("locked_marker", 3, PROP_COLOR_GAMMA)
      .sdna("lock_marker")
      .label("Locked Marker")
      .description("Color of locked marker")
      .update("rna_userdef_theme_update");

  srna.add_float_array("path_before", 3, PROP_COLOR_GAMMA)
      .sdna("path_before")
      .label("Path Before")
      .description("Color of path before current frame")
      .update("rna_userdef_theme_update");

  srna.add_float_array("path_after", 3, PROP_COLOR_GAMMA)
      .sdna("path_after")
      .label("Path After")
      .description("Color of path after current frame")
      .update("rna_userdef_theme_update");

  srna.add_float_array("path_keyframe_before", 3, PROP_COLOR_GAMMA)
      .label("Path Keyframe Before")
      .description("Color of keyframes on a path before current frame")
      .update("rna_userdef_update");

  srna.add_float_array("path_keyframe_after", 3, PROP_COLOR_GAMMA)
      .label("Path Keyframe After")
      .description("Color of keyframes on a path after current frame")
      .update("rna_userdef_update");

  srna.add_float_array("metadatabg", 3, PROP_COLOR_GAMMA)
      .sdna("metadatabg")
      .label("Metadata Background")
      .update("rna_userdef_theme_update");

  srna.add_float_array("metadatatext", 3, PROP_COLOR_GAMMA)
      .sdna("metadatatext")
      .label("Metadata Text")
      .update("rna_userdef_theme_update");
}

static void rna_def_userdef_theme_space_topbar(BlenderRNA *brna)
{
  /* space_topbar */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeTopBar");
  srna.sdna("ThemeSpace").label("Theme Top Bar").description("Theme settings for the Top Bar");

  rna_def_userdef_theme_spaces_main(srna);
}

static void rna_def_userdef_theme_space_statusbar(BlenderRNA *brna)
{
  /* space_statusbar */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeStatusBar");
  srna.sdna("ThemeSpace")
      .label("Theme Status Bar")
      .description("Theme settings for the Status Bar");

  rna_def_userdef_theme_spaces_main(srna);
}

static void rna_def_userdef_theme_space_spreadsheet(BlenderRNA *brna)
{
  /* space_spreadsheet */

  rna::StructBuilder srna = rna::add_struct(brna, "ThemeSpreadsheet");
  srna.sdna("ThemeSpace")
      .label("Theme Spreadsheet")
      .description("Theme settings for the Spreadsheet");

  srna.add_float_array("row_alternate", 4, PROP_COLOR_GAMMA)
      .label("Alternate Rows")
      .description("Overlay color on every other row")
      .update("rna_userdef_theme_update");

  rna_def_userdef_theme_spaces_main(srna);
}

static void rna_def_userdef_themes(BlenderRNA *brna)
{
  static const EnumPropertyItem active_theme_area[] = {
      {0, "USER_INTERFACE", ICON_WORKSPACE, "User Interface", ""},
      {19, "STYLE", ICON_FONTPREVIEW, "Text Style", ""},
      {26, "REGIONS", ICON_NONE, "Regions", ""},
      {25, "COMMON", ICON_NONE, "Common", ""},
      {1, "VIEW_3D", ICON_VIEW3D, "3D Viewport", ""},
      {4, "DOPESHEET_EDITOR", ICON_ACTION, "Dope Sheet/Timeline", ""},
      {16, "FILE_BROWSER", ICON_FILEBROWSER, "File/Asset Browser", ""},
      {3, "GRAPH_EDITOR", ICON_GRAPH, "Graph Editor/Drivers", ""},
      {6, "IMAGE_EDITOR", ICON_IMAGE, "Image/UV Editor", ""},
      {15, "INFO", ICON_INFO, "Info", ""},
      {20, "CLIP_EDITOR", ICON_TRACKER, "Movie Clip Editor", ""},
      {9, "NODE_EDITOR", ICON_NODETREE, "Node Editor", ""},
      {5, "NLA_EDITOR", ICON_NLA, "Nonlinear Animation", ""},
      {12, "OUTLINER", ICON_OUTLINER, "Outliner", ""},
      {14, "PREFERENCES", ICON_PREFERENCES, "Preferences", ""},
      {11, "PROPERTIES", ICON_PROPERTIES, "Properties", ""},
      {17, "CONSOLE", ICON_CONSOLE, "Python Console", ""},
      {23, "SPREADSHEET", ICON_SPREADSHEET, "Spreadsheet"},
      {22, "STATUSBAR", ICON_STATUSBAR, "Status Bar", ""},
      {8, "TEXT_EDITOR", ICON_TEXT, "Text Editor", ""},
      {21, "TOPBAR", ICON_TOPBAR, "Top Bar", ""},
      {7, "SEQUENCE_EDITOR", ICON_SEQUENCE, "Video Sequencer", ""},
      {18, "BONE_COLOR_SETS", ICON_COLOR, "Bone Color Sets", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "Theme");
  srna.sdna("bTheme").label("Theme").description("User interface styling and color settings");

  srna.add_string("name")
      .label("Name")
      .description("Name of the theme")
      .funcs(nullptr, nullptr, "rna_Theme_name_set")
      .name_property()
      /* XXX: for now putting this in presets is silly - its just Default */
      .skip_save();

  srna.add_string("filepath", PROP_FILEPATH)
      .sdna("filepath")
      .label("File Path")
      .description("The path to the preset loaded into this theme (if any)")
      /* Don't store in presets. */
      .skip_save()
      .update("rna_userdef_update");

  srna.add_enum("theme_area")
      .sdna("active_theme_area")
      .skip_save()
      .items(active_theme_area)
      .label("Active Theme Area");

  srna.add_pointer("user_interface")
      .never_null()
      .sdna("tui")
      .struct_type("ThemeUserInterface")
      .label("User Interface");

  srna.add_pointer("regions")
      .never_null()
      .struct_type("ThemeRegions")
      .label("Regions")
      .description("Theme properties for common editor regions");

  srna.add_pointer("common")
      .never_null()
      .struct_type("ThemeCommon")
      .label("Common")
      .description("Theme properties shared by different editors");

  /* Space Types */
  srna.add_pointer("view_3d")
      .never_null()
      .sdna("space_view3d")
      .struct_type("ThemeView3D")
      .label("3D Viewport");

  srna.add_pointer("graph_editor")
      .never_null()
      .sdna("space_graph")
      .struct_type("ThemeGraphEditor")
      .label("Graph Editor");

  srna.add_pointer("file_browser")
      .never_null()
      .sdna("space_file")
      .struct_type("ThemeFileBrowser")
      .label("File Browser");

  srna.add_pointer("nla_editor")
      .never_null()
      .sdna("space_nla")
      .struct_type("ThemeNLAEditor")
      .label("Nonlinear Animation");

  srna.add_pointer("dopesheet_editor")
      .never_null()
      .sdna("space_action")
      .struct_type("ThemeDopeSheet")
      .label("Dope Sheet");

  srna.add_pointer("image_editor")
      .never_null()
      .sdna("space_image")
      .struct_type("ThemeImageEditor")
      .label("Image Editor");

  srna.add_pointer("sequence_editor")
      .never_null()
      .sdna("space_sequencer")
      .struct_type("ThemeSequenceEditor")
      .label("Sequence Editor");

  srna.add_pointer("properties")
      .never_null()
      .sdna("space_properties")
      .struct_type("ThemeProperties")
      .label("Properties");

  srna.add_pointer("text_editor")
      .never_null()
      .sdna("space_text")
      .struct_type("ThemeTextEditor")
      .label("Text Editor");

  srna.add_pointer("node_editor")
      .never_null()
      .sdna("space_node")
      .struct_type("ThemeNodeEditor")
      .label("Node Editor");

  srna.add_pointer("outliner")
      .never_null()
      .sdna("space_outliner")
      .struct_type("ThemeOutliner")
      .label("Outliner");

  srna.add_pointer("info").never_null().sdna("space_info").struct_type("ThemeInfo").label("Info");

  srna.add_pointer("preferences")
      .never_null()
      .sdna("space_preferences")
      .struct_type("ThemePreferences")
      .label("Preferences");

  srna.add_pointer("console")
      .never_null()
      .sdna("space_console")
      .struct_type("ThemeConsole")
      .label("Console");

  srna.add_pointer("clip_editor")
      .never_null()
      .sdna("space_clip")
      .struct_type("ThemeClipEditor")
      .label("Clip Editor");

  srna.add_pointer("topbar")
      .never_null()
      .sdna("space_topbar")
      .struct_type("ThemeTopBar")
      .label("Top Bar");

  srna.add_pointer("statusbar")
      .never_null()
      .sdna("space_statusbar")
      .struct_type("ThemeStatusBar")
      .label("Status Bar");

  srna.add_pointer("spreadsheet")
      .never_null()
      .sdna("space_spreadsheet")
      .struct_type("ThemeSpreadsheet")
      .label("Spreadsheet");
  /* end space types */

  srna.add_collection("bone_color_sets")
      .never_null()
      .sdna("tarm", "")
      .struct_type("ThemeBoneColorSet")
      .label("Bone Color Sets");

  srna.add_collection("collection_color")
      .never_null()
      .sdna("collection_color", "")
      .struct_type("ThemeCollectionColor")
      .label("Collection Color");

  srna.add_collection("strip_color")
      .never_null()
      .sdna("strip_color", "")
      .struct_type("ThemeStripColor")
      .label("Strip Color");
}

static void rna_def_userdef_addon(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "Addon");
  srna.sdna("bAddon").label("Add-on").description("Python add-ons to be loaded automatically");

  srna.add_string("module")
      .label("Module")
      .description("Module name")
      .funcs(nullptr, nullptr, "rna_Addon_module_set")
      .name_property();

  /* Collection active property */
  srna.add_pointer("preferences")
      .struct_type("AddonPreferences")
      .funcs("rna_Addon_preferences_get");
}

static void rna_def_userdef_studiolights(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "StudioLights");
  srna.sdna("UserDef").label("Studio Lights").description("Collection of studio lights");

  rna::FunctionBuilder func = srna.add_function("load", "rna_StudioLights_load");
  func.description("Load studiolight from file");
  func.add_string("path")
      .label("File Path")
      .description("File path where the studio light file can be found")
      .required();
  func.add_enum("type")
      .label("Type")
      .description("The type for the new studio light")
      .items(rna_enum_studio_light_type_items)
      .default_value(STUDIOLIGHT_TYPE_WORLD)
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT)
      .required();
  func.add_pointer("studio_light")
      .struct_type("StudioLight")
      .label("")
      .description("Newly created StudioLight")
      .function_return();

  func = srna.add_function("new", "rna_StudioLights_new");
  func.description("Create studiolight from default lighting");
  func.add_string("path")
      .label("Path")
      .description("Path to the file that will contain the lighting info (without extension)")
      .required();
  func.add_pointer("studio_light")
      .struct_type("StudioLight")
      .label("")
      .description("Newly created StudioLight")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_StudioLights_remove");
  func.description("Remove a studio light");
  func.add_pointer("studio_light")
      .struct_type("StudioLight")
      .label("")
      .description("The studio light to remove")
      .never_null()
      .required();

  func = srna.add_function("refresh", "rna_StudioLights_refresh");
  func.description("Refresh Studio Lights from disk");
}

static void rna_def_userdef_studiolight(BlenderRNA *brna)
{
  RNA_define_verify_sdna(false);
  rna::StructBuilder srna = rna::add_struct(brna, "StudioLight");
  srna.label("Studio Light").description("Studio light");

  srna.add_int("index").funcs("rna_UserDef_studiolight_index_get").editable(false).label("Index");

  srna.add_bool("is_user_defined")
      .funcs("rna_UserDef_studiolight_is_user_defined_get")
      .editable(false)
      .label("User Defined");

  srna.add_bool("has_specular_highlight_pass")
      .funcs("rna_UserDef_studiolight_has_specular_highlight_pass_get")
      .editable(false)
      .label("Has Specular Highlight")
      .description("Studio light image file has separate \"diffuse\" and \"specular\" passes");

  srna.add_enum("type")
      .items(rna_enum_studio_light_type_items)
      .funcs("rna_UserDef_studiolight_type_get")
      .editable(false)
      .label("Type")
      .translation_context(BLT_I18NCONTEXT_ID_LIGHT);

  srna.add_string("name")
      .funcs("rna_UserDef_studiolight_name_get", "rna_UserDef_studiolight_name_length")
      .label("Name")
      .editable(false)
      .name_property();

  srna.add_string("path", PROP_DIRPATH)
      .funcs("rna_UserDef_studiolight_path_get", "rna_UserDef_studiolight_path_length")
      .label("Path")
      .editable(false);

  srna.add_collection("solid_lights")
      .sdna("light_param", "")
      .struct_type("UserSolidLight")
      .funcs("rna_UserDef_studiolight_solid_lights_begin",
             "rna_iterator_array_next",
             "rna_iterator_array_end",
             "rna_iterator_array_get",
             "rna_UserDef_studiolight_solid_lights_length")
      .label("Solid Lights")
      .description("Lights used to display objects in solid draw mode")
      .editable(false);

  srna.add_float_array("light_ambient", 3, PROP_COLOR)
      .funcs("rna_UserDef_studiolight_light_ambient_get")
      .label("Ambient Color")
      .description("Color of the ambient light that uniformly lit the scene")
      .editable(false);

  RNA_define_verify_sdna(true);
}

static void rna_def_userdef_pathcompare(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PathCompare");
  srna.sdna("bPathCompare").label("Path Compare").description("Match paths against this value");

  srna.add_string("path", PROP_DIRPATH)
      .label("Path")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .name_property();

  srna.add_bool("use_glob")
      .sdna("flag", USER_PATHCMP_GLOB)
      .label("Use Wildcard")
      .description("Enable wildcard globbing");
}

static void rna_def_userdef_addon_pref(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "AddonPreferences");
  srna.label("Add-on Preferences")
      .sdna("bAddon") /* WARNING: only a bAddon during registration */
      .refine_func("rna_AddonPref_refine")
      .register_funcs("rna_AddonPref_register", "rna_AddonPref_unregister", nullptr)
      .system_idprops_func("rna_AddonPref_idprops")
      .no_datablock_idproperties(); /* Mandatory! */

  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_DISABLE;

  /* registration */
  RNA_define_verify_sdna(false);
  srna.add_string("bl_idname").sdna("module").registerable();
  RNA_define_verify_sdna(true);

  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_ENABLE;
}

static void rna_def_userdef_dothemes(BlenderRNA *brna)
{

  rna_def_userdef_theme_ui_style(brna);
  rna_def_userdef_theme_ui(brna);
  rna_def_userdef_theme_regions(brna);
  rna_def_userdef_theme_common(brna);

  rna_def_userdef_theme_space_generic(brna);
  rna_def_userdef_theme_space_gradient(brna);

  rna_def_userdef_theme_space_view3d(brna);
  rna_def_userdef_theme_space_graph(brna);
  rna_def_userdef_theme_space_file(brna);
  rna_def_userdef_theme_space_nla(brna);
  rna_def_userdef_theme_space_action(brna);
  rna_def_userdef_theme_space_image(brna);
  rna_def_userdef_theme_space_seq(brna);
  rna_def_userdef_theme_space_buts(brna);
  rna_def_userdef_theme_space_text(brna);
  rna_def_userdef_theme_space_node(brna);
  rna_def_userdef_theme_space_outliner(brna);
  rna_def_userdef_theme_space_info(brna);
  rna_def_userdef_theme_space_userpref(brna);
  rna_def_userdef_theme_space_console(brna);
  rna_def_userdef_theme_space_clip(brna);
  rna_def_userdef_theme_space_topbar(brna);
  rna_def_userdef_theme_space_statusbar(brna);
  rna_def_userdef_theme_space_spreadsheet(brna);
  rna_def_userdef_theme_colorset(brna);
  rna_def_userdef_theme_collection_color(brna);
  rna_def_userdef_theme_strip_color(brna);
  rna_def_userdef_themes(brna);
}

static void rna_def_userdef_solidlight(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UserSolidLight");
  srna.sdna("SolidLight")
      .label("Solid Light")
      .description("Light used for Studio lighting in solid shading mode");

  srna.add_bool("use")
      .sdna("flag", 1)
      .default_value(true)
      .label("Enabled")
      .description("Enable this light in solid shading mode")
      .update("rna_UserDef_viewport_lights_update");

  srna.add_float("smooth", PROP_FACTOR)
      .sdna("smooth")
      .default_value(0.5f)
      .range(0.0f, 1.0f)
      .label("Smooth")
      .description("Smooth the lighting from this light")
      .translation_context(BLT_I18NCONTEXT_OPERATOR_DEFAULT)
      .update("rna_UserDef_viewport_lights_update");

  srna.add_float_array("direction", 3, PROP_DIRECTION)
      .sdna("vec")
      .label("Direction")
      .description("Direction that the light is shining")
      .update("rna_UserDef_viewport_lights_update");

  srna.add_float_array("specular_color", 3, PROP_COLOR)
      .sdna("spec")
      .label("Specular Color")
      .description("Color of the light's specular highlight")
      .update("rna_UserDef_viewport_lights_update");

  srna.add_float_array("diffuse_color", 3, PROP_COLOR)
      .sdna("col")
      .label("Diffuse Color")
      .description("Color of the light's diffuse highlight")
      .update("rna_UserDef_viewport_lights_update");
}

static void rna_def_userdef_walk_navigation(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "WalkNavigation");
  srna.sdna("WalkNavigation").label("Walk Navigation").description("Walk navigation settings");

  srna.add_float("mouse_speed")
      .range(0.01f, 10.0f)
      .label("Mouse Sensitivity")
      .description("Speed factor for when looking around, high values mean faster mouse movement");

  srna.add_float("walk_speed", PROP_VELOCITY)
      .range(0.01f, 100.0f)
      .label("Walk Speed")
      .description("Base speed for walking and flying");

  srna.add_float("walk_speed_factor")
      .range(0.01f, 10.0f)
      .label("Speed Factor")
      .description("Multiplication factor when using the fast or slow modifiers");

  srna.add_float("view_height", PropertySubType(PROP_UNIT_LENGTH))
      .soft_range(0.1f, 10.0f)
      .step(0.1)
      .precision(2)
      .range(0.0f, 1000.0f)
      .label("View Height")
      .description("View distance from the floor when walking");

  srna.add_float("jump_height", PropertySubType(PROP_UNIT_LENGTH))
      .soft_range(0.1f, 10.0f)
      .step(0.1)
      .precision(2)
      .range(0.1f, 100.0f)
      .label("Jump Height")
      .description("Maximum height of a jump");

  srna.add_float("teleport_time")
      .range(0.0f, 10.0f)
      .label("Teleport Duration")
      .description("Interval of time warp when teleporting in navigation mode");

  srna.add_bool("use_gravity")
      .sdna("flag", USER_WALK_GRAVITY)
      .label("Gravity")
      .description("Walk with gravity, or free navigate");

  srna.add_bool("use_mouse_reverse")
      .sdna("flag", USER_WALK_MOUSE_REVERSE)
      .label("Reverse Mouse")
      .description("Reverse the vertical movement of the mouse");
}

static void rna_def_userdef_xr_navigation(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "XrNavigation");
  srna.sdna("XrNavigation").label("VR Navigation").description("VR navigation settings");

  srna.add_float("vignette_intensity", PROP_PERCENTAGE)
      .range(0, 100.0)
      .step(1000)
      .precision(0)
      .label("Vignette Intensity")
      .description("Intensity of vignette that appears when moving");

  srna.add_float("turn_speed", PROP_ANGLE)
      .range(0, FLT_MAX)
      .step(1000)
      .precision(0)
      .label("Turn Speed")
      .description("Turn speed in degrees per second");

  srna.add_float("turn_amount", PROP_ANGLE)
      .range(0, DEG2RAD(360))
      .step(1000)
      .precision(0)
      .label("Turn Amount")
      .description("Amount in degrees per turn when using snap turn");

  srna.add_bool("snap_turn")
      .sdna("flag", USER_XR_NAV_SNAP_TURN)
      .label("Snap Turn")
      .description("Instantly rotates the camera by a fixed angle instead of smoothly turning");

  srna.add_bool("invert_rotation")
      .sdna("flag", USER_XR_NAV_INVERT_ROTATION)
      .label("Invert Rotation")
      .description("Reverses the direction of rotation input");
}

static void rna_def_userdef_view(BlenderRNA *brna)
{
  static const EnumPropertyItem timecode_styles[] = {
      {USER_TIMECODE_MINIMAL,
       "MINIMAL",
       0,
       "Minimal Info",
       "Most compact representation, uses '+' as separator for sub-second frame numbers, "
       "with left and right truncation of the timecode as necessary"},
      {USER_TIMECODE_SMPTE_FULL,
       "SMPTE",
       0,
       "SMPTE (Full)",
       "Full SMPTE timecode (format is HH:MM:SS:FF)"},
      {USER_TIMECODE_SMPTE_MSF,
       "SMPTE_COMPACT",
       0,
       "SMPTE (Compact)",
       "SMPTE timecode showing minutes, seconds, and frames only - "
       "hours are also shown if necessary, but not by default"},
      {USER_TIMECODE_MILLISECONDS,
       "MILLISECONDS",
       0,
       "Compact with Decimals",
       "Similar to SMPTE (Compact), except that the decimal part of the second is shown instead "
       "of frames"},
      {USER_TIMECODE_SECONDS_ONLY,
       "SECONDS_ONLY",
       0,
       "Only Seconds",
       "Direct conversion of frame numbers to seconds"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem color_picker_types[] = {
      {USER_CP_CIRCLE_HSV,
       "CIRCLE_HSV",
       0,
       "Circle (HSV)",
       "A circular Hue/Saturation color wheel, with "
       "Value slider"},
      {USER_CP_CIRCLE_HSL,
       "CIRCLE_HSL",
       0,
       "Circle (HSL)",
       "A circular Hue/Saturation color wheel, with "
       "Lightness slider"},
      {USER_CP_SQUARE_SV,
       "SQUARE_SV",
       0,
       "Square (SV + H)",
       "A square showing Saturation/Value, with Hue slider"},
      {USER_CP_SQUARE_HS,
       "SQUARE_HS",
       0,
       "Square (HS + V)",
       "A square showing Hue/Saturation, with Value slider"},
      {USER_CP_SQUARE_HV,
       "SQUARE_HV",
       0,
       "Square (HV + S)",
       "A square showing Hue/Value, with Saturation slider"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem zoom_frame_modes[] = {
      {ZOOM_FRAME_MODE_KEEP_RANGE, "KEEP_RANGE", 0, "Keep Range", ""},
      {ZOOM_FRAME_MODE_SECONDS, "SECONDS", 0, "Seconds", ""},
      {ZOOM_FRAME_MODE_KEYFRAMES, "KEYFRAMES", 0, "Keyframes", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem line_width[] = {
      {-1, "THIN", 0, "Thin", "Thinner lines than the default"},
      {0, "AUTO", 0, "Default", "Automatic line width based on UI scale"},
      {1, "THICK", 0, "Thick", "Thicker lines than the default"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem render_display_types[] = {
      {USER_RENDER_DISPLAY_NONE,
       "NONE",
       0,
       "Keep User Interface",
       "Images are rendered without changing the user interface"},
      {USER_RENDER_DISPLAY_SCREEN,
       "SCREEN",
       0,
       "Maximized Area",
       "Images are rendered in a maximized Image Editor"},
      {USER_RENDER_DISPLAY_AREA,
       "AREA",
       0,
       "Image Editor",
       "Images are rendered in an Image Editor"},
      {USER_RENDER_DISPLAY_WINDOW,
       "WINDOW",
       0,
       "New Window",
       "Images are rendered in a new window"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  static const EnumPropertyItem temp_space_display_types[] = {
      {USER_TEMP_SPACE_DISPLAY_FULLSCREEN,
       "SCREEN", /* Could be FULLSCREEN, but keeping it consistent with render_display_types */
       0,
       "Maximized Area",
       "Open the temporary editor in a maximized screen"},
      {USER_TEMP_SPACE_DISPLAY_WINDOW,
       "WINDOW",
       0,
       "New Window",
       "Open the temporary editor in a new window"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesView");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("View & Controls")
      .description("Preferences related to viewing data");

  /* View. */
  srna.add_float("ui_scale")
      .label("UI Scale")
      .description("Changes the size of the fonts and widgets in the interface")
      .range(0.5f, 6.0f)
      .soft_range(0.5f, 3.0f)
      .step(1)
      .precision(2)
      .update("rna_userdef_gpu_and_text_update");

  srna.add_int("border_width")
      .label("Border Width")
      .description("Size of the padding around each editor.")
      .range(1.0f, 10.0f)
      .update("rna_userdef_gpu_update");

  srna.add_enum("ui_line_width")
      .items(line_width)
      .label("UI Line Width")
      .description("Changes the thickness of widget outlines, lines and dots in the interface")
      .update("rna_userdef_gpu_update");

  /* display */
  srna.add_bool("show_tooltips")
      .sdna("flag", USER_TOOLTIPS)
      .label("Tooltips")
      .description("Display tooltips (when disabled, hold Alt then hover to force display)");

  srna.add_bool("show_tooltips_python")
      .sdna("flag", USER_TOOLTIPS_PYTHON)
      .label("Python Tooltips")
      .description("Show Python references in tooltips");

  srna.add_bool("show_developer_ui")
      .sdna("flag", USER_DEVELOPER_UI)
      .label("Developer Extras")
      .description("Display advanced settings and tools for developers")
      .update("rna_userdef_update");

  srna.add_bool("show_area_handle")
      .sdna("uiflag", USER_AREA_CORNER_HANDLE)
      .label("Corner Handles")
      .description("Show visible area maintenance corner handles")
      .update("rna_userdef_gpu_update");

  srna.add_bool("show_number_arrows")
      .sdna("uiflag2", USER_ALWAYS_SHOW_NUMBER_ARROWS)
      .label("Show Numeric Input Arrows")
      .description("Display arrows in numeric input fields for increasing or decreasing values")
      .update("rna_userdef_update");

  srna.add_bool("show_object_info")
      .sdna("uiflag", USER_DRAWVIEWINFO)
      .label("Display Object Info")
      .description(
          "Include the name of the active object and the current frame number in "
          "the text info overlay")
      .update("rna_userdef_update");

  srna.add_bool("show_view_name")
      .sdna("uiflag", USER_SHOW_VIEWPORTNAME)
      .label("Display View Name")
      .description("Include the name of the view orientation in the text info overlay")
      .update("rna_userdef_update");

  srna.add_bool("show_splash")
      .sdna_negative("uiflag", USER_SPLASH_DISABLE)
      .label("Show Splash")
      .description("Display splash screen on startup");

  srna.add_bool("show_playback_fps")
      .sdna("uiflag", USER_SHOW_FPS)
      .label("Display Playback Frame Rate (FPS)")
      .description(
          "Include the number of frames displayed per second in the text info "
          "overlay while animation is played back")
      .update("rna_userdef_update");

  srna.add_int("playback_fps_samples")
      .sdna("playback_fps_samples")
      /* NOTE(@ideasman42): this maximum is arbitrary, 5000 samples averages over the last 10
       * seconds for an animation playing back at 500fps, which seems like more than enough. */
      .range(0, 5000)
      .soft_range(0, 500)
      .label("FPS Average Samples")
      .description(
          "The number of frames to use for calculating FPS average. "
          "Zero to calculate this automatically, where the number of samples matches the target "
          "FPS.")
      .update("rna_userdef_update");

  srna.add_bool("use_fresnel_edit")
      .sdna("gpu_flag", USER_GPU_FLAG_FRESNEL_EDIT)
      .label("Edit Mode")
      .description(
          "Enable a fresnel effect on edit mesh overlays.\n"
          "It improves shape readability of very dense meshes, "
          "but increases eye fatigue when modeling lower poly")
      .update("rna_userdef_gpu_update");

  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_DISABLE;
  srna.add_bool("show_addons_enabled_only")
      .sdna("space_data.flag", USER_SPACEDATA_ADDONS_SHOW_ONLY_ENABLED)
      .label("Enabled Add-ons Only")
      .description("Only show enabled add-ons. Un-check to see all installed add-ons.");
  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_ENABLE;

  static const EnumPropertyItem factor_display_items[] = {
      {USER_FACTOR_AS_FACTOR, "FACTOR", 0, "Factor", "Display factors as values between 0 and 1"},
      {USER_FACTOR_AS_PERCENTAGE, "PERCENTAGE", 0, "Percentage", "Display factors as percentages"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("factor_display_type")
      .items(factor_display_items)
      .label("Factor Display Type")
      .description("How factor values are displayed")
      .update("rna_userdef_update");

  /* Weight Paint */

  srna.add_bool("use_weight_color_range")
      .sdna("flag", USER_CUSTOM_RANGE)
      .label("Use Weight Color Range")
      .description("Enable color range used for weight visualization in weight painting mode")
      .update("rna_UserDef_weight_color_update");

  srna.add_pointer("weight_color_range")
      .never_null()
      .sdna("coba_weight")
      .struct_type("ColorRamp")
      .label("Weight Color Range")
      .description("Color range used for weight visualization in weight painting mode")
      .update("rna_UserDef_weight_color_update");

  srna.add_bool("show_navigate_ui")
      .sdna("uiflag", USER_SHOW_GIZMO_NAVIGATE)
      .label("Navigation Controls")
      .description("Show navigation controls in 2D and 3D views which do not have scroll bars")
      .update("rna_userdef_gizmo_update");

  /* menus */
  srna.add_bool("use_mouse_over_open")
      .sdna("uiflag", USER_MENUOPENAUTO)
      .label("Open on Mouse Over")
      .description("Open menu buttons and pull-downs automatically when the mouse is hovering");

  srna.add_bool("menu_close_leave")
      .sdna("flag", USER_MENU_CLOSE_LEAVE)
      .label("Close Menu on Leave")
      .description("Close menus when the mouse is moved out of the region.");

  srna.add_int("open_toplevel_delay")
      .sdna("menuthreshold1")
      .range(1, 40)
      .label("Top Level Menu Open Delay")
      .description("Time delay in 1/10 seconds before automatically opening top level menus");

  srna.add_int("open_sublevel_delay")
      .sdna("menuthreshold2")
      .range(1, 40)
      .label("Sub Level Menu Open Delay")
      .description("Time delay in 1/10 seconds before automatically opening sub level menus");

  srna.add_enum("color_picker_type")
      .items(color_picker_types)
      .sdna("color_picker_type")
      .label("Color Picker Type")
      .description("Different styles of displaying the color picker widget")
      .update("rna_userdef_update");

  /* pie menus */
  srna.add_int("pie_initial_timeout")
      .range(0, 1000)
      .label("Recenter Timeout")
      .description(
          "Pie menus will use the initial mouse position as center for this amount of time "
          "(in 1/100ths of sec)");

  srna.add_int("pie_tap_timeout")
      .range(0, 1000)
      .label("Tap Key Timeout")
      .description(
          "Pie menu button held longer than this will dismiss menu on release "
          "(in 1/100ths of sec)");

  srna.add_int("pie_animation_timeout")
      .range(0, 1000)
      .label("Animation Timeout")
      .description("Time needed to fully animate the pie to unfolded state (in 1/100ths of sec)");

  srna.add_int("pie_menu_radius", PROP_PIXEL)
      .range(0, 1000)
      .label("Radius")
      .description("Pie menu size in pixels");

  srna.add_int("pie_menu_threshold", PROP_PIXEL)
      .range(0, 1000)
      .label("Threshold")
      .description("Distance from center needed before a selection can be made");

  srna.add_int("pie_menu_confirm", PROP_PIXEL)
      .range(0, 1000)
      .label("Confirm Threshold")
      .description("Distance threshold after which selection is made (zero to disable)");

  srna.add_bool("use_save_prompt")
      .sdna("uiflag", USER_SAVE_PROMPT)
      .label("Save Prompt")
      .description("Ask for confirmation when quitting with unsaved changes");

  srna.add_bool("show_column_layout")
      .sdna("uiflag", USER_PLAINMENUS)
      .label("Toolbox Column Layout")
      .description("Use a column layout for toolbox");

  srna.add_bool("use_filter_brushes_by_tool")
      .sdna("uiflag", USER_FILTER_BRUSHES_BY_TOOL)
      .label("Filter Brushes by Tool")
      .description(
          "Only show brushes applicable for the currently active tool in the "
          "asset shelf. Stored in the Preferences, which may have to be saved "
          "manually if Auto-Save Preferences is disabled")
      .update("rna_userdef_update");

  srna.add_enum("asset_access")
      .items(rna_enum_asset_access_items)
      .label("Asset Access")
      .description("Choose the visibility of online and offline assets")
      .update("rna_userdef_update");

  static const EnumPropertyItem header_align_items[] = {
      {0, "NONE", 0, "Keep Existing", "Keep existing header alignment"},
      {USER_HEADER_FROM_PREF, "TOP", 0, "Top", "Top aligned on load"},
      {USER_HEADER_FROM_PREF | USER_HEADER_BOTTOM,
       "BOTTOM",
       0,
       "Bottom",
       "Bottom align on load (except for property editors)"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  srna.add_enum("header_align")
      .items(header_align_items)
      .sdna_bitflag("uiflag")
      .default_value(0)
      .label("Header Position")
      .description("Default header position for new space-types")
      .update("rna_userdef_screen_update_header_default");

  srna.add_enum("render_display_type")
      .items(render_display_types)
      .label("Render Display Type")
      .description("Default location where rendered images will be displayed in");

  srna.add_enum("filebrowser_display_type")
      .items(temp_space_display_types)
      .label("File Browser Display Type")
      .description("Default location where the File Editor will be displayed in");

  srna.add_enum("preferences_display_type")
      .items(temp_space_display_types)
      .label("Preferences Display Type")
      .description("Default location where the Preferences will be displayed in");

  static const EnumPropertyItem text_hinting_items[] = {
      {0, "AUTO", 0, "Auto", ""},
      {USER_TEXT_HINTING_NONE, "NONE", 0, "None", ""},
      {USER_TEXT_HINTING_SLIGHT, "SLIGHT", 0, "Slight", ""},
      {USER_TEXT_HINTING_FULL, "FULL", 0, "Full", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  /* mini axis */
  static const EnumPropertyItem mini_axis_type_items[] = {
      {USER_MINI_AXIS_TYPE_NONE, "NONE", 0, "Off", ""},
      {USER_MINI_AXIS_TYPE_MINIMAL, "MINIMAL", 0, "Simple Axes", ""},
      {USER_MINI_AXIS_TYPE_GIZMO, "GIZMO", 0, "Interactive Navigation", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("mini_axis_type")
      .items(mini_axis_type_items)
      .label("Mini Axes Type")
      .description("Show small rotating 3D axes in the top right corner of the 3D viewport")
      .update("rna_userdef_gizmo_update");

  srna.add_int("mini_axis_size", PROP_PIXEL)
      .sdna("rvisize")
      .range(10, 64)
      .label("Mini Axes Size")
      .description("The axes icon's size")
      .update("rna_userdef_gizmo_update");

  srna.add_int("mini_axis_brightness")
      .sdna("rvibright")
      .range(0, 10)
      .label("Mini Axes Brightness")
      .description("Brightness of the icon")
      .update("rna_userdef_update");

  srna.add_int("smooth_view")
      .sdna("smooth_viewtx")
      .range(0, 1000)
      .label("Smooth View")
      .description("Time to animate the view in milliseconds, zero to disable");

  srna.add_float("rotation_angle")
      .sdna("pad_rot_angle")
      .range(0, 90)
      .label("Rotation Angle")
      .description("Rotation step for numerical pad keys (2 4 6 8)");

  /* 3D transform widget */
  srna.add_bool("show_gizmo")
      .sdna("gizmo_flag", USER_GIZMO_DRAW)
      .label("Gizmos")
      .description("Use transform gizmos by default")
      .update("rna_userdef_update");

  srna.add_int("gizmo_size", PROP_PIXEL)
      .sdna("gizmo_size")
      .range(10, 200)
      .label("Gizmo Size")
      .description("Diameter of the gizmo")
      .update("rna_userdef_update");

  srna.add_int("gizmo_size_navigate_v3d", PROP_PIXEL)
      .range(30, 200)
      .label("Navigate Gizmo Size")
      .description("The Navigate Gizmo size")
      .update("rna_userdef_gizmo_update");

  /* Lookdev */
  srna.add_int("lookdev_sphere_size", PROP_PIXEL)
      .sdna("lookdev_sphere_size")
      .range(50, 400)
      .label("Reference Sphere Size")
      .description("Diameter of the HDRI reference spheres")
      .update("rna_userdef_update");

  /* View2D Grid Displays */
  srna.add_int("view2d_grid_spacing_min", PROP_PIXEL)
      .sdna("v2d_min_gridsize")
      .range(1, 500) /* XXX: perhaps the lower range should only go down to 5? */
      .label("2D View Minimum Grid Spacing")
      .description("Minimum number of pixels between each gridline in 2D Viewports")
      .update("rna_userdef_update");

  /* TODO: add a setter for this, so that we can bump up the minimum size as necessary... */
  srna.add_enum("timecode_style")
      .items(timecode_styles)
      .sdna("timecode_style")
      .funcs(nullptr, "rna_userdef_timecode_style_set")
      .label("Timecode Style")
      .description("Format of timecode displayed when not displaying timing in terms of frames")
      .update("rna_userdef_update");

  srna.add_enum("view_frame_type")
      .items(zoom_frame_modes)
      .sdna("view_frame_type")
      .label("Zoom to Frame Type")
      .description("How zooming to frame focuses around current frame");

  srna.add_int("view_frame_keyframes")
      .range(1, 500)
      .label("Zoom Keyframes")
      .description("Keyframes around cursor that we zoom around");

  srna.add_float("view_frame_seconds", PROP_TIME)
      .range(0.0, 10000.0)
      .label("Zoom Seconds")
      .description("Seconds around cursor that we zoom around");

  /* Text. */

  srna.add_bool("use_text_antialiasing")
      .sdna_negative("text_render", USER_TEXT_DISABLE_AA)
      .label("Text Anti-Aliasing")
      .description("Smooth jagged edges of user interface text")
      .update("rna_userdef_text_update");

  srna.add_bool("use_text_render_subpixelaa")
      .sdna("text_render", USER_TEXT_RENDER_SUBPIXELAA)
      .label("Text Subpixel Anti-Aliasing")
      .description("Render text for optimal horizontal placement")
      .update("rna_userdef_text_update");

  srna.add_enum("text_hinting")
      .sdna_bitflag("text_render")
      .items(text_hinting_items)
      .label("Text Hinting")
      .description("Method for making user interface text render sharp")
      .update("rna_userdef_text_update");

  srna.add_string("font_path_ui", PROP_FILEPATH)
      .sdna("font_path_ui")
      .label("Interface Font")
      .description("Path to interface font")
      .update(NC_WINDOW, "rna_userdef_font_update");

  srna.add_string("font_path_ui_mono", PROP_FILEPATH)
      .sdna("font_path_ui_mono")
      .label("Monospaced Font")
      .description("Path to interface monospaced Font")
      .update(NC_WINDOW, "rna_userdef_font_update");

  /* Language. */

  srna.add_enum("language")
      /* Set this flag so scripts can access language information at run-time via
         `enum_items`. */
      .enum_no_context()
      .items(rna_enum_language_default_items)
#  ifdef WITH_INTERNATIONAL
      .funcs(nullptr, nullptr, "rna_lang_enum_properties_itemf")
#  else
      .funcs("rna_lang_enum_properties_get_no_international")
#  endif
      .label("Language")
      .description("Language used for translation")
      .update(NC_WINDOW, "rna_userdef_language_update");

  srna.add_bool("use_translate_tooltips")
      .sdna("transopts", USER_TR_TOOLTIPS)
      .label("Translate Tooltips")
      .description("Translate the descriptions when hovering UI elements (recommended)")
      .update("rna_userdef_translation_update");

  srna.add_bool("use_translate_interface")
      .sdna("transopts", USER_TR_IFACE)
      .label("Translate Interface")
      .description(
          "Translate all labels in menus, buttons and panels "
          "(note that this might make it hard to follow tutorials or the manual)")
      .update("rna_userdef_translation_update");

  srna.add_bool("use_translate_reports")
      .sdna("transopts", USER_TR_REPORTS)
      .label("Translate Reports")
      .description("Translate additional information, such as error messages")
      .update("rna_userdef_translation_update");

  srna.add_bool("use_translate_new_dataname")
      .sdna("transopts", USER_TR_NEWDATANAME)
      .label("Translate New Names")
      .description("Translate the names of new data-blocks (objects, materials...)")
      .update("rna_userdef_translation_update");

  srna.add_enum("date_format")
      .items(rna_enum_date_format_items)
      .funcs(nullptr, nullptr, "rna_userdef_date_format_itemf")
      .label("Date Format")
      .description("Format for displaying date strings")
      .update("rna_userdef_language_update");

  static const EnumPropertyItem rna_enum_time_format_items[] = {
      {int(date_string::TimeFormat::H24),
       "H24",
       0,
       "24-Hour (23:59)",
       "Time format: 24-hour clock with colon, eg: 23:59"},
      {int(date_string::TimeFormat::H12),
       "H12",
       0,
       "12-Hour (11:59 PM)",
       "Time format: 12-hour clock, eg: 11:59 PM"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("time_format")
      .items(rna_enum_time_format_items)
      .label("Time Format")
      .description("Format for displaying time strings")
      .update("rna_userdef_language_update");

  /* Status-bar. */

  srna.add_bool("show_statusbar_memory")
      .sdna("statusbar_flag", STATUSBAR_SHOW_MEMORY)
      .label("Show Memory")
      .description("Show Blender memory usage")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  srna.add_bool("show_statusbar_vram")
      .sdna("statusbar_flag", STATUSBAR_SHOW_VRAM)
      .label("Show VRAM")
      .description("Show GPU video memory usage")
      .editable_func("rna_show_statusbar_vram_editable")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  srna.add_bool("show_statusbar_version")
      .sdna("statusbar_flag", STATUSBAR_SHOW_VERSION)
      .label("Show Version")
      .description("Show Blender version string")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  srna.add_bool("show_statusbar_stats")
      .sdna("statusbar_flag", STATUSBAR_SHOW_STATS)
      .label("Show Statistics")
      .description("Show scene statistics")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  srna.add_bool("show_statusbar_scene_duration")
      .sdna("statusbar_flag", STATUSBAR_SHOW_SCENE_DURATION)
      .label("Show Scene Duration")
      .description("Show scene duration")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  srna.add_bool("show_extensions_updates")
      .sdna("statusbar_flag", STATUSBAR_SHOW_EXTENSIONS_UPDATES)
      .label("Extensions Updates")
      .description("Show Extensions Update Count")
      .update(NC_SPACE | ND_SPACE_INFO, "rna_userdef_update");

  /* Accessibility. */
  srna.add_bool("use_reduce_motion")
      .sdna("uiflag", USER_REDUCE_MOTION)
      .label("Reduce Motion")
      .description("Avoid animations and other motion effects in the interface")
      .update("rna_userdef_update");
}

static void rna_def_userdef_edit(BlenderRNA *brna)
{
  static const EnumPropertyItem auto_key_modes[] = {
      {AUTOKEY_MODE_NORMAL, "ADD_REPLACE_KEYS", 0, "Add/Replace", ""},
      {AUTOKEY_MODE_EDITKEYS, "REPLACE_KEYS", 0, "Replace", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem material_link_items[] = {
      {0,
       "OBDATA",
       0,
       "Object Data",
       "Toggle whether the material is linked to object data or the object block"},
      {USER_MAT_ON_OB,
       "OBJECT",
       0,
       "Object",
       "Toggle whether the material is linked to object data or the object block"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem object_align_items[] = {
      {0, "WORLD", 0, "World", "Align newly added objects to the world coordinate system"},
      {USER_ADD_VIEWALIGNED,
       "VIEW",
       0,
       "View",
       "Align newly added objects to the active 3D view orientation"},
      {USER_ADD_CURSORALIGNED,
       "CURSOR",
       0,
       "3D Cursor",
       "Align newly added objects to the 3D Cursor's rotation"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesEdit");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("Edit Methods")
      .description("Settings for interacting with Blender data");

  /* Edit Methods */

  srna.add_enum("material_link")
      .sdna_bitflag("flag")
      .items(material_link_items)
      .label("Material Link To")
      .description("Toggle whether the material is linked to object data or the object block");

  srna.add_enum("object_align")
      .sdna_bitflag("flag")
      .items(object_align_items)
      .label("Align Object To")
      .description("The default alignment for objects added from a 3D viewport menu");

  srna.add_bool("use_enter_edit_mode")
      .sdna("flag", USER_ADD_EDITMODE)
      .label("Enter Edit Mode")
      .description("Enter edit mode automatically after adding a new object");

  srna.add_float("collection_instance_empty_size")
      .range(0.001f, FLT_MAX)
      .label("Collection Instance Empty Size")
      .description("Display size of the empty when new collection instances are created");

  /* Text Editor */

  srna.add_bool("use_text_edit_auto_close")
      .sdna("text_flag", USER_TEXT_EDIT_AUTO_CLOSE)
      .label("Auto Close Character Pairs")
      .description("Automatically close relevant character pairs when typing in the text editor")
      .update(NC_SPACE | ND_SPACE_TEXT);

  /* Undo */

  srna.add_int("undo_steps")
      .sdna("undosteps")
      .range(0, 256)
      .funcs(nullptr, "rna_userdef_undo_steps_set")
      .label("Undo Steps")
      .description("Number of undo steps available (smaller values conserve memory)");

  srna.add_int("undo_memory_limit")
      .sdna("undomemory")
      .range(0, max_memory_in_megabytes_int())
      .label("Undo Memory Size")
      .description("Maximum memory usage in megabytes (0 means unlimited)");

  srna.add_bool("use_global_undo")
      .sdna("uiflag", USER_GLOBALUNDO)
      .label("Global Undo")
      .description(
          "Global undo works by keeping a full copy of the file itself in memory, "
          "so takes extra memory");

  /* auto keyframing */
  srna.add_bool("use_auto_keying")
      .sdna("autokey_mode", AUTOKEY_ON)
      .label("Auto Keying Enable")
      .description(
          "Automatic keyframe insertion for Objects and Bones "
          "(default setting used for new Scenes)");

  srna.add_enum("auto_keying_mode")
      .items(auto_key_modes)
      .funcs("rna_userdef_autokeymode_get", "rna_userdef_autokeymode_set")
      .label("Auto Keying Mode")
      .description(
          "Mode of automatic keyframe insertion for Objects and Bones "
          "(default setting used for new Scenes)");

  srna.add_bool("use_keyframe_insert_available")
      .sdna("keying_flag", AUTOKEY_FLAG_INSERTAVAILABLE)
      .label("Auto Keyframe Insert Available")
      .description("Insert Keyframes only for properties that are already animated");

  srna.add_bool("use_auto_keying_warning")
      .sdna_negative("keying_flag", AUTOKEY_FLAG_NOWARNING)
      .label("Show Auto Keying Warning")
      .description(
          "Show warning indicators when transforming objects and bones if auto keying is enabled");

  /* keyframing settings */
  srna.add_enum_flag("key_insert_channels")
      .sdna_bitflag("key_insert_channels")
      .items(rna_enum_key_insert_channels)
      .label("Default Key Channels")
      .description("Which channels to insert keys at when no keying set is active")
      .default_value(USER_ANIM_KEY_CHANNEL_LOCATION | USER_ANIM_KEY_CHANNEL_ROTATION |
                     USER_ANIM_KEY_CHANNEL_SCALE | USER_ANIM_KEY_CHANNEL_CUSTOM_PROPERTIES);

  srna.add_bool("use_auto_keyframe_insert_needed")
      .sdna("keying_flag", AUTOKEY_FLAG_INSERTNEEDED)
      .label("Autokey Insert Needed")
      .description("Auto-Keying will skip inserting keys that don't affect the animation");

  srna.add_bool("use_keyframe_insert_needed")
      .sdna("keying_flag", MANUALKEY_FLAG_INSERTNEEDED)
      .label("Keyframe Insert Needed")
      .description("When keying manually, skip inserting keys that don't affect the animation");

  srna.add_bool("use_visual_keying")
      .sdna("keying_flag", KEYING_FLAG_VISUALKEY)
      .label("Visual Keying")
      .description("Use Visual keying automatically for constrained objects");

  srna.add_bool("use_insertkey_xyz_to_rgb")
      .sdna("keying_flag", KEYING_FLAG_XYZ2RGB)
      .label("New F-Curve Colors - XYZ to RGB")
      .description(
          "Color for newly added transformation F-Curves (Location, Rotation, Scale) "
          "and also Color is based on the transform axis");

  srna.add_bool("use_anim_channel_group_colors")
      .sdna("animation_flag", USER_ANIM_SHOW_CHANNEL_GROUP_COLORS)
      .label("Channel Group Colors")
      .description(
          "Use animation channel group colors; generally this is used to show bone group colors")
      .update("rna_userdef_anim_update");

  srna.add_enum("fcurve_new_auto_smoothing")
      .items(rna_enum_fcurve_auto_smoothing_items)
      .sdna("auto_smoothing_new")
      .label("New Curve Smoothing Mode")
      .description("Auto Handle Smoothing mode used for newly added F-Curves");

  srna.add_enum("keyframe_new_interpolation_type")
      .items(rna_enum_beztriple_interpolation_mode_items)
      .sdna("ipo_new")
      .label("New Interpolation Type")
      .description(
          "Interpolation mode used for first keyframe on newly added F-Curves "
          "(subsequent keyframes take interpolation from preceding keyframe)")
      .translation_context(BLT_I18NCONTEXT_ID_ACTION);

  srna.add_enum("keyframe_new_handle_type")
      .items(rna_enum_keyframe_handle_type_items)
      .sdna("keyhandles_new")
      .default_value(HD_AUTO_ANIM)
      .label("New Handles Type")
      .description("Handle type for handles of new keyframes");

  /* frame numbers */
  srna.add_bool("use_negative_frames")
      .sdna_negative("flag", USER_NONEGFRAMES)
      .label("Allow Negative Frames")
      .description("Current frame number can be manually set to a negative value");

  /* fcurve opacity */
  srna.add_float("fcurve_unselected_alpha", PROP_FACTOR)
      .sdna("fcu_inactive_alpha")
      .range(0.001f, 1.0f)
      .label("Unselected F-Curve Opacity")
      .description(
          "The opacity of unselected F-Curves against the "
          "background of the Graph Editor")
      .update(NC_SPACE | ND_SPACE_GRAPH, "rna_userdef_update");

  /* FCurve keyframe visibility. */
  srna.add_bool("show_only_selected_curve_keyframes")
      .sdna("animation_flag", USER_ANIM_ONLY_SHOW_SELECTED_CURVE_KEYS)
      .label("Only Show Selected F-Curve Keyframes")
      .description("Only keyframes of selected F-Curves are visible and editable")
      .update(NC_SPACE | ND_SPACE_GRAPH, "rna_userdef_update");

  /* Graph Editor line drawing quality. */
  srna.add_bool("use_fcurve_high_quality_drawing")
      .sdna("animation_flag", USER_ANIM_HIGH_QUALITY_DRAWING)
      .label("F-Curve High Quality Drawing")
      .description("Draw F-Curves using Anti-Aliasing (disable for better performance)")
      .update(NC_SPACE | ND_SPACE_GRAPH, "rna_userdef_update");

  /* grease pencil */
  srna.add_int("grease_pencil_manhattan_distance", PROP_PIXEL)
      .sdna("gp_manhattandist")
      .range(0, 100)
      .label("Grease Pencil Manhattan Distance")
      .description("Pixels moved by mouse per axis when drawing stroke");

  srna.add_int("grease_pencil_euclidean_distance", PROP_PIXEL)
      .sdna("gp_euclideandist")
      .range(0, 100)
      .label("Grease Pencil Euclidean Distance")
      .description("Distance moved by mouse when drawing stroke to include");

  srna.add_int("grease_pencil_eraser_radius", PROP_PIXEL)
      .sdna("gp_eraser")
      .range(1, 500)
      .label("Grease Pencil Eraser Radius")
      .description("Radius of eraser 'brush'");

  srna.add_float_array("grease_pencil_default_color", 4, PROP_COLOR_GAMMA)
      .sdna("gpencil_new_layer_col")
      .label("Annotation Default Color")
      .description("Color of new annotation layers");

  /* sculpt and paint */

  srna.add_float_array("sculpt_paint_overlay_color", 3, PROP_COLOR_GAMMA)
      .sdna("sculpt_paint_overlay_col")
      .label("Sculpt/Paint Overlay Color")
      .description("Color of texture overlay");

  /* VSE */
  srna.add_bool("connect_strips_by_default")
      .sdna("sequencer_editor_flag", USER_SEQ_ED_CONNECT_STRIPS_BY_DEFAULT)
      .label("Connect Movie Strips by Default")
      .description("Connect newly added movie strips by default if they have multiple channels");

  srna.add_bool("clamp_strips_by_default")
      .sdna("sequencer_editor_flag", USER_SEQ_ED_CLAMP_STRIPS_BY_DEFAULT)
      .label("Clamp Strips by Default")
      .description(
          "When slipping or adjusting handles, clamp movement to the underlying content bounds by "
          "default to avoid producing extra hold frames or silence");

  srna.add_float("default_strip_length", PROP_TIME_ABSOLUTE)
      .sdna("sequencer_default_strip_length")
      .range(0.0f, 36000.0f)
      .soft_range(0.1f, 360.0f)
      .label("Default Strip Length")
      .description(
          "Duration of newly added strips that have no inherent length, such as color, text and "
          "image strips");

  /* duplication linking */
  srna.add_bool("use_duplicate_mesh")
      .sdna("dupflag", USER_DUP_MESH)
      .label("Duplicate Mesh")
      .description("Causes mesh data to be duplicated with the object");

  srna.add_bool("use_duplicate_surface")
      .sdna("dupflag", USER_DUP_SURF)
      .label("Duplicate Surface")
      .description("Causes surface data to be duplicated with the object");

  srna.add_bool("use_duplicate_curve")
      .sdna("dupflag", USER_DUP_CURVE)
      .label("Duplicate Curve")
      .description("Causes curve data to be duplicated with the object");

  srna.add_bool("use_duplicate_lattice")
      .sdna("dupflag", USER_DUP_LATTICE)
      .label("Duplicate Lattice")
      .description("Causes lattice data to be duplicated with the object");

  srna.add_bool("use_duplicate_text")
      .sdna("dupflag", USER_DUP_FONT)
      .label("Duplicate Text")
      .description("Causes text data to be duplicated with the object");

  srna.add_bool("use_duplicate_metaball")
      .sdna("dupflag", USER_DUP_MBALL)
      .label("Duplicate Metaball")
      .description("Causes metaball data to be duplicated with the object");

  srna.add_bool("use_duplicate_armature")
      .sdna("dupflag", USER_DUP_ARM)
      .label("Duplicate Armature")
      .description("Causes armature data to be duplicated with the object");

  srna.add_bool("use_duplicate_camera")
      .sdna("dupflag", USER_DUP_CAMERA)
      .label("Duplicate Camera")
      .description("Causes camera data to be duplicated with the object");

  srna.add_bool("use_duplicate_speaker")
      .sdna("dupflag", USER_DUP_SPEAKER)
      .label("Duplicate Speaker")
      .description("Causes speaker data to be duplicated with the object");

  srna.add_bool("use_duplicate_light")
      .sdna("dupflag", USER_DUP_LAMP)
      .label("Duplicate Light")
      .description("Causes light data to be duplicated with the object");

  srna.add_bool("use_duplicate_material")
      .sdna("dupflag", USER_DUP_MAT)
      .label("Duplicate Material")
      .description("Causes material data to be duplicated with the object");

  /* Not implemented, keep because this is useful functionality. */
#  if 0
  srna.add_bool("use_duplicate_texture")
      .sdna("dupflag", USER_DUP_TEX)
      .label("Duplicate Texture")
      .description("Causes texture data to be duplicated with the object");

  srna.add_bool("use_duplicate_fcurve")
      .sdna("dupflag", USER_DUP_FCURVE)
      .label("Duplicate F-Curve")
      .description("Causes F-Curve data to be duplicated with the object");
#  endif

  srna.add_bool("use_duplicate_action")
      .sdna("dupflag", USER_DUP_ACT)
      .label("Duplicate Action")
      .description("Causes actions to be duplicated with the data-blocks");

  srna.add_bool("use_duplicate_particle")
      .sdna("dupflag", USER_DUP_PSYS)
      .label("Duplicate Particle")
      .description("Causes particle systems to be duplicated with the object");

  srna.add_bool("use_duplicate_lightprobe")
      .sdna("dupflag", USER_DUP_LIGHTPROBE)
      .label("Duplicate Light Probe")
      .description("Causes light probe data to be duplicated with the object");

  srna.add_bool("use_duplicate_grease_pencil")
      .sdna("dupflag", USER_DUP_GPENCIL)
      .label("Duplicate Grease Pencil")
      .description("Causes Grease Pencil data to be duplicated with the object");

  srna.add_bool("use_duplicate_curves")
      .sdna("dupflag", USER_DUP_CURVES)
      .label("Duplicate Curves")
      .description("Causes curves data to be duplicated with the object");

  srna.add_bool("use_duplicate_pointcloud")
      .sdna("dupflag", USER_DUP_POINTCLOUD)
      .label("Duplicate Point Cloud")
      .description("Causes point cloud data to be duplicated with the object");

  srna.add_bool("use_duplicate_volume")
      .sdna("dupflag", USER_DUP_VOLUME)
      .label("Duplicate Volume")
      .description("Causes volume data to be duplicated with the object");

  srna.add_bool("use_duplicate_node_tree")
      .sdna("dupflag", USER_DUP_NTREE)
      .label("Duplicate Node Tree")
      .description("Make copies of node groups when duplicating nodes in the node editor");

  srna.add_bool("node_use_insert_offset")
      .sdna("uiflag", USER_NODE_AUTO_OFFSET)
      .label("Auto-offset")
      .description(
          "Automatically offset the following or previous nodes in a "
          "chain when inserting a new node");

  /* Currently only used for insert offset (aka auto-offset),
   * maybe also be useful for later stuff though. */
  srna.add_int("node_margin", PROP_PIXEL)
      .sdna("node_margin")
      .label("Auto-offset Margin")
      .description("Minimum distance between nodes for Auto-offsetting nodes")
      .update("rna_userdef_update");

  srna.add_int("node_preview_resolution", PROP_PIXEL)
      .sdna("node_preview_res")
      .range(50, 250)
      .label("Node Preview Resolution")
      .description(
          "Resolution used for Shader node previews (should be changed for "
          "performance convenience)")
      .update("rna_userdef_update");

  srna.add_int("noodle_curving")
      .sdna("noodle_curving")
      .range(0, 10)
      .label("Noodle Curving")
      .description("How sharply or smoothly noodle wires curve")
      .update("rna_userdef_update");

  /* cursor */
  srna.add_bool("use_cursor_lock_adjust")
      .sdna("uiflag", USER_LOCK_CURSOR_ADJUST)
      .label("Cursor Lock Adjust")
      .description(
          "Place the cursor without 'jumping' to the new location (when lock-to-cursor is used)");

  srna.add_bool("use_mouse_depth_cursor")
      .sdna("uiflag", USER_DEPTH_CURSOR)
      .label("Cursor Surface Project")
      .description("Use the surface depth for cursor placement");
}

static void rna_def_userdef_system(BlenderRNA *brna)
{
  rna::StructBuilder srna;

  static const EnumPropertyItem gl_texture_clamp_items[] = {
      {0, "CLAMP_OFF", 0, "Off", ""},
      {8192, "CLAMP_8192", 0, "8192", ""},
      {4096, "CLAMP_4096", 0, "4096", ""},
      {2048, "CLAMP_2048", 0, "2048", ""},
      {1024, "CLAMP_1024", 0, "1024", ""},
      {512, "CLAMP_512", 0, "512", ""},
      {256, "CLAMP_256", 0, "256", ""},
      {128, "CLAMP_128", 0, "128", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem anisotropic_items[] = {
      {1, "FILTER_0", 0, "Off", ""},
      {2, "FILTER_2", 0, "2" BLI_STR_UTF8_MULTIPLICATION_SIGN, ""},
      {4, "FILTER_4", 0, "4" BLI_STR_UTF8_MULTIPLICATION_SIGN, ""},
      {8, "FILTER_8", 0, "8" BLI_STR_UTF8_MULTIPLICATION_SIGN, ""},
      {16, "FILTER_16", 0, "16" BLI_STR_UTF8_MULTIPLICATION_SIGN, ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem audio_mixing_samples_items[] = {
      {256, "SAMPLES_256", 0, "256 Samples", "Set audio mixing buffer size to 256 samples"},
      {512, "SAMPLES_512", 0, "512 Samples", "Set audio mixing buffer size to 512 samples"},
      {1024, "SAMPLES_1024", 0, "1024 Samples", "Set audio mixing buffer size to 1024 samples"},
      {2048, "SAMPLES_2048", 0, "2048 Samples", "Set audio mixing buffer size to 2048 samples"},
      {4096, "SAMPLES_4096", 0, "4096 Samples", "Set audio mixing buffer size to 4096 samples"},
      {8192, "SAMPLES_8192", 0, "8192 Samples", "Set audio mixing buffer size to 8192 samples"},
      {16384,
       "SAMPLES_16384",
       0,
       "16384 Samples",
       "Set audio mixing buffer size to 16384 samples"},
      {32768,
       "SAMPLES_32768",
       0,
       "32768 Samples",
       "Set audio mixing buffer size to 32768 samples"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem audio_rate_items[] = {
#  if 0
    {8000, "RATE_8000", 0, "8 kHz", "Set audio sampling rate to 8000 samples per second"},
    {11025, "RATE_11025", 0, "11.025 kHz", "Set audio sampling rate to 11025 samples per second"},
    {16000, "RATE_16000", 0, "16 kHz", "Set audio sampling rate to 16000 samples per second"},
    {22050, "RATE_22050", 0, "22.05 kHz", "Set audio sampling rate to 22050 samples per second"},
    {32000, "RATE_32000", 0, "32 kHz", "Set audio sampling rate to 32000 samples per second"},
#  endif
      {44100, "RATE_44100", 0, "44.1 kHz", "Set audio sampling rate to 44100 samples per second"},
      {48000, "RATE_48000", 0, "48 kHz", "Set audio sampling rate to 48000 samples per second"},
#  if 0
    {88200, "RATE_88200", 0, "88.2 kHz", "Set audio sampling rate to 88200 samples per second"},
#  endif
      {96000, "RATE_96000", 0, "96 kHz", "Set audio sampling rate to 96000 samples per second"},
      {192000,
       "RATE_192000",
       0,
       "192 kHz",
       "Set audio sampling rate to 192000 samples per second"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem audio_format_items[] = {
      {0x01, "U8", 0, "8-bit Unsigned", "Set audio sample format to 8-bit unsigned integer"},
      {0x12, "S16", 0, "16-bit Signed", "Set audio sample format to 16-bit signed integer"},
      {0x13, "S24", 0, "24-bit Signed", "Set audio sample format to 24-bit signed integer"},
      {0x14, "S32", 0, "32-bit Signed", "Set audio sample format to 32-bit signed integer"},
      {0x24, "FLOAT", 0, "32-bit Float", "Set audio sample format to 32-bit float"},
      {0x28, "DOUBLE", 0, "64-bit Float", "Set audio sample format to 64-bit float"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem audio_channel_items[] = {
      {1, "MONO", 0, "Mono", "Set audio channels to mono"},
      {2, "STEREO", 0, "Stereo", "Set audio channels to stereo"},
      {4, "SURROUND4", 0, "4 Channels", "Set audio channels to 4 channels"},
      {6, "SURROUND51", 0, "5.1 Surround", "Set audio channels to 5.1 surround sound"},
      {8, "SURROUND71", 0, "7.1 Surround", "Set audio channels to 7.1 surround sound"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem seq_proxy_setup_options[] = {
      {USER_SEQ_PROXY_SETUP_MANUAL, "MANUAL", 0, "Manual", "Set up proxies manually"},
      {USER_SEQ_PROXY_SETUP_AUTOMATIC,
       "AUTOMATIC",
       0,
       "Automatic",
       "Build proxies for added movie and image strips in each preview size"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna = rna::add_struct(brna, "PreferencesSystem");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("System & OpenGL")
      .description("Graphics driver and operating system settings");

  /* UI settings. */

  srna.add_float("ui_scale")
      .editable(false)
      .sdna("scale_factor")
      .label("UI Scale")
      .description(
          "Size multiplier to use when displaying custom user interface elements, so that "
          "they are scaled correctly on screens with different DPI. This value is based "
          "on operating system DPI settings and Blender display scale.");

  srna.add_float("ui_line_width")
      .editable(false)
      .sdna("pixelsize")
      .label("UI Line Width")
      .description(
          "Suggested line thickness and point size in pixels, for add-ons displaying custom "
          "user interface elements, based on operating system settings and Blender UI scale");

  srna.add_int("dpi").editable(false);

  srna.add_float("pixel_size").editable(false).sdna("pixelsize");

  /* Memory */

  srna.add_int("memory_cache_limit")
      .sdna("memcachelimit")
      .range(0, max_memory_in_megabytes_int())
      .label("Memory Cache Limit")
      .description("Memory cache limit (in megabytes)")
      .update("rna_Userdef_memcache_update");

  /* Nodes. */

  srna.add_int("nodes_stack_limit")
      .range(1, INT32_MAX)
      .label("Nodes Stack Limit")
      .description(
          "Approximate maximum size of the call stack used by node group evaluation. "
          "For example, this corresponds to the number of allowed nested node "
          "groups. Setting this too high can result in crashes caused by "
          "running out of stack memory.")
      .update("rna_userdef_update");

  /* Sequencer proxy setup */

  srna.add_enum("sequencer_proxy_setup")
      .items(seq_proxy_setup_options)
      .sdna("sequencer_proxy_setup")
      .label("Proxy Setup")
      .description("When and how proxies are created");

  /* Video hardware acceleration */
  srna.add_bool("use_hardware_video_decoding")
      .sdna("gpu_flag", USER_GPU_FLAG_VIDEO_DECODING)
      .label("Hardware Video Decoding")
      .description(
          "Use the GPU to decode videos when supported. Videos that are already "
          "open are not affected");

  srna.add_enum("video_decoding_device")
      .sdna("video_decoding_device")
      .items(rna_enum_preference_video_decoding_device_items)
      .funcs(nullptr, nullptr, "rna_preference_video_decoding_device_itemf")
      .label("Video Decoding Device")
      .description(
          "Force a specific hardware device to decode videos with. Videos that "
          "are already open are not affected");

  srna.add_int("scrollback", PROP_UNSIGNED)
      .sdna("scrollback")
      .range(32, 32768)
      .label("Scrollback")
      .description("Maximum number of lines to store for the console buffer");

  /* OpenGL */

  /* Viewport anti-aliasing */
  srna.add_bool("use_overlay_smooth_wire")
      .sdna("gpu_flag", USER_GPU_FLAG_OVERLAY_SMOOTH_WIRE)
      .label("Overlay Smooth Wires")
      .description("Enable overlay smooth wires, reducing aliasing")
      .update("rna_userdef_gpu_update");

  srna.add_bool("use_edit_mode_smooth_wire")
      .sdna_negative("gpu_flag", USER_GPU_FLAG_NO_EDIT_MODE_SMOOTH_WIRE)
      .label("Edit Mode Smooth Wires")
      .description("Enable edit mode edge smoothing, reducing aliasing (requires restart)")
      .update("rna_userdef_gpu_update");

  srna.add_bool("use_rt_shadows")
      .sdna("gpu_flag", USER_GPU_FLAG_WORKBENCH_RT_SHADOWS)
      .label("Raytraced Shadows")
      .description(
          "Enable raytraced shadows. Requires Vulkan and a GPU with hardware raytracing support")
      .update("rna_userdef_gpu_update");

  srna.add_bool("use_region_overlap")
      .sdna("uiflag2", USER_REGION_OVERLAP)
      .label("Region Overlap")
      .description("Display tool/property regions over the main region")
      .update("rna_userdef_gpu_update");

  srna.add_bool("show_panel_tabs_compact")
      .sdna("uiflag2", USER_UIFLAG2_PANEL_TABS_COMPACT)
      .label("Compact Sidebar Tabs")
      .description("Display sidebar tabs in a compact size that shows icons when available")
      .update("rna_userdef_update_compact_tabs");

  srna.add_enum("viewport_aa")
      .items(rna_enum_userdef_viewport_aa_items)
      .label("Viewport Anti-Aliasing")
      .description("Method of anti-aliasing in 3d viewport")
      .animatable(false)
      .update("rna_userdef_update");

  srna.add_collection("solid_lights")
      .sdna("light_param", "")
      .struct_type("UserSolidLight")
      .label("Solid Lights")
      .description("Lights used to display objects in solid shading mode");

  srna.add_float_array("light_ambient", 3, PROP_COLOR)
      .sdna("light_ambient")
      .label("Ambient Color")
      .description("Color of the ambient light that uniformly lit the scene")
      .update("rna_UserDef_viewport_lights_update");

  srna.add_bool("use_studio_light_edit")
      .sdna("edit_studio_light", 1)
      .label("Edit Studio Light")
      .description("View the result of the studio light editor in the viewport")
      .update("rna_UserDef_viewport_lights_update");

  srna.add_float("gl_clip_alpha", PROP_FACTOR)
      .sdna("glalphaclip")
      .range(0.0f, 1.0f)
      .label("Clip Alpha")
      .description("Clip alpha below this threshold in the 3D textured view")
      .update("rna_userdef_update");

  /* Textures */

  srna.add_enum("anisotropic_filter")
      .sdna("anisotropic_filter")
      .items(anisotropic_items)
      .label("Anisotropic Filtering")
      .description("Quality of anisotropic filtering")
      .update("rna_userdef_anisotropic_update");

  srna.add_enum("gl_texture_limit")
      .sdna("glreslimit")
      .items(gl_texture_clamp_items)
      .label("GL Texture Limit")
      .description("Limit the texture size to save graphics memory")
      .update("rna_userdef_gl_texture_limit_update");

  srna.add_int("texture_time_out")
      .sdna("textimeout")
      .range(0, 3600)
      .label("Texture Time Out")
      .description(
          "Time since last access of a GL texture in seconds after which it is freed "
          "(set to 0 to keep textures allocated)");

  srna.add_int("texture_collection_rate")
      .sdna("texcollectrate")
      .range(1, 3600)
      .label("Texture Collection Rate")
      .description("Number of seconds between each run of the GL texture garbage collector");

  srna.add_int("vbo_time_out")
      .sdna("vbotimeout")
      .range(0, 3600)
      .label("VBO Time Out")
      .description(
          "Time since last access of a GL vertex buffer object in seconds after which it is freed "
          "(set to 0 to keep VBO allocated)");

  srna.add_int("vbo_collection_rate")
      .sdna("vbocollectrate")
      .range(1, 3600)
      .label("VBO Collection Rate")
      .description(
          "Number of seconds between each run of the GL vertex buffer object garbage collector");

  /* GPU subdivision evaluation. */

  srna.add_bool("use_gpu_subdivision")
      .sdna("gpu_flag", USER_GPU_FLAG_SUBDIVISION_EVALUATION)
      .label("GPU Subdivision")
      .description(
          "Enable GPU acceleration for evaluating the last subdivision surface "
          "modifiers in the stack")
      .update("rna_UserDef_subdivision_update");

  /* GPU backend selection */
  srna.add_enum("gpu_backend")
      .sdna("gpu_backend")
      .items(rna_enum_preference_gpu_backend_items)
      .funcs(nullptr, nullptr, "rna_preference_gpu_backend_itemf")
      .label("GPU Backend")
      .description("GPU backend to use (requires restarting Blender for changes to take effect)");

  srna.add_enum("gpu_preferred_device")
      .items(rna_enum_preference_gpu_preferred_device_items)
      .funcs("rna_preference_gpu_preferred_device_get",
             "rna_preference_gpu_preferred_device_set",
             "rna_preference_gpu_preferred_device_itemf")
      .default_value(0)
      .label("Device")
      .description(
          "Preferred device to select during detection (requires restarting "
          "Blender for changes to take effect)");

  srna.add_int("gpu_shader_workers")
      .range(0, 32)
      .label("Shader Compilation Workers")
      .description(
          "Number of shader compilation threads or subprocesses, "
          "clamped at the max threads supported by the CPU "
          "(requires restarting Blender for changes to take effect). "
          "A higher number increases the RAM usage while reducing "
          "compilation time. A value of 0 will use automatic configuration. "
          "(OpenGL only)");

  static const EnumPropertyItem shader_compilation_method_items[] = {
      {USER_SHADER_COMPILE_THREAD, "THREAD", 0, "Thread", "Use threads for compiling shaders"},
      {USER_SHADER_COMPILE_SUBPROCESS,
       "SUBPROCESS",
       0,
       "Subprocess",
       "Use subprocesses for compiling shaders"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("shader_compilation_method")
      .items(shader_compilation_method_items)
      .label("Shader Compilation Method")
      .description(
          "Compilation method used for compiling shaders in parallel. "
          "Subprocess requires a lot more RAM for each worker "
          "but might compile shaders faster on some systems. "
          "Requires restarting Blender for changes to take effect. "
          "(OpenGL only)");

  /* Network. */

  srna.add_bool("use_online_access")
      .sdna("flag", USER_INTERNET_ALLOW)
      .funcs(nullptr, "rna_userdef_use_online_access_set")
      .label("Allow Online Access")
      .description(
          "Allow Blender to access the internet. Add-ons that follow this "
          "setting will only connect to the internet if enabled. However, "
          "Blender cannot prevent third-party add-ons from violating this rule.")
      .editable_func("rna_userdef_use_online_access_editable")
      .update("rna_userdef_update");

  srna.add_int("network_timeout", PROP_UNSIGNED)
      .sdna("network_timeout")
      .default_value(10)
      .label("Network Timeout")
      .description(
          "The time in seconds to wait for online operations before a connection may "
          "fail with a time-out error. Zero uses the systems default.");

  srna.add_int("network_connection_limit", PROP_UNSIGNED)
      .sdna("network_connection_limit")
      .default_value(5)
      .label("Network Connection Limit")
      .description(
          "Limit the number of simultaneous internet connections online operations may make at "
          "once. "
          "Zero disables the limit.");

  /* Audio */

  srna.add_enum("audio_mixing_buffer")
      .sdna("mixbufsize")
      .items(audio_mixing_samples_items)
      .label("Audio Mixing Buffer")
      .description("Number of samples used by the audio mixing buffer")
      .context_update()
      .update("rna_UserDef_audio_update");

  srna.add_enum("audio_device")
      .sdna("audiodevice")
      .items(audio_device_items)
      .funcs(nullptr, nullptr, "rna_userdef_audio_device_itemf")
      .label("Audio Device")
      .description("Audio output device")
      .context_update()
      .update("rna_UserDef_audio_update");

  srna.add_enum("audio_sample_rate")
      .sdna("audiorate")
      .items(audio_rate_items)
      .label("Audio Sample Rate")
      .description("Audio sample rate")
      .context_update()
      .update("rna_UserDef_audio_update");

  srna.add_enum("audio_sample_format")
      .sdna("audioformat")
      .items(audio_format_items)
      .label("Audio Sample Format")
      .description("Audio sample format")
      .context_update()
      .update("rna_UserDef_audio_update");

  srna.add_enum("audio_channels")
      .sdna("audiochannels")
      .items(audio_channel_items)
      .label("Audio Channels")
      .description("Audio channel count")
      .context_update()
      .update("rna_UserDef_audio_update");

#  ifdef WITH_CYCLES
  srna.add_int("legacy_compute_device_type")
      .sdna("compute_device_type")
      .editable(false)
      .hidden()
      .label("Legacy Compute Device Type")
      .description("For backwards compatibility only");
#  endif

  /* Registration and Unregistration */

  srna.add_bool("register_all_users")
      .sdna("uiflag", USER_REGISTER_ALL_USERS)
      .label("Register for All Users")
      .description(
          "Make this Blender version open blend files for all users. Requires elevated "
          "privileges.");

  srna.add_bool("is_microsoft_store_install")
      .label("Is Microsoft Store Install")
      .description("Whether this blender installation is a sandboxed Microsoft Store version")
      .funcs("rna_userdef_is_microsoft_store_install_get")
      .editable(false);
}

static void rna_def_userdef_input(BlenderRNA *brna)
{
  rna::StructBuilder srna;

  static const EnumPropertyItem view_rotation_items[] = {
      {0, "TURNTABLE", 0, "Turntable", "Turntable keeps the Z-axis upright while orbiting"},
      {USER_TRACKBALL,
       "TRACKBALL",
       0,
       "Trackball",
       "Trackball allows you to tumble your view at any angle"},
      {0, nullptr, 0, nullptr, nullptr},
  };

#  ifdef WITH_INPUT_NDOF
  static const EnumPropertyItem ndof_view_navigation_items[] = {
      {NDOF_NAVIGATION_MODE_OBJECT,
       "OBJECT",
       0,
       "Object",
       "This mode is like reaching into the screen and holding the model in your hand. "
       "Push the 3D Mouse cap left, and the model moves left. Push right and the model "
       "moves right"},
      {NDOF_NAVIGATION_MODE_FLY,
       "FLY",
       0,
       "Fly",
       "Enables using the 3D Mouse as if it is a camera. "
       "Push into the scene and the camera moves forward into the scene. "
       "You are entering the scene as if flying around in it. "
       "This also inverts pan & zoom for 2D views"},
      {NDOF_NAVIGATION_MODE_DRONE,
       "DRONE",
       0,
       "Drone",
       "Enables a Fly Mode navigation but pushing the cap forward "
       "while looking down will not change the altitude of the camera."},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem ndof_zoom_direction_items[] = {
      {0,
       "NDOF_ZOOM_FORWARD",
       0,
       "Forward/Backward",
       "Zoom by pulling the 3D Mouse cap upwards or pushing the cap downwards"},
      {NDOF_SWAP_YZ_AXIS,
       "NDOF_ZOOM_UP",
       0,
       "Up/Down",
       "Zoom by pulling the 3D Mouse cap upwards or pushing the cap downwards"},
      {0, nullptr, 0, nullptr, nullptr},
  };
#  endif /* WITH_INPUT_NDOF */

  static const EnumPropertyItem tablet_api[] = {
      {USER_TABLET_AUTOMATIC,
       "AUTOMATIC",
       0,
       "Automatic",
       "Automatically choose Wintab or Windows Ink depending on the device"},
      {USER_TABLET_NATIVE,
       "WINDOWS_INK",
       0,
       "Windows Ink",
       "Use native Windows Ink API, for modern tablet and pen devices. Requires Windows 8 or "
       "newer."},
      {USER_TABLET_WINTAB,
       "WINTAB",
       0,
       "Wintab",
       "Use Wintab driver for older tablets and Windows versions"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem view_zoom_styles[] = {
      {USER_ZOOM_CONTINUE,
       "CONTINUE",
       0,
       "Continue",
       "Continuous zooming. The zoom direction and speed depends on how far along the set Zoom "
       "Axis the mouse has moved."},
      {USER_ZOOM_DOLLY,
       "DOLLY",
       0,
       "Dolly",
       "Zoom in and out based on mouse movement along the set Zoom Axis"},
      {USER_ZOOM_SCALE,
       "SCALE",
       0,
       "Scale",
       "Zoom in and out as if you are scaling the view, mouse movements relative to center"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem view_zoom_axes[] = {
      {0, "VERTICAL", 0, "Vertical", "Zoom in and out based on vertical mouse movement"},
      {USER_ZOOM_HORIZ,
       "HORIZONTAL",
       0,
       "Horizontal",
       "Zoom in and out based on horizontal mouse movement"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna = rna::add_struct(brna, "PreferencesInput");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("Input")
      .description("Settings for input devices");

  srna.add_enum("view_zoom_method")
      .sdna("viewzoom")
      .items(view_zoom_styles)
      .label("Zoom Style")
      .description("Which style to use for viewport scaling");

  srna.add_enum("view_zoom_axis")
      .sdna_bitflag("uiflag")
      .items(view_zoom_axes)
      .label("Zoom Axis")
      .description("Axis of mouse movement to zoom in or out on");

  srna.add_bool("use_multitouch_gestures")
      .sdna_negative("uiflag", USER_NO_MULTITOUCH_GESTURES)
      .label("Multi-touch Gestures")
      .description(
          "Use multi-touch gestures for navigation with touchpad, instead of scroll wheel "
          "emulation")
      .update("rna_userdef_input_devices");

  srna.add_bool("invert_mouse_zoom")
      .sdna("uiflag", USER_ZOOM_INVERT)
      .label("Invert Zoom Direction")
      .description("Invert the axis of mouse movement for zooming");

  srna.add_bool("use_mouse_depth_navigate")
      .sdna("uiflag", USER_DEPTH_NAVIGATE)
      .label("Auto Depth")
      .description("Use the depth under the mouse to improve view pan/rotate/zoom functionality");

  /* view zoom */
  srna.add_bool("use_zoom_to_mouse")
      .sdna("uiflag", USER_ZOOM_TO_MOUSEPOS)
      .label("Zoom to Mouse Position")
      .description(
          "Zoom in towards the mouse pointer's position in the 3D view, "
          "rather than the 2D window center");

  /* view rotation */
  srna.add_bool("use_auto_perspective")
      .sdna("uiflag", USER_AUTOPERSP)
      .label("Auto Perspective")
      .description(
          "Automatically switch between orthographic and perspective when changing "
          "from top/front/side views");

  srna.add_bool("use_rotate_around_active")
      .sdna("uiflag", USER_ORBIT_SELECTION)
      .label("Orbit Around Selection")
      .description(
          "Use the selection (or the last stroke center in Paint modes) as the "
          "pivot point for orbiting");

  srna.add_enum("view_rotate_method")
      .sdna_bitflag("flag")
      .items(view_rotation_items)
      .label("Orbit Method")
      .description("Orbit method in the viewport");

  srna.add_bool("use_mouse_continuous")
      .sdna("uiflag", USER_CONTINUOUS_MOUSE)
      .label("Continuous Grab")
      .description(
          "Let the mouse wrap around the view boundaries so mouse movements are not limited by "
          "the "
          "screen size (used by transform, dragging of UI controls, etc.)");

  srna.add_bool("use_drag_immediately")
      .sdna("flag", USER_RELEASECONFIRM)
      .label("Release Confirms")
      .description("Moving things with a mouse drag confirms when releasing the button");

  srna.add_bool("use_numeric_input_advanced")
      .sdna("flag", USER_FLAG_NUMINPUT_ADVANCED)
      .label("Default to Advanced Numeric Input")
      .description(
          "When entering numbers while transforming, "
          "default to advanced mode for full math expression evaluation");

  /* View Navigation */
  srna.add_enum("navigation_mode")
      .sdna("navigation_mode")
      .items(rna_enum_navigation_mode_items)
      .label("View Navigation")
      .description("Which method to use for viewport navigation");

  srna.add_pointer("walk_navigation")
      .sdna("walk_navigation")
      .never_null()
      .struct_type("WalkNavigation")
      .label("Walk Navigation")
      .description("Settings for walk navigation mode");

  srna.add_float("view_rotate_sensitivity_turntable", PROP_ANGLE)
      .range(DEG2RADF(0.001f), DEG2RADF(15.0f))
      .step(1.0f)
      .precision(2)
      .label("Orbit Sensitivity")
      .description("Rotation amount per pixel to control how fast the viewport orbits");

  srna.add_float("view_rotate_sensitivity_trackball", PROP_FACTOR)
      .range(0.1f, 10.0f)
      .soft_range(0.1f, 2.0f)
      .step(0.01f)
      .precision(2)
      .label("Orbit Sensitivity")
      .description("Scale trackball orbit sensitivity");

  /* Click-drag threshold for tablet & mouse. */
  srna.add_int("drag_threshold_mouse", PROP_PIXEL)
      .range(1, 255)
      .label("Mouse Drag Threshold")
      .description(
          "Number of pixels to drag before a drag event is triggered "
          "for mouse/trackpad input "
          "(otherwise click events are detected)")
      .update("rna_userdef_window_csd_params_update");

  srna.add_int("drag_threshold_tablet", PROP_PIXEL)
      .range(1, 255)
      .label("Tablet Drag Threshold")
      .description(
          "Number of pixels to drag before a drag event is triggered "
          "for tablet input "
          "(otherwise click events are detected)");

  srna.add_int("drag_threshold", PROP_PIXEL)
      .range(1, 255)
      .label("Drag Threshold")
      .description(
          "Number of pixels to drag before a drag event is triggered "
          "for keyboard and other non mouse/tablet input "
          "(otherwise click events are detected)");

  srna.add_int("move_threshold", PROP_PIXEL)
      .range(0, 255)
      .soft_range(0, 10)
      .label("Motion Threshold")
      .description(
          "Number of pixels to before the cursor is considered to have moved "
          "(used for cycling selected items on successive clicks)");

  /* tablet pressure curve */
  srna.add_float("pressure_threshold_max", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .step(0.01f)
      .label("Max Threshold")
      .description("Raw input pressure value that is interpreted as 100% by Blender");

  srna.add_float("pressure_softness", PROP_FACTOR)
      .range(-FLT_MAX, FLT_MAX)
      .soft_range(-1.0f, 1.0f)
      .step(0.1f)
      .precision(2)
      .label("Softness")
      .description("Adjusts softness of the low pressure response onset using a gamma curve");

  srna.add_enum("tablet_api")
      .items(tablet_api)
      .label("Tablet API")
      .description(
          "Select the tablet API to use for pressure sensitivity (may require "
          "restarting Blender for changes to take effect)")
      .update("rna_userdef_input_devices");

  srna.add_bool("show_tablet_debug_values")
      .sdna("tablet_flag", USER_TABLET_SHOW_DEBUG_VALUES)
      .label("Show Tablet Debug Values")
      .description("Show pressure values when using a paint operator");

  srna.add_pointer("xr_navigation")
      .sdna("xr_navigation")
      .never_null()
      .struct_type("XrNavigation")
      .label("XR Navigation")
      .description("Settings for navigation in XR");

#  ifdef WITH_INPUT_NDOF
  /* 3D mouse settings */
  /* global options */
  srna.add_float("ndof_translation_sensitivity")
      .range(0.01f, 40.0f)
      .label("Pan Sensitivity")
      .description("Overall sensitivity of the 3D Mouse for translation");

  srna.add_float("ndof_rotation_sensitivity")
      .range(0.01f, 40.0f)
      .label("Orbit Sensitivity")
      .description("Overall sensitivity of the 3D Mouse for rotation");

  srna.add_float("ndof_deadzone", PROP_FACTOR)
      .range(0.0f, 1.0f)
      .label("Deadzone")
      .description("Threshold of initial movement needed from the device's rest position")
      .update("rna_userdef_ndof_deadzone_update");

  srna.add_enum("ndof_zoom_direction")
      .sdna_bitflag("ndof_flag")
      .items(ndof_zoom_direction_items)
      .label("Zoom direction")
      .description("Which axis of the 3D Mouse cap zooms the view");

  /* 3D view */
  srna.add_bool("ndof_show_guide_orbit_axis")
      .sdna("ndof_flag", NDOF_SHOW_GUIDE_ORBIT_AXIS)
      /* TODO: update description when fly-mode visuals are in place
       * ("projected position in fly mode"). */
      .label("Show Orbit Axis Guide")
      .description("Display the center and axis during rotation");

  srna.add_bool("ndof_show_guide_orbit_center")
      .sdna("ndof_flag", NDOF_SHOW_GUIDE_ORBIT_CENTER)
      .label("Show Orbit Center Guide")
      .description("Display the orbit center during rotation");

  /* 3D view */
  srna.add_enum("ndof_navigation_mode")
      .items(ndof_view_navigation_items)
      .label("NDOF View Navigate")
      .description("3D Mouse Navigation Mode");

  srna.add_bool("ndof_lock_horizon")
      .sdna("ndof_flag", NDOF_LOCK_HORIZON)
      .label("NDOF Lock Horizon")
      .description("Lock Horizon forces the horizon to be kept leveled as it currently is");

  srna.add_bool("ndof_fly_speed_auto")
      .sdna("ndof_flag", NDOF_FLY_SPEED_AUTO)
      .label("Auto Fly Speed")
      .description(
          "Automatically adjusts fly navigation speed "
          "based on the distance of objects near the center of the viewport, "
          "making it easier to navigate complex scenes. "
          "Speed is recalculated each time movement starts.");

  srna.add_bool("ndof_orbit_center_auto")
      .sdna("ndof_flag", NDOF_ORBIT_CENTER_AUTO)
      .label("Auto")
      .description(
          "Auto sets the orbit center dynamically. "
          "When the complete model is in view, the center of "
          "volume of the whole model is used as the rotation point. "
          "When you move closer, the orbit center will be set "
          "on an object close to your center of the view.");

  srna.add_bool("ndof_orbit_center_selected")
      .sdna("ndof_flag", NDOF_ORBIT_CENTER_SELECTED)
      .label("Selected Items")
      .description(
          "Selected Item forces the orbit center "
          "to only take the currently selected objects into account.");

  /* 3D view: yaw */
  srna.add_bool("ndof_rotx_invert_axis")
      .sdna("ndof_flag", NDOF_ROTX_INVERT_AXIS)
      .label("Invert Pitch (X) Axis");

  /* 3D view: pitch */
  srna.add_bool("ndof_roty_invert_axis")
      .sdna("ndof_flag", NDOF_ROTY_INVERT_AXIS)
      .label("Invert Yaw (Y) Axis");

  /* 3D view: roll */
  srna.add_bool("ndof_rotz_invert_axis")
      .sdna("ndof_flag", NDOF_ROTZ_INVERT_AXIS)
      .label("Invert Roll (Z) Axis");

  /* 3D view: pan x */
  srna.add_bool("ndof_panx_invert_axis")
      .sdna("ndof_flag", NDOF_PANX_INVERT_AXIS)
      .label("Invert X Axis");

  /* 3D view: pan y */
  srna.add_bool("ndof_pany_invert_axis")
      .sdna("ndof_flag", NDOF_PANY_INVERT_AXIS)
      .label("Invert Y Axis");

  /* 3D view: pan z */
  srna.add_bool("ndof_panz_invert_axis")
      .sdna("ndof_flag", NDOF_PANZ_INVERT_AXIS)
      .label("Invert Z Axis");

  /* 3D view: fly */
  srna.add_bool("ndof_fly_helicopter")
      .sdna("ndof_flag", NDOF_FLY_HELICOPTER)
      .label("Helicopter Mode")
      .description("Device up/down directly controls the Z position of the 3D viewport");

  srna.add_bool("ndof_lock_camera_pan_zoom")
      .sdna("ndof_flag", NDOF_CAMERA_PAN_ZOOM)
      .label("Pan / Zoom Camera View")
      .description("Pan/zoom the camera view instead of leaving the camera view when orbiting");
#  endif /* WITH_INPUT_NDOF */

  srna.add_int("mouse_double_click_time")
      .sdna("dbl_click_time")
      .range(1, 1000)
      .label("Double Click Timeout")
      .description("Time/delay (in ms) for a double click")
      .update("rna_userdef_window_csd_params_update");

  srna.add_bool("use_mouse_emulate_3_button")
      .sdna("flag", USER_TWOBUTTONMOUSE)
      .label("Emulate 3 Button Mouse")
      .description("Emulate Middle Mouse with Alt+Left Mouse")
      .context_update()
      .update("rna_userdef_keyconfig_reload_update");

  static const EnumPropertyItem mouse_emulate_3_button_modifier[] = {
      {USER_EMU_MMB_MOD_ALT, "ALT", 0, "Alt", ""},
      {USER_EMU_MMB_MOD_OSKEY, "OSKEY", 0, "OS-Key", ""},
      {0, nullptr, 0, nullptr, nullptr},
  };

  srna.add_enum("mouse_emulate_3_button_modifier")
      /* Only needed because of WIN32 inability to support the option. */
      .funcs("rna_UserDef_mouse_emulate_3_button_modifier_get")
      .items(mouse_emulate_3_button_modifier)
      .label("Emulate 3 Button Modifier")
      .description("Hold this modifier to emulate the middle mouse button")
      .context_update()
      .update("rna_userdef_keyconfig_reload_update");

  srna.add_bool("use_emulate_numpad")
      .sdna("flag", USER_NONUMPAD)
      .label("Emulate Numpad")
      .description("Main 1 to 0 keys act as the numpad ones (useful for laptops)");

  srna.add_bool("invert_zoom_wheel")
      .sdna("uiflag", USER_WHEELZOOMDIR)
      .label("Wheel Invert Zoom")
      .description("Swap the Mouse Wheel zoom direction");

  static const EnumPropertyItem touchpad_scroll_direction_items[] = {
      {USER_TRACKPAD_SCROLL_DIR_TRADITIONAL,
       "TRADITIONAL",
       0,
       "Traditional",
       "Traditional scroll direction"},
      {USER_TRACKPAD_SCROLL_DIR_NATURAL, "NATURAL", 0, "Natural", "Natural scroll direction"},
      {0, nullptr, 0, nullptr, nullptr},
  };
  srna.add_enum("touchpad_scroll_direction")
      .sdna("trackpad_scroll_direction")
      .items(touchpad_scroll_direction_items)
      .label("Touchpad Scroll Direction")
      .description("Scroll direction (Wayland only)");
}

static void rna_def_userdef_keymap(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesKeymap");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("Keymap")
      .description("Shortcut setup for keyboards and other input devices");

  srna.add_bool("show_ui_keyconfig")
      .sdna_negative("space_data.flag", USER_SPACEDATA_INPUT_HIDE_UI_KEYCONFIG)
      .label("Show UI Key-Config");

  srna.add_string("active_keyconfig", PROP_DIRPATH)
      .sdna("keyconfigstr")
      .label("Key Config")
      .description("The name of the active key configuration");
}

static void rna_def_userdef_filepaths_asset_library(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UserAssetLibrary");
  srna.sdna("bUserAssetLibrary")
      .label("Asset Library")
      .description("Settings to define a reusable library for Asset Browsers to use")
      .refine_func("rna_UserAssetLibrary_refine");

  srna.add_string("name")
      .label("Name")
      .description("Identifier (not necessarily unique) for the asset library")
      .funcs(nullptr, nullptr, "rna_userdef_asset_library_name_set")
      .name_property()
      .update("rna_userdef_asset_libraries_update");

  srna.add_bool("enabled")
      .sdna_negative("flag", ASSET_LIBRARY_DISABLED)
      .label("Enabled")
      .description("Enable the asset library")
      .context_update()
      .update("rna_userdef_asset_libraries_refresh");

  srna.add_string("remote_url")
      .sdna("remote_url")
      .funcs(nullptr, nullptr, "rna_userdef_asset_library_remote_url_set")
      .label("URL")
      .description("Remote URL to the asset library")
      .context_update()
      .update("rna_userdef_asset_library_remote_url_update");

  srna.add_enum("import_method")
      .items(rna_enum_asset_import_method_items)
      .funcs(nullptr, nullptr, "rna_preference_asset_libray_import_method_itemf")
      .default_func("rna_preference_asset_libray_import_method_default")
      .label("Default Import Method")
      .description(
          "Determine how the asset will be imported, unless overridden by the Asset Browser")
      .context_update()
      .update("rna_userdef_asset_libraries_refresh");

  srna.add_bool("use_relative_path")
      .sdna("flag", ASSET_LIBRARY_RELATIVE_PATH)
      .label("Relative Path")
      .description("Use relative path when linking assets from this asset library")
      .update("rna_userdef_asset_libraries_update");

  srna.add_bool("use_remote_url")
      .sdna("flag", ASSET_LIBRARY_USE_REMOTE_URL)
      .label("Use Remote")
      .description("Synchronize the asset library with a remote URL")
      .editable(false);

  srna.add_bool("use_auth_token")
      .sdna("flag", ASSET_LIBRARY_USE_AUTH_TOKEN)
      .label("Requires Access Token")
      .description("Asset library requires an authentication token")
      .context_update()
      .update("rna_userdef_asset_library_use_auth_token_update");

  srna.add_string("auth_token", PROP_PASSWORD)
      .label("Access Token")
      .description("Personal authentication token, may be required by some asset libraries")
      .funcs("rna_userdef_asset_library_auth_token_get",
             "rna_userdef_asset_library_auth_token_length",
             "rna_userdef_asset_library_auth_token_set");

  srna.add_bool("is_project_defined")
      .sdna("flag", ASSET_LIBRARY_PROJECT_DEFINED)
      .label("Project Defined")
      .description("Signifies if the asset library is defined by a project")
      .editable(false);

  srna.add_string("extension_id")
      .sdna("extension_id")
      .label("Extension ID")
      .description(
          "Identifier of the extension defining this asset library (repository module and package "
          "ID), empty for user defined libraries")
      .update("rna_userdef_asset_libraries_update");

  srna.add_string("uuid")
      .funcs("rna_userdef_asset_library_uuid_get", "rna_userdef_asset_library_uuid_length")
      .label("UUID")
      .description("The unique identifier for the asset library")
      .editable(false);

  srna.add_string("invalid_uuid")
      .sdna("invalid_uuid")
      .label("Invalid UUID")
      .description(
          "If the UUID is invalid for the asset, the invalid string will be available here.")
      .editable(false);

  rna::FunctionBuilder func = srna.add_function("is_available",
                                                "rna_userdef_asset_library_is_available");
  func.description(
      "Check if this asset library can be used, this matches "
      "\"enabled\" except asset libraries defined by extensions also "
      "require their repository to be enabled");
  func.add_bool("result").label("").function_return();
}

static void rna_def_userdef_preferences_asset_library(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesAssetLibrary", "UserAssetLibrary");
  srna.sdna("bUserAssetLibrary")
      .label("Preferences Asset Library")
      .description(
          "An asset library defined in the Preferences, available whatever project "
          "or blend file is open");

  srna.add_string("path", PROP_DIRPATH)
      .sdna("dirpath")
      .label("Path")
      .description("Path to a directory with .blend files to use as an asset library")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .funcs(nullptr, nullptr, "rna_userdef_asset_library_path_set")
      .editable_func("rna_userdef_asset_library_path_editable")
      .context_update()
      .update("rna_userdef_asset_libraries_refresh");
}

static void rna_def_project_asset_library(BlenderRNA *brna)
{
  /* Separate subclass than PreferencesAssetLibrary, to set PROP_VARIABLES_PROJECT on the path. */
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectAssetLibrary", "UserAssetLibrary");
  srna.sdna("bUserAssetLibrary")
      .label("Project Asset Library")
      .description("Settings to define a reusable library for Asset Browsers to use");

  srna.add_string("path", PROP_DIRPATH)
      .sdna("dirpath")
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_PROJECT)
      .label("Path")
      .description("Path to a directory with .blend files to use as an asset library")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .funcs(nullptr, nullptr, "rna_userdef_asset_library_path_set")
      .editable_func("rna_userdef_asset_library_path_editable")
      .context_update()
      .update("rna_userdef_asset_libraries_refresh");
}

static void rna_def_userdef_filepaths_extension_repo(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "UserExtensionRepo");
  srna.sdna("bUserExtensionRepo")
      .label("Extension Repository")
      .description("Settings to define an extension repository");

  srna.add_string("name")
      .label("Name")
      .description("Unique repository name")
      .funcs(nullptr, nullptr, "rna_userdef_extension_repo_name_set")
      .name_property()
      .update("rna_userdef_update");

  srna.add_string("module")
      .label("Module")
      .description("Unique module identifier")
      .funcs(nullptr, nullptr, "rna_userdef_extension_repo_module_set")
      .update("rna_userdef_update");

  srna.add_string("custom_directory", PROP_DIRPATH)
      .sdna("custom_dirpath")
      .label("Custom Directory")
      .description("The local directory containing extensions")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .funcs(nullptr, nullptr, "rna_userdef_extension_repo_custom_directory_set")
      .update("rna_userdef_update");

  srna.add_string("directory", PROP_DIRPATH)
      .label("Directory")
      .description("The local directory containing extensions")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .editable(false)
      .funcs("rna_userdef_extension_repo_directory_get",
             "rna_userdef_extension_repo_directory_length");

  srna.add_string("remote_url")
      .sdna("remote_url")
      .label("URL")
      .description(
          "Remote URL to the extension repository, "
          "the file-system may be referenced using the file URI scheme: \"file://\"")
      .translation_context(BLT_I18NCONTEXT_EDITOR_FILEBROWSER)
      .update("rna_userdef_extension_sync_update");

  srna.add_string("access_token", PROP_PASSWORD)
      .label("Secret")
      .description("Personal access token, may be required by some repositories")
      .funcs("rna_userdef_extension_repo_access_token_get",
             "rna_userdef_extension_repo_access_token_length",
             "rna_userdef_extension_repo_access_token_set")
      .update("rna_userdef_extension_sync_update");

  srna.add_enum("source")
      .items(rna_enum_preferences_extension_repo_source_type_items)
      .funcs(nullptr, "rna_userdef_extension_repo_source_set")
      .label("Source")
      .description("Select if the repository is in a user managed or system provided directory");

  /* NOTE(@ideasman42): this is intended to be used by a package manger component
   * which is not yet integrated. */
  srna.add_bool("use_cache")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_NO_CACHE)
      .label("Clean Files After Install")
      .description("Downloaded package files are deleted after installation")
      .update("rna_userdef_update");

  srna.add_bool("enabled")
      .sdna_negative("flag", USER_EXTENSION_REPO_FLAG_DISABLED)
      .label("Enabled")
      .description("Enable the repository")
      .funcs(nullptr, "rna_userdef_extension_repo_enabled_set")
      /* The asset libraries this repository defines become usable or unusable, see
       * #BKE_preferences_asset_library_is_available. */
      .context_update()
      .update("rna_userdef_asset_libraries_refresh");

  srna.add_bool("use_sync_on_startup")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_SYNC_ON_STARTUP)
      .label("Check for Updates on Startup")
      .description("Allow Blender to check for updates upon launch")
      .update("rna_userdef_update");

  srna.add_bool("show_expanded")
      .sdna_negative("flag", USER_EXTENSION_REPO_FLAG_ASSET_LIBRARIES_COLLAPSED)
      .label("Expanded")
      .description("Show the asset libraries of this repository in the preferences")
      .update("rna_userdef_update");

  srna.add_bool("use_access_token")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_USE_ACCESS_TOKEN)
      .label("Requires Access Token")
      .description("Repository requires an access token")
      .update("rna_userdef_extension_sync_update");

  srna.add_bool("use_access_token_for_asset_libraries")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_USE_ACCESS_TOKEN_ASSET_LIBRARIES)
      .label("Access Token for Asset Libraries")
      .description(
          "Asset libraries installed from this repository use its access token "
          "(cached from the repository listing when syncing)")
      .update("rna_userdef_update");

  srna.add_bool("use_custom_directory")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_USE_CUSTOM_DIRECTORY)
      .label("Custom Directory")
      .description(
          "Manually set the path for extensions to be stored. "
          "When disabled a user's extensions directory is created.")
      .funcs(nullptr, "rna_userdef_extension_repo_use_custom_directory_set")
      .update("rna_userdef_update");

  srna.add_bool("use_remote_url")
      .sdna("flag", USER_EXTENSION_REPO_FLAG_USE_REMOTE_URL)
      .label("Use Remote")
      .description("Synchronize the repository with a remote URL")
      .funcs(nullptr, "rna_userdef_extension_repo_use_remote_url_set")
      .update("rna_userdef_update");
}

static void rna_def_userdef_script_directory(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ScriptDirectory");
  srna.sdna("bUserScriptDirectory").label("Python Scripts Directory");

  srna.add_string("name")
      .label("Name")
      .description("Identifier for the Python scripts directory")
      .funcs(nullptr, nullptr, "rna_userdef_script_directory_name_set")
      .name_property()
      .update("rna_userdef_update");

  /* NOTE(@ideasman42): Ideally, changing scripts directory would behave as if
   * Blender were launched with different script directories (instead of requiring a restart).
   * Editing could re-initialize Python's `sys.path`, however this isn't enough.
   *
   * - For adding new directories this would work for the most-part, duplicate modules between
   *   directories might cause Python's state on restart to differ however that could
   *   be considered a corner case as duplicate modules might cause bad/unexpected behavior anyway.
   * - Support for removing/changing directories is more involved as there might be modules
   *   loaded into memory which are no longer accessible.
   *
   * Properly supporting this would likely require unloading all Blender/Python modules,
   * then re-initializing Python's state. This is already supported with `SCRIPT_OT_reload`,
   * even then, there are cases that don't work well (especially if any Python operators are
   * running at the time this runs). So accept the limitation having to restart
   * before changes to script directories are taken into account. */

  srna.add_string("directory", PROP_DIRPATH)
      .sdna("dir_path")
      .label("Python Scripts Directory")
      .description(
          "Alternate script path, matching the default layout with sub-directories: startup, "
          "add-ons, "
          "modules, and presets (requires restart)");
}

static void rna_def_userdef_script_directory_collection(BlenderRNA *brna,
                                                        rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ScriptDirectoryCollection");
  rna::StructBuilder srna = rna::add_struct(brna, "ScriptDirectoryCollection");
  srna.label("Python Scripts Directories");

  rna::FunctionBuilder func = srna.add_function("new", "rna_userdef_script_directory_new");
  func.no_self().description("Add a new Python script directory");
  /* return type */
  func.add_pointer("script_directory")
      .struct_type("ScriptDirectory")
      .label("")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_userdef_script_directory_remove");
  func.use_reports().no_self().description("Remove a Python script directory");
  func.add_pointer("script_directory")
      .struct_type("ScriptDirectory")
      .label("")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_userdef_asset_library_collection(BlenderRNA *brna,
                                                     rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("AssetLibraryCollection");
  rna::StructBuilder srna = rna::add_struct(brna, "AssetLibraryCollection");
  srna.label("User Asset Libraries").description("Collection of user asset libraries");

  srna.add_pointer("active")
      .struct_type("UserAssetLibrary")
      .funcs("rna_AssetLibraryCollection_active_get", "rna_AssetLibraryCollection_active_set")
      .editable()
      .label("Active Asset Library")
      .description("The asset library being edited in the Preferences UI")
      .update("rna_userdef_ui_update");

  rna::FunctionBuilder func = srna.add_function("new", "rna_userdef_asset_library_new");
  func.use_context().use_reports().no_self().description("Add a new Asset Library");
  func.add_string("name").label("Name").maxlength(sizeof(bUserAssetLibrary::name));
  func.add_string("directory").label("Directory").maxlength(sizeof(bUserAssetLibrary::dirpath));
  func.add_string("remote_url")
      .label("Remote URL")
      .description("When set, add a remote asset library instead of a local directory")
      .maxlength(sizeof(bUserAssetLibrary::remote_url));
  func.add_string("extension_id")
      .label("Extension ID")
      .description(
          "When set, the library is defined by this extension (repository module and package ID)")
      .maxlength(sizeof(bUserAssetLibrary::extension_id));
  /* return type */
  func.add_pointer("library")
      .struct_type("UserAssetLibrary")
      .label("")
      .description("Newly added asset library")
      .function_return();

  func = srna.add_function("remove", "rna_userdef_asset_library_remove");
  func.use_context().use_reports().no_self().description("Remove an Asset Library");
  func.add_pointer("library")
      .struct_type("UserAssetLibrary")
      .label("")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_userdef_extension_repos_collection(BlenderRNA *brna,
                                                       rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("UserExtensionRepoCollection");
  rna::StructBuilder srna = rna::add_struct(brna, "UserExtensionRepoCollection");
  srna.label("User Extension Repositories")
      .description("Collection of user extension repositories");

  rna::FunctionBuilder func = srna.add_function("new", "rna_userdef_extension_repo_new");
  func.no_self().description("Add a new repository");

  func.add_string("name").label("Name").maxlength(sizeof(bUserExtensionRepo::name));
  func.add_string("module").label("Module").maxlength(sizeof(bUserExtensionRepo::module));
  func.add_string("custom_directory")
      .label("Custom Directory")
      .maxlength(sizeof(bUserExtensionRepo::custom_dirpath));
  func.add_string("remote_url")
      .label("Remote URL")
      .maxlength(sizeof(bUserExtensionRepo::remote_url));
  func.add_enum("source")
      .label("Source")
      .description("How the repository is managed")
      .items(rna_enum_preferences_extension_repo_source_type_items)
      .default_value(USER_EXTENSION_REPO_SOURCE_USER);

  /* return type */
  func.add_pointer("repo")
      .struct_type("UserExtensionRepo")
      .label("")
      .description("Newly added repository")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_userdef_extension_repo_remove");
  func.use_reports().no_self().description("Remove repos");
  func.add_pointer("repo")
      .struct_type("UserExtensionRepo")
      .label("")
      .description("Repository to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_userdef_filepaths(BlenderRNA *brna)
{
  PropertyRNA *prop;

  static const EnumPropertyItem anim_player_presets[] = {
      {0, "INTERNAL", 0, "Internal", "Built-in animation player"},
      {2, "DJV", 0, "DJV", "Open source frame player"},
      {3, "FRAMECYCLER", 0, "FrameCycler", "Frame player from IRIDAS"},
      {4, "RV", 0, "RV", "Frame player from Tweak Software"},
      {5, "MPLAYER", 0, "MPlayer", "Media player for video and PNG/JPEG/SGI image sequences"},
      {50, "CUSTOM", 0, "Custom", "Custom animation player executable path"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem preview_type_items[] = {
      {USER_FILE_PREVIEW_NONE, "NONE", 0, "None", "Do not create blend previews"},
      {USER_FILE_PREVIEW_AUTO, "AUTO", 0, "Auto", "Automatically select best preview type"},
      {USER_FILE_PREVIEW_SCREENSHOT, "SCREENSHOT", 0, "Screenshot", "Capture the entire window"},
      {USER_FILE_PREVIEW_CAMERA, "CAMERA", 0, "Camera View", "Workbench render of scene"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  static const EnumPropertyItem save_modified_images_items[] = {
      {USER_SAVE_MODIFIED_IMAGES_ASK,
       "ASK",
       0,
       "Ask Every Time",
       "Show dialog to save modified images when saving the .blend file"},
      {USER_SAVE_MODIFIED_IMAGES_ALWAYS,
       "ALWAYS_SAVE",
       0,
       "Always Save",
       "Always save modified images when saving the .blend file"},
      {USER_SAVE_MODIFIED_IMAGES_NEVER,
       "NEVER_SAVE",
       0,
       "Never Save",
       "Never save modified images when saving the .blend file"},
      {0, nullptr, 0, nullptr, nullptr},
  };

  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesFilePaths");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("File Paths")
      .description("Default paths for external files");

  srna.add_bool("show_hidden_files_datablocks")
      .sdna_negative("uiflag", USER_HIDE_DOT)
      .label("Show Hidden Files/Data-Blocks")
      .description("Show files and data-blocks that are normally hidden");

  srna.add_bool("use_filter_files")
      .sdna("uiflag", USER_FILTERFILEEXTS)
      .label("Filter Files")
      .description("Enable filtering of files in the File Browser");

  srna.add_bool("show_recent_locations")
      .sdna_negative("uiflag", USER_HIDE_RECENT)
      .label("Show Recent Locations")
      .description("Show Recent locations list in the File Browser");

  srna.add_bool("show_system_bookmarks")
      .sdna_negative("uiflag", USER_HIDE_SYSTEM_BOOKMARKS)
      .label("Show System Locations")
      .description("Show System locations list in the File Browser");

  srna.add_bool("use_relative_paths")
      .sdna("flag", USER_RELPATHS)
      .label("Relative Paths")
      .description(
          "Default relative path option for the file selector, when no path is defined yet");

  srna.add_bool("use_file_compression")
      .sdna("flag", USER_FILECOMPRESS)
      .label("Compress File")
      .description("Enable file compression when saving .blend files");

  srna.add_bool("use_load_ui")
      .sdna_negative("flag", USER_FILENOUI)
      .label("Load UI")
      .description("Load user interface setup when loading .blend files")
      .update("rna_userdef_load_ui_update");

  srna.add_bool("use_scripts_auto_execute")
      .sdna_negative("flag", USER_SCRIPT_AUTOEXEC_DISABLE)
      .label("Auto Run Python Scripts")
      .description(
          "Allow any .blend file to run scripts automatically "
          "(unsafe with blend files from an untrusted source)")
      .update("rna_userdef_script_autoexec_update");

  srna.add_bool("use_tabs_as_spaces")
      .sdna_negative("flag", USER_TXT_TABSTOSPACES_DISABLE)
      .label("Tabs as Spaces")
      .description("Automatically convert all new tabs into spaces for new and loaded text files");

  srna.add_bool("use_extension_online_access_handled")
      .sdna("extension_flag", USER_EXTENSION_FLAG_ONLINE_ACCESS_HANDLED)
      .label("Online Access")
      .description("The user has been shown the \"Online Access\" prompt and made a choice");

  /* Directories. */

  srna.add_string("font_directory", PROP_DIRPATH)
      .sdna("fontdir")
      .path_supports_blend_relative()
      .label("Fonts Directory")
      .description("The default directory to search for loading fonts");

  srna.add_string("texture_directory", PROP_DIRPATH)
      .sdna("textudir")
      .path_supports_blend_relative()
      .label("Textures Directory")
      .description("The default directory to search for textures");

  srna.add_string("render_output_directory", PROP_DIRPATH)
      .sdna("renderdir")
      .path_supports_blend_relative()
      .label("Render Output Directory")
      .description("The default directory for rendering output, for new scenes");

  rna_def_userdef_script_directory(brna);

  prop = srna.add_collection("script_directories")
             .struct_type("ScriptDirectory")
             .label("Python Scripts Directory");
  rna_def_userdef_script_directory_collection(brna, prop);

  srna.add_string("i18n_branches_directory", PROP_DIRPATH)
      .sdna("i18ndir")
      .label("Translation Branches Directory")
      .description(
          "The path to the '/branches' directory of your local svn-translation copy, "
          "to allow translating from the UI");

  srna.add_string("sound_directory", PROP_DIRPATH)
      .sdna("sounddir")
      .label("Sounds Directory")
      .description("The default directory to search for sounds")
      .path_supports_blend_relative();

  srna.add_string("temporary_directory", PROP_DIRPATH)
      .sdna("tempdir")
      .label("Temporary Directory")
      .description(
          "The directory for storing temporary save files. "
          "The path must reference an existing directory or it will be ignored")
      .update("rna_userdef_temp_update");

  srna.add_string("render_cache_directory", PROP_DIRPATH)
      .sdna("render_cachedir")
      .label("Render Cache Path")
      .description("Where to cache raw render results")
      .path_supports_blend_relative();

  srna.add_string("texture_cache_directory", PROP_DIRPATH)
      .sdna("texture_cachedir")
      .label("Texture Cache Path")
      .description(
          "The directory for storing tx files generated from image files, for more efficient "
          "rendering. Paths may be absolute, or relative to the image file. Leave blank to store "
          "tx files in the same directory as image files")
      .path_supports_blend_relative();

  srna.add_string("image_editor", PROP_FILEPATH)
      .sdna("image_editor")
      .label("Image Editor")
      .description("Path to an image editor");

  srna.add_string("text_editor", PROP_FILEPATH)
      .sdna("text_editor")
      .label("Text Editor")
      .description(
          "Command to launch the text editor, "
          "either a full path or a command in $PATH.\n"
          "Use the internal editor when left blank");

  srna.add_string("text_editor_args")
      .sdna("text_editor_args")
      .label("Text Editor Args")
      .description(
          "Defines the specific format of the arguments with which the text editor opens files. "
          "The supported expansions are as follows:\n"
          "\n"
          "$filepath The absolute path of the file.\n"
          "$line The line to open at (Optional).\n"
          "$column The column to open from the beginning of the line (Optional).\n"
          "$line0 & column0 start at zero."
          "\n"
          "Example: -f $filepath -l $line -c $column");

  srna.add_string("animation_player", PROP_FILEPATH)
      .sdna("anim_player")
      .label("Animation Player")
      .description("Path to a custom animation/frame sequence player");

  srna.add_enum("animation_player_preset")
      .sdna("anim_player_preset")
      .items(anim_player_presets)
      .label("Animation Player Preset")
      .description("Preset configs for external animation players");

  /* Auto-save. */

  srna.add_int("save_version")
      .sdna("versions")
      .range(0, 32)
      .label("Save Versions")
      .description(
          "The number of old versions to maintain in the current directory, when manually saving");

  srna.add_bool("use_auto_save_temporary_files")
      .sdna("flag", USER_AUTOSAVE)
      .label("Auto Save Temporary Files")
      .description(
          "Automatic saving of temporary files in temp directory, "
          "uses process ID.\n"
          "Warning: Sculpt and edit mode data won't be saved")
      .update("rna_userdef_autosave_update");

  srna.add_enum("save_modified_images")
      .items(save_modified_images_items)
      .label("Save Modified Images")
      .description("How modified images should be handled when saving the .blend file");

  srna.add_int("auto_save_time")
      .sdna("savetime")
      .range(1, 60)
      .label("Auto Save Time")
      .description("The time (in minutes) to wait between automatic temporary saves")
      .update("rna_userdef_autosave_update");

  srna.add_int("recent_files")
      .range(0, 1000)
      .label("Recent Files")
      .description("Maximum number of recently opened files to remember");

  srna.add_enum("file_preview_type")
      .items(preview_type_items)
      .label("File Preview Type")
      .description("What type of blend preview to create");

  rna_def_userdef_filepaths_asset_library(brna);
  rna_def_userdef_preferences_asset_library(brna);
  rna_def_project_asset_library(brna);

  prop = srna.add_collection("asset_libraries")
             .struct_type("UserAssetLibrary")
             .label("Asset Libraries");
  rna_def_userdef_asset_library_collection(brna, prop);

  srna.add_int("active_asset_library")
      .label("Active Asset Library")
      .description("Index of the asset library being edited in the Preferences UI");
}

static void rna_def_userdef_asset_libraries(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesAssetLibraries");
  srna.sdna("UserDef").nested(brna, "Preferences").label("Asset Libraries");

  srna.add_bool("use_online_essentials")
      .sdna("asset_flag", USER_ASSETS_USE_ONLINE_ESSENTIALS)
      .label("Online Essentials")
      .description(
          "Include remote assets in the Essentials asset library. Downloading requires Online "
          "Access "
          "to be enabled under System > Network in the Preferences")
      .context_update()
      .update("rna_userdef_asset_libraries_use_online_essentials_update");
}

static void rna_def_userdef_extensions(BlenderRNA *brna)
{
  PropertyRNA *prop;

  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesExtensions");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("Extensions")
      .description("Settings for extensions");

  srna.add_bool("use_online_access_handled")
      .sdna("extension_flag", USER_EXTENSION_FLAG_ONLINE_ACCESS_HANDLED)
      .label("Online Access")
      .description("The user has been shown the \"Online Access\" prompt and made a choice");

  rna_def_userdef_filepaths_extension_repo(brna);

  prop = srna.add_collection("repos")
             .sdna("extension_repos")
             .struct_type("UserExtensionRepo")
             .label("Extension Repositories");
  rna_def_userdef_extension_repos_collection(brna, prop);

  srna.add_int("active_repo")
      .sdna("active_extension_repo")
      .label("Active Extension Repository")
      .description("Index of the extensions repository being edited in the Preferences UI")
      /* Tag for UI-only update, meaning preferences will not be tagged as changed. */
      .update("rna_userdef_ui_update");
}

static void rna_def_userdef_apps(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesApps");
  srna.sdna("UserDef")
      .nested(brna, "Preferences")
      .label("Apps")
      .description("Preferences that work only for apps");

  srna.add_bool("show_corner_split")
      .sdna_negative("app_flag", USER_APP_LOCK_CORNER_SPLIT)
      .label("Corner Splitting")
      .description("Split and join editors by dragging from corners")
      .update("rna_userdef_screen_update");

  srna.add_bool("show_edge_resize")
      .sdna_negative("app_flag", USER_APP_LOCK_EDGE_RESIZE)
      .label("Edge Resize")
      .description("Resize editors by dragging from the edges")
      .update("rna_userdef_screen_update");

  srna.add_bool("show_regions_visibility_toggle")
      .sdna_negative("app_flag", USER_APP_HIDE_REGION_TOGGLE)
      .label("Regions Visibility Toggle")
      .description("Header and side bars visibility toggles")
      .update("rna_userdef_screen_update");
}

static void rna_def_userdef_experimental(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "PreferencesExperimental");
  srna.sdna("UserDef_Experimental")
      .nested(brna, "Preferences")
      .label("Experimental")
      .description("Experimental features");

  srna.add_bool("use_undo_legacy")
      .sdna("use_undo_legacy", 1)
      .label("Undo Legacy")
      .description(
          "Use legacy undo (slower than the new default one, but may be more stable in some "
          "cases)");

  srna.add_bool("override_auto_resync")
      .sdna("no_override_auto_resync", 1)
      .label("No Override Auto Resync")
      .description(
          "Disable library overrides automatic resync detection and process on "
          "file load (can be useful to help fixing broken files). Also see the "
          "\"--disable-liboverride-auto-resync\" command line option");

  srna.add_bool("use_new_curves_tools")
      .sdna("use_new_curves_tools", 1)
      .label("New Curves Tools")
      .description("Enable additional features for the new curves data block");

  srna.add_bool("use_cycles_debug")
      .sdna("use_cycles_debug", 1)
      .label("Cycles Debug")
      .description("Enable Cycles debugging options for developers")
      .update("rna_userdef_update");

  srna.add_bool("use_eevee_debug")
      .sdna("use_eevee_debug", 1)
      .label("EEVEE Debug")
      .description("Enable EEVEE debugging options for developers")
      .update("rna_userdef_update");

  srna.add_bool("use_3d_texture_paint")
      .sdna("use_3d_texture_paint", 1)
      .label("3D Texture Paint")
      .description("Use experimental 3D texture painting")
      .context_update()
      .update("rna_experimental_use_3d_texture_paint_update");

  srna.add_bool("use_extended_asset_browser")
      .label("Extended Asset Browser")
      .description(
          "Enable Asset Browser editor and operators to manage regular "
          "data-blocks as assets, not just poses")
      .update("rna_userdef_ui_update");

  srna.add_bool("show_asset_debug_info")
      .label("Asset Debug Info")
      .description("Enable some extra fields in the Asset Browser to aid in debugging")
      .update("rna_userdef_ui_update");

  srna.add_bool("use_asset_indexing")
      .sdna("no_asset_indexing", 1)
      .label("No Asset Indexing")
      .description(
          "Disable the asset indexer, to force every asset library refresh to "
          "completely reread assets from disk")
      .update("rna_userdef_ui_update");

  srna.add_bool("use_viewport_debug")
      .sdna("use_viewport_debug", 1)
      .label("Viewport Debug")
      .description(
          "Enable viewport debugging options for developers in the overlays "
          "pop-over")
      .update("rna_userdef_ui_update");

  srna.add_bool("write_legacy_blend_file_format")
      .sdna("write_legacy_blend_file_format", 1)
      .label("Write Legacy Blend File Format")
      .description(
          "Use file format used before Blender 5.0. This format is more limited "
          "but it may have better compatibility with tools that don't support the new format yet");

  srna.add_bool("no_data_block_packing")
      .sdna("no_data_block_packing", 1)
      .label("No Data-Block Packing")
      .description("Fall-back to appending instead of packing data-blocks")
      .context_update()
      .update("rna_experimental_no_data_block_packing_update");

  srna.add_bool("use_all_linked_data_direct")
      .label("All Linked Data Direct")
      .description(
          "Forces all linked data to be considered as directly linked. Workaround for current "
          "issues/limitations in BAT (Blender studio pipeline tool)");

  srna.add_bool("use_shader_node_previews")
      .label("Shader Node Previews")
      .description("Enables previews in the shader node editor")
      .update("rna_userdef_ui_update");

  srna.add_bool("use_new_animfilter")
      .label("New Animfilter")
      .description("Switches between the new/legacy animfilter system")
      .update("rna_userdef_ui_update");

  srna.add_bool("use_remote_asset_libraries")
      .editable(false)
      .label("Remote Asset Libraries")
      .description("Enable asset libraries served over HTTP/HTTPS");

  srna.add_bool("use_dynamic_overrides")
      .label("Dynamic Overrides")
      .description("Enable Dynamic Overrides feature");

  srna.add_bool("use_extensions_debug")
      .label("Extensions Debug")
      .description("Extra debugging information & developer support utilities for extensions")
      .update("rna_userdef_update");

  srna.add_bool("use_new_datablock_id_selector")
      .label("Use New Data-Block ID Selector")
      .description(
          "Uses the new data-block ID selector that has a drop-down menu with "
          "extended options, but removes quick access buttons")
      .update("rna_userdef_update");

  srna.add_bool("use_recompute_usercount_on_save_debug")
      .label("Recompute ID User Count On Save")
      .description(
          "Recompute all ID user-counts before saving to a blend-file. "
          "Allows to work around invalid user-count handling in code "
          "that may lead to loss of data due to wrongly detected unused data-blocks");

  srna.add_bool("use_paint_debug")
      .sdna("use_paint_debug", 1)
      .label("Paint Debug")
      .description("Enable paint & sculpt debugging options for developers")
      .update("rna_userdef_update");

  srna.add_bool("use_video_decoding_debug")
      .sdna("use_video_decoding_debug", 1)
      .label("Video Decoding Debug")
      .description("Enable video decoding debugging options for developers")
      .update("rna_userdef_update");
}

static void rna_def_userdef_addon_collection(BlenderRNA *brna,
                                             rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("Addons");
  rna::StructBuilder srna = rna::add_struct(brna, "Addons");
  srna.label("User Add-ons").description("Collection of add-ons");

  rna::FunctionBuilder func = srna.add_function("new", "rna_userdef_addon_new");
  func.no_self().description("Add a new add-on");
  /* return type */
  func.add_pointer("addon")
      .struct_type("Addon")
      .label("")
      .description("Add-on data")
      .never_null()
      .function_return();

  func = srna.add_function("remove", "rna_userdef_addon_remove");
  func.use_reports().no_self().description("Remove add-on");
  func.add_pointer("addon")
      .struct_type("Addon")
      .label("")
      .description("Add-on to remove")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_userdef_autoexec_path_collection(BlenderRNA *brna,
                                                     rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("PathCompareCollection");
  rna::StructBuilder srna = rna::add_struct(brna, "PathCompareCollection");
  srna.label("Paths Compare").description("Collection of paths");

  rna::FunctionBuilder func = srna.add_function("new", "rna_userdef_pathcompare_new");
  func.no_self().description("Add a new path");
  /* return type */
  func.add_pointer("pathcmp").struct_type("PathCompare").label("").never_null().function_return();

  func = srna.add_function("remove", "rna_userdef_pathcompare_remove");
  func.use_reports().no_self().description("Remove path");
  func.add_pointer("pathcmp")
      .struct_type("PathCompare")
      .label("")
      .never_null()
      .required()
      .rna_pointer_ref();
}

void RNA_def_userdef(BlenderRNA *brna)
{
  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_ENABLE;

  PropertyRNA *prop;

  rna_def_userdef_dothemes(brna);
  rna_def_userdef_solidlight(brna);
  rna_def_userdef_walk_navigation(brna);
  rna_def_userdef_xr_navigation(brna);

  rna::StructBuilder srna = rna::add_struct(brna, "Preferences");
  srna.sdna("UserDef").label("Preferences").description("Global preferences");

  srna.add_enum("active_section")
      .sdna("space_data.section_active")
      .items(rna_enum_preference_section_items)
      .funcs(nullptr, nullptr, "rna_UseDef_active_section_itemf")
      .label("Active Section")
      .description("Preferences")
      .update("rna_userdef_ui_update");

  /* don't expose this directly via the UI, modify via an operator */
  srna.add_string("app_template").sdna("app_template").label("Application Template");

  srna.add_collection("themes").sdna("themes").struct_type("Theme").label("Themes");

  srna.add_collection("ui_styles").sdna("uistyles").struct_type("ThemeStyle").label("Styles");

  prop = srna.add_collection("addons").sdna("addons").struct_type("Addon").label("Add-on");
  rna_def_userdef_addon_collection(brna, prop);

  prop = srna.add_collection("autoexec_paths")
             .sdna("autoexec_paths")
             .struct_type("PathCompare")
             .label("Auto-Execution Paths");
  rna_def_userdef_autoexec_path_collection(brna, prop);

  srna.add_bool("use_recent_searches")
      .sdna_negative("flag", USER_FLAG_RECENT_SEARCHES_DISABLE)
      .label("Recent Searches")
      .description("Sort the recently searched items at the top");

  srna.add_bool("show_hidden_ids")
      .sdna_negative("flag", USER_HIDE_DOT_DATABLOCK)
      .label("Show Hidden")
      .description("Show data-blocks with dot-prefixed names in search menus");

  /* nested structs */
  srna.add_pointer("view")
      .never_null()
      .struct_type("PreferencesView")
      .funcs("rna_UserDef_view_get")
      .label("View & Controls")
      .description("Preferences related to viewing data");

  srna.add_pointer("edit")
      .never_null()
      .struct_type("PreferencesEdit")
      .funcs("rna_UserDef_edit_get")
      .label("Edit Methods")
      .description("Settings for interacting with Blender data");

  srna.add_pointer("inputs")
      .never_null()
      .struct_type("PreferencesInput")
      .funcs("rna_UserDef_input_get")
      .label("Inputs")
      .description("Settings for input devices");

  srna.add_pointer("keymap")
      .never_null()
      .struct_type("PreferencesKeymap")
      .funcs("rna_UserDef_keymap_get")
      .label("Keymap")
      .description("Shortcut setup for keyboards and other input devices");

  srna.add_pointer("filepaths")
      .never_null()
      .struct_type("PreferencesFilePaths")
      .funcs("rna_UserDef_filepaths_get")
      .label("File Paths")
      .description("Default paths for external files");

  srna.add_pointer("asset_libraries")
      .never_null()
      .struct_type("PreferencesAssetLibraries")
      .funcs("rna_UserDef_asset_libraries_get")
      .label("Asset Libraries")
      .description("Setup for custom and builtin asset libraries");

  srna.add_pointer("extensions")
      .never_null()
      .struct_type("PreferencesExtensions")
      .funcs("rna_UserDef_extensions_get")
      .label("Extensions")
      .description("Settings for extensions");

  srna.add_pointer("system")
      .never_null()
      .struct_type("PreferencesSystem")
      .funcs("rna_UserDef_system_get")
      .label("System & OpenGL")
      .description("Graphics driver and operating system settings");

  srna.add_pointer("apps")
      .never_null()
      .struct_type("PreferencesApps")
      .funcs("rna_UserDef_apps_get")
      .label("Apps")
      .description("Preferences that work only for apps");

  srna.add_pointer("experimental")
      .never_null()
      .struct_type("PreferencesExperimental")
      .label("Experimental")
      .description("Settings for features that are still early in their development stage");

  srna.add_int_array("version", 3, PROP_XYZ)
      .label("Version")
      .description("Version of Blender the userpref.blend was saved with")
      .range(0, INT_MAX)
      .funcs("rna_userdef_version_get")
      .editable(false)
      .py_copy();

  /* StudioLight Collection */
  srna.add_collection("studio_lights")
      .struct_type("StudioLight")
      .srna("StudioLights")
      .funcs("rna_UserDef_studiolight_begin",
             "rna_iterator_listbase_next",
             "rna_iterator_listbase_end",
             "rna_iterator_listbase_get")
      .label("Studio Lights");

  /* Preferences Flags */
  srna.add_bool("use_preferences_save")
      .sdna("pref_flag", USER_PREF_FLAG_SAVE)
      .label("Save on Exit")
      .description(
          "Save preferences on exit when modified "
          "(unless factory settings have been loaded)");

  srna.add_bool("use_project_auto_save")
      .sdna("pref_flag", USER_PREF_FLAG_PROJECT_SAVE)
      .label("Auto-save Project")
      .description("Save projects automatically on exit and when saving or switching blend files")
      .update("rna_userdef_update");

  srna.add_bool("use_project_remember")
      .sdna("pref_flag", USER_PREF_FLAG_PROJECT_REMEMBER)
      .label("Remember Last Project")
      .description(
          "On startup, automatically re-open the project that was last open when Blender was "
          "closed")
      .update("rna_userdef_update");

  srna.add_bool("is_dirty")
      .sdna("runtime.is_dirty")
      .label("Dirty")
      .description("Preferences have changed")
      .update("rna_userdef_ui_update");

  rna_def_userdef_view(brna);
  rna_def_userdef_edit(brna);
  rna_def_userdef_input(brna);
  rna_def_userdef_keymap(brna);
  rna_def_userdef_filepaths(brna);
  rna_def_userdef_asset_libraries(brna);
  rna_def_userdef_extensions(brna);
  rna_def_userdef_system(brna);
  rna_def_userdef_addon(brna);
  rna_def_userdef_addon_pref(brna);
  rna_def_userdef_studiolights(brna);
  rna_def_userdef_studiolight(brna);
  rna_def_userdef_pathcompare(brna);
  rna_def_userdef_apps(brna);
  rna_def_userdef_experimental(brna);

  USERDEF_TAG_DIRTY_PROPERTY_UPDATE_DISABLE;
}

}  // namespace blender

#endif
