/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup RNA
 */

#include "DNA_userdef_types.h"

#include "ED_userpref.hh"

#include "RNA_access.hh"
#include "RNA_builder.hh"
#include "RNA_define.hh"
#include "RNA_enum_types.hh"

#include "rna_internal.hh"

#include "BKE_blender_project.hh"
#include "BKE_path_templates.hh"

#include "BLI_string_ref.hh"
#include "BLI_string_utils.hh"
#include "BLI_uuid.hh"

#include "BLT_translation.hh"

#include "WM_api.hh"

namespace blender {

static const EnumPropertyItem rna_enum_project_variable_type_items_data[] = {
    {int(bke::ProjectVariableType::STRING), "STRING", 0, "String", "A string variable"},
    {int(bke::ProjectVariableType::INT), "INTEGER", 0, "Integer", "An integer variable"},
    {int(bke::ProjectVariableType::FLOAT), "FLOAT", 0, "Float", "A floating point variable"},
};

const Span<EnumPropertyItem> rna_enum_project_variable_type_items =
    rna_enum_project_variable_type_items_data;

static const EnumPropertyItem rna_enum_project_variable_string_subtype_items_data[] = {
    {int(bke::ProjectVariableStringSubtype::NONE), "NONE", 0, "None", "A standard string"},
    {int(bke::ProjectVariableStringSubtype::FILEPATH),
     "FILEPATH",
     0,
     "Filepath",
     "A string interpreted as a filepath. Will be used as-is (unescaped) when substituted into "
     "part of a filepath"},
};

const Span<EnumPropertyItem> rna_enum_project_variable_string_subtype_items =
    rna_enum_project_variable_string_subtype_items_data;

enum class ProjectOCIOConfig {
  Blender = 0,
  ACES_2_0_Studio = 1,
  ACES_1_3_Studio = 2,
  Path = 3,
};

static const EnumPropertyItem rna_enum_project_ocio_config_items[] = {
    {int(ProjectOCIOConfig::Blender),
     "BLENDER",
     0,
     "Blender",
     "The default Blender OpenColorIO configuration. Works with both ACES workflows "
     "and Blender specific views and color spaces"},
    {int(ProjectOCIOConfig::ACES_2_0_Studio),
     "ACES_2_0_STUDIO",
     0,
     "ACES 2.0 Studio",
     "Academy Color Encoding System 2.0, Studio Config v4.0.0. Less compatible with existing "
     "assets and add-ons, but more consistent with other applications using the same "
     "configuration"},
    {int(ProjectOCIOConfig::ACES_1_3_Studio),
     "ACES_1_3_STUDIO",
     0,
     "ACES 1.3 Studio",
     "Academy Color Encoding System 1.3, Studio Config v2.2.0. Less compatible with existing "
     "assets and add-ons, but more consistent with other applications using the same "
     "configuration"},
    {int(ProjectOCIOConfig::Path),
     "PATH",
     0,
     "Path",
     "OpenColorIO configuration from a file path or ocio:// URI"},
};

}  // namespace blender

#ifdef RNA_RUNTIME

namespace blender {

using namespace bke;

static void project_mark_dirty(bke::BlenderProject *project)
{
  BLI_assert(project != nullptr);
  bke::with_blender_project_write_lock([&] { project->is_dirty = true; });
}

/* For properties that AREN'T saved to disk as part of the project data. */
static void rna_BlenderProject_ui_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA * /*ptr*/)
{
  /* Force full redraw of all windows. */
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

/* For properties that ARE saved to disk as part of the project data. */
static void rna_BlenderProject_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
  project_mark_dirty(project);

  /* Force full redraw of all windows. */
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

/* The project name is displayed in the window title. */
static void rna_BlenderProject_name_update(Main *bmain, Scene *scene, PointerRNA *ptr)
{
  rna_BlenderProject_update(bmain, scene, ptr);

  WM_main_add_notifier(NC_WM | ND_PROJECT_CHANGED, nullptr);
}

static void rna_ProjectVariable_update(Main * /*bmain*/, Scene * /*scene*/, PointerRNA *ptr)
{
  BlenderProject *project = ptr->parent().data_as<BlenderProject>();
  BLI_assert(project != nullptr);

  project_mark_dirty(project);

  /* Force full redraw of all windows. */
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

/* --------------------------------------------------------- */

static StructRNA *rna_ProjectVariable_refine(PointerRNA *ptr)
{
  ProjectVariable *var = ptr->data_as<ProjectVariable>();

  switch (var->type_get()) {
    case ProjectVariableType::STRING:
      if (var->string_subtype_get() == ProjectVariableStringSubtype::FILEPATH) {
        return RNA_ProjectVariableFilepath;
      }
      return RNA_ProjectVariableString;
    case ProjectVariableType::INT:
      return RNA_ProjectVariableInteger;
    case ProjectVariableType::FLOAT:
      return RNA_ProjectVariableFloat;
    default:
      return RNA_UnknownType;
  }
}

static int rna_ProjectVariable_type_get(PointerRNA *ptr)
{
  int var_type;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var_type = int(var->type_get());
  });
  return var_type;
}

static void rna_ProjectVariable_name_get(PointerRNA *ptr, char *value)
{
  with_blender_project_read_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    strcpy(value, var->name_get().c_str());
  });
}

static int rna_ProjectVariable_name_length(PointerRNA *ptr)
{
  int name_length;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    name_length = var->name_get().size();
  });
  return name_length;
}

static void rna_ProjectVariable_name_set(PointerRNA *ptr, const char *value)
{
  with_blender_project_write_lock([&] {
    BlenderProject *project = ptr->parent().data_as<BlenderProject>();
    BLI_assert(project != nullptr);

    ProjectVariable *var = ptr->data_as<ProjectVariable>();

    project->rename_variable(project->find_variable_index(var), value);
  });
}

static void rna_ProjectVariable_description_get(PointerRNA *ptr, char *value)
{
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    strcpy(value, var->description_get().c_str());
  });
}

static int rna_ProjectVariable_description_length(PointerRNA *ptr)
{
  int description_length;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    description_length = var->description_get().size();
  });
  return description_length;
}

static void rna_ProjectVariable_description_set(PointerRNA *ptr, const char *value)
{
  with_blender_project_write_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var->description_set(value);
  });
}

static int rna_ProjectVariableInteger_value_get(PointerRNA *ptr)
{
  int value_int;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    value_int = var->value_int_get();
  });
  return value_int;
}

static void rna_ProjectVariableInteger_value_set(PointerRNA *ptr, int value)
{
  with_blender_project_write_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var->value_set(value);
  });
}

static float rna_ProjectVariableFloat_value_get(PointerRNA *ptr)
{
  float value_float;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    value_float = var->value_float_get();
  });
  return value_float;
}

static void rna_ProjectVariableFloat_value_set(PointerRNA *ptr, float value)
{
  with_blender_project_write_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var->value_set(value);
  });
}

static void rna_ProjectVariableString_value_get(PointerRNA *ptr, char *value)
{
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    strcpy(value, var->value_string_get().c_str());
  });
}

static int rna_ProjectVariableString_value_length(PointerRNA *ptr)
{
  int string_length;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    string_length = var->value_string_get().size();
  });
  return string_length;
}

static void rna_ProjectVariableString_value_set(PointerRNA *ptr, const char *value)
{
  with_blender_project_write_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var->value_set(StringRefNull(value));
  });
}

static int rna_ProjectVariableString_subtype_get(PointerRNA *ptr)
{
  int var_type;
  with_blender_project_read_lock([&] {
    const ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var_type = int(var->string_subtype_get());
  });
  return var_type;
}

static void rna_ProjectVariableString_subtype_set(PointerRNA *ptr, int value)
{
  /* NOTE: changes the RNA type (see #rna_ProjectVariable_refine), existing Python references
   * keep their previous type until accessed again. This is the same as changing a light's type. */
  with_blender_project_write_lock([&] {
    ProjectVariable *var = ptr->data_as<ProjectVariable>();
    var->string_subtype_set(ProjectVariableStringSubtype(value));
  });
}

/* --------------------------------------------------------- */

static void rna_BlenderProject_name_get(PointerRNA *ptr, char *value)
{
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    strcpy(value, project->get_name().c_str());
  });
}

static int rna_BlenderProject_name_length(PointerRNA *ptr)
{
  int name_length;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    name_length = project->get_name().size();
  });
  return name_length;
}

static void rna_BlenderProject_name_set(PointerRNA *ptr, const char *value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);

    StringRef name = StringRef(value);

    if (name.is_empty()) {
      /* Leave the name as-is when passed an empty (which is invalid) name. */
      return;
    }

    project->set_name(name);
  });
}

static void rna_BlenderProject_root_path_get(PointerRNA *ptr, char *value)
{
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    strcpy(value, project->get_root_path().c_str());
  });
}

static int rna_BlenderProject_root_path_length(PointerRNA *ptr)
{
  int root_path_length;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    root_path_length = project->get_root_path().size();
  });
  return root_path_length;
}

static int rna_BlenderProject_active_variable_index_get(PointerRNA *ptr)
{
  int active_variable_index;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<BlenderProject>();
    active_variable_index = project->active_variable_index;
  });
  return active_variable_index;
}

static void rna_BlenderProject_active_variable_index_set(PointerRNA *ptr, int value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = ptr->data_as<BlenderProject>();
    project->active_variable_index = value;
  });
}

static void rna_BlenderProject_active_variable_index_range(
    PointerRNA *ptr, int *min, int *max, int * /*softmin*/, int * /*softmax*/)
{
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<BlenderProject>();
    *min = 0;
    *max = project->variables.size() - 1;
  });
}

static void rna_iterator_BlenderProject_variables_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  /* Note: we use a read lock here despite `rna_iterator_array_begin()` taking
   * non-const pointers from the project, because in reality this is a read
   * operation that doesn't modify any project data. */
  bke::with_blender_project_read_lock([&] {
    bke::BlenderProject *project = ptr->data_as<BlenderProject>();
    rna_iterator_array_begin(iter,
                             ptr,
                             (void *)project->variables.begin(),
                             sizeof(std::unique_ptr<IDProperty, idprop::IDPropertyDeleter>),
                             project->variables.size(),
                             0,
                             nullptr);
  });
}

static int rna_iterator_BlenderProject_variables_length(PointerRNA *ptr)
{
  int variables_length;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    variables_length = project->variables.size();
  });
  return variables_length;
}

static PointerRNA rna_iterator_BlenderProject_variables_get(CollectionPropertyIterator *iter)
{
  PointerRNA variable;
  bke::with_blender_project_read_lock([&] {
    BLI_assert(iter->valid);

    ArrayIterator *internal = &iter->internal.array;

    std::unique_ptr<IDProperty, idprop::IDPropertyDeleter> *var_ptr_ptr =
        reinterpret_cast<std::unique_ptr<IDProperty, idprop::IDPropertyDeleter> *>(internal->ptr);

    IDProperty *var_ptr = var_ptr_ptr->get();

    variable = RNA_pointer_create_with_parent(iter->parent, RNA_ProjectVariable, var_ptr);
  });
  return variable;
}

static PointerRNA rna_ProjectVariables_new(BlenderProject *project,
                                           ReportList *reports,
                                           const char *name,
                                           int type)
{
  if (!is_valid_project_variable_name(name)) {
    BKE_reportf(reports,
                RPT_ERROR,
                "Invalid variable name '%s': name must not be empty, must not start with a digit, "
                "and must contain only alphanumeric characters and underscores.",
                name);
    return {};
  }

  PointerRNA variable;
  bke::with_blender_project_write_lock([&] {
    ProjectVariable *new_var = project->new_variable(name, ProjectVariableType(type));

    project->active_variable_index = project->variables.size() - 1;

    variable = RNA_pointer_create_with_parent(
        RNA_pointer_create_discrete(nullptr, RNA_BlenderProject, project),
        RNA_ProjectVariable,
        new_var);
  });
  project_mark_dirty(project);
  WM_main_add_notifier(NC_WINDOW, nullptr);
  return variable;
}

void rna_ProjectVariables_remove(BlenderProject *project,
                                 ReportList *reports,
                                 PointerRNA *variable_ptr)
{
  BLI_assert(ELEM(variable_ptr->type,
                  RNA_ProjectVariableString,
                  RNA_ProjectVariableFilepath,
                  RNA_ProjectVariableInteger,
                  RNA_ProjectVariableFloat));

  bke::with_blender_project_write_lock([&] {
    ProjectVariable *var = variable_ptr->data_as<ProjectVariable>();
    if (project->remove_variable(var) == -1) {
      BKE_reportf(reports, RPT_ERROR, "Variable not found in project variables.");
      return;
    }
  });
  project_mark_dirty(project);
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

void rna_ProjectVariables_move(BlenderProject *project,
                               ReportList *reports,
                               int from_index,
                               int to_index)
{
  bke::with_blender_project_write_lock([&] {
    if (from_index >= project->variables.size()) {
      BKE_reportf(reports, RPT_ERROR, "From index is out of bounds of the variable list.");
      return;
    }

    if (to_index >= project->variables.size()) {
      BKE_reportf(reports, RPT_ERROR, "To index is out of bounds of the variable list.");
      return;
    }

    project->move_variable(from_index, to_index);
  });
  project_mark_dirty(project);
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

/* --------------------------------------------------------- */

/* Purely runtime presets and enum for easily setting common configs paths from the UI. */
struct ProjectOCIOConfigPreset {
  ProjectOCIOConfig value;
  const char *uri;
};

static const ProjectOCIOConfigPreset project_ocio_config_presets[] = {
    {ProjectOCIOConfig::ACES_1_3_Studio, "ocio://studio-config-v2.2.0_aces-v1.3_ocio-v2.4"},
    {ProjectOCIOConfig::ACES_2_0_Studio, "ocio://studio-config-v4.0.0_aces-v2.0_ocio-v2.5"},
};

static int rna_BlenderProject_ocio_config_get(PointerRNA *ptr)
{
  ProjectOCIOConfig ocio_config = ProjectOCIOConfig::Path;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    if (project->ocio_config_use_path) {
      return;
    }

    /* Determine preset from the path. */
    const StringRefNull path = project->get_ocio_config_path();
    if (path.is_empty()) {
      ocio_config = ProjectOCIOConfig::Blender;
      return;
    }
    for (const auto &preset : project_ocio_config_presets) {
      if (path == preset.uri) {
        ocio_config = preset.value;
        return;
      }
    }
  });
  return int(ocio_config);
}

static void rna_BlenderProject_ocio_config_set(PointerRNA *ptr, const int value)
{
  const ProjectOCIOConfig ocio_config = ProjectOCIOConfig(value);
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();

    /* Keep the existing path for the user to edit, even if it matches a preset. */
    project->ocio_config_use_path = ocio_config == ProjectOCIOConfig::Path;
    if (ocio_config == ProjectOCIOConfig::Path) {
      return;
    }

    StringRefNull path = "";
    for (const auto &preset : project_ocio_config_presets) {
      if (ocio_config == preset.value) {
        path = preset.uri;
        break;
      }
    }
    if (project->get_ocio_config_path() != path) {
      project->set_ocio_config_path(path);
    }
  });
}

static void rna_BlenderProject_ocio_config_path_get(PointerRNA *ptr, char *value)
{
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    strcpy(value, project->get_ocio_config_path().c_str());
  });
}

static int rna_BlenderProject_ocio_config_path_length(PointerRNA *ptr)
{
  int ocio_config_path_length;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    ocio_config_path_length = project->get_ocio_config_path().size();
  });
  return ocio_config_path_length;
}

static void rna_BlenderProject_ocio_config_path_set(PointerRNA *ptr, const char *value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    project->set_ocio_config_path(value);
  });
}

static std::optional<std::string> rna_BlenderProject_ocio_config_path_filter(
    const bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/)
{
  return "*.ocio";
}

static void rna_BlenderProject_splash_image_path_get(PointerRNA *ptr, char *value)
{
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    strcpy(value, project->get_splash_image_path().c_str());
  });
}

static int rna_BlenderProject_splash_image_path_length(PointerRNA *ptr)
{
  int splash_image_path_length;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    splash_image_path_length = project->get_splash_image_path().size();
  });
  return splash_image_path_length;
}

static void rna_BlenderProject_splash_image_path_set(PointerRNA *ptr, const char *value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = ptr->data_as<bke::BlenderProject>();
    project->set_splash_image_path(value);
  });
}

static std::optional<std::string> rna_BlenderProject_splash_image_path_filter(
    const bContext * /*C*/, PointerRNA * /*ptr*/, PropertyRNA * /*prop*/)
{
  return "*.png;*.jpg;*.jpeg;*.webp";
}

static bool rna_BlenderProject_is_dirty_get(PointerRNA *ptr)
{
  bool is_dirty;
  bke::with_blender_project_read_lock([&] {
    bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    is_dirty = project->is_dirty;
  });
  return is_dirty;
}

static void rna_BlenderProject_is_dirty_set(PointerRNA *ptr, bool value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    project->is_dirty = value;
  });
}

static bool skip_assetlist_item(CollectionPropertyIterator * /*iter*/, void *data)
{
  bUserAssetLibrary *asset_library = static_cast<bUserAssetLibrary *>(data);
  return !(asset_library->flag & ASSET_LIBRARY_PROJECT_DEFINED);
}

static void rna_BlenderProject_asset_library_list_begin(CollectionPropertyIterator *iter,
                                                        PointerRNA *ptr)
{
  rna_iterator_listbase_begin(iter, ptr, &U.asset_libraries, skip_assetlist_item);
}

static int rna_BlenderProject_active_asset_library_get(PointerRNA *ptr)
{
  int active_index;
  bke::with_blender_project_read_lock([&] {
    const bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    active_index = project->active_asset_library_index;
  });
  return active_index;
}

static void rna_BlenderProject_active_asset_library_set(PointerRNA *ptr, int value)
{
  bke::with_blender_project_write_lock([&] {
    bke::BlenderProject *project = static_cast<bke::BlenderProject *>(ptr->data);
    project->active_asset_library_index = value;
  });
}

static bUserAssetLibrary *rna_BlenderProject_asset_library_new(const bContext *C,
                                                               const char *name,
                                                               const char *directory,
                                                               const char *uuid_str,
                                                               const char *remote_url)
{
  /* Keep this function in sync with the logic in project_asset_library_add in
   * blender_project_config.cc. */

  bUserAssetLibrary *new_library;
  Main *bmain = CTX_data_main(C);
  const bool is_remote = remote_url && remote_url[0];

  BKE_blender_project_write_callback(bmain, [&](bke::BlenderProject *project) {
    std::optional<UUID> uuid = {};
    bool invalid_uuid = false;
    if (uuid_str) {
      try {
        uuid = UUID(uuid_str);
      }
      catch (const std::runtime_error &) {
        invalid_uuid = true;
      }
    }

    const bool path_is_template = true;
    const std::string directory_str = BKE_blender_project_path_make_relative(
        directory ? directory : "", path_is_template, *project);

    new_library = ED_userpref_asset_library_new(C,
                                                name ? name : "",
                                                is_remote ? remote_url : directory_str.c_str(),
                                                is_remote ? bUserAssetLibraryAddType::Remote :
                                                            bUserAssetLibraryAddType::Local,
                                                true,
                                                uuid,
                                                {});
    if (invalid_uuid) {
      /* User passed an invalid UUID, disable the library and set the invalid_uuid string so we can
       * notify the user about this in the UI.
       */
      new_library->flag |= ASSET_LIBRARY_DISABLED;
      new_library->invalid_uuid = BLI_strdup(uuid_str);
    }

    int project_asset_index = -1;
    for (bUserAssetLibrary &library : U.asset_libraries) {
      if (library.flag & ASSET_LIBRARY_PROJECT_DEFINED) {
        project_asset_index++;
      }
      if (&library == new_library) {
        break;
      }
    }

    project->active_asset_library_index = project_asset_index;
    project->is_dirty = true;
  });
  /* Force full redraw of all windows. (No notifier to redraw just the project asset windows yet)
   */
  WM_main_add_notifier(NC_WINDOW, nullptr);
  return new_library;
}

static void rna_BlenderProject_asset_library_remove(bContext *C,
                                                    ReportList *reports,
                                                    PointerRNA *ptr)
{
  bUserAssetLibrary *library = static_cast<bUserAssetLibrary *>(ptr->data);
  Main *bmain = CTX_data_main(C);

  BKE_blender_project_write_callback(bmain, [&](bke::BlenderProject *project) {
    if (BLI_findindex(&U.asset_libraries, library) == -1) {
      BKE_report(reports, RPT_ERROR, "Asset Library not found");
      return;
    }

    ED_userpref_asset_library_remove(C, library);

    int count_remaining = 0;
    for (bUserAssetLibrary &library : U.asset_libraries) {
      if (library.flag & ASSET_LIBRARY_PROJECT_DEFINED) {
        count_remaining++;
      }
    }
    CLAMP(project->active_asset_library_index, 0, count_remaining - 1);

    ptr->invalidate();
    project->is_dirty = true;
  });
  /* Force full redraw of all windows.(No notifier to redraw just the project asset windows yet) */
  WM_main_add_notifier(NC_WINDOW, nullptr);
}

}  // namespace blender

#else

namespace blender {

static void rna_def_project_variable_string_props(rna::StructBuilder srna,
                                                  PropertySubType value_subtype)
{
  srna.add_string("value", value_subtype)
      .label("Value")
      .description("The variable's string/path value")
      .funcs("rna_ProjectVariableString_value_get",
             "rna_ProjectVariableString_value_length",
             "rna_ProjectVariableString_value_set")
      .update("rna_ProjectVariable_update");

  srna.add_enum("subtype")
      .label("Subtype")
      .description("The string variable's subtype")
      .items(rna_enum_project_variable_string_subtype_items)
      .funcs("rna_ProjectVariableString_subtype_get", "rna_ProjectVariableString_subtype_set")
      .update("rna_ProjectVariable_update");
}

static void rna_def_project_variable_string(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariableString", "ProjectVariable");
  srna.label("String Project Variable").description("A project variable of type string");
  rna_def_project_variable_string_props(srna, PROP_NONE);
}

/**
 * File paths may not be valid UTF8, which Python only supports for file-path sub-types.
 * A separate type is needed since a property's sub-type can't differ per variable.
 */
static void rna_def_project_variable_filepath(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariableFilepath", "ProjectVariable");
  srna.label("Filepath Project Variable")
      .description("A project variable of type string with the filepath sub-type");
  rna_def_project_variable_string_props(srna, PROP_FILEPATH);
}

static void rna_def_project_variable_integer(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariableInteger", "ProjectVariable");
  srna.label("Integer Project Variable").description("A project variable of type integer");

  srna.add_int("value")
      .label("Value")
      .description("The variable's integer value")
      .funcs("rna_ProjectVariableInteger_value_get", "rna_ProjectVariableInteger_value_set")
      .update("rna_ProjectVariable_update");
}

static void rna_def_project_variable_float(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariableFloat", "ProjectVariable");
  srna.label("Float Project Variable").description("A project variable of type float");

  srna.add_float("value")
      .label("Value")
      .description("The variable's float value")
      .funcs("rna_ProjectVariableFloat_value_get", "rna_ProjectVariableFloat_value_set")
      .update("rna_ProjectVariable_update");
}

static void rna_def_project_variable(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariable");
  srna.label("Blender Project Variable").refine_func("rna_ProjectVariable_refine");

  srna.add_enum("type")
      .label("Type")
      .description("The variable's data type")
      .items(rna_enum_project_variable_type_items)
      .funcs("rna_ProjectVariable_type_get")
      .editable(false);

  srna.add_string("name")
      .name_property()
      .label("Name")
      .description(
          "The variable's name. Must not start with a digit, and must contain "
          "only alphanumeric characters and underscores")
      .funcs("rna_ProjectVariable_name_get",
             "rna_ProjectVariable_name_length",
             "rna_ProjectVariable_name_set")
      .update("rna_ProjectVariable_update");

  srna.add_string("description")
      .label("Description")
      .description("Description of the variable (e.g. purpose, semantics, etc.)")
      .funcs("rna_ProjectVariable_description_get",
             "rna_ProjectVariable_description_length",
             "rna_ProjectVariable_description_set")
      .update("rna_ProjectVariable_update");

  /* Define ProjectVariable subtypes. */
  rna_def_project_variable_string(brna);
  rna_def_project_variable_filepath(brna);
  rna_def_project_variable_integer(brna);
  rna_def_project_variable_float(brna);
}

static void rna_def_ProjectVariables(BlenderRNA *brna, rna::CollectionPropertyBuilder cprop)
{

  cprop.srna("ProjectVariables");
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectVariables");
  srna.sdna("BlenderProject")
      .label("Project Variables")
      .description("Collection of project variables");

  /* BlenderProject.variables.new(...) */
  rna::FunctionBuilder func = srna.add_function("new", "rna_ProjectVariables_new");
  func.description("Add a new variable to the project").use_reports();
  func.add_string("name")
      .label("Name")
      .description("Name of the new variable")
      .default_value("Variable")
      .required();
  func.add_enum("type")
      .label("Variable Type")
      .description("The data type of the variable")
      .items(rna_enum_project_variable_type_items)
      .default_value(int(eIDPropertyType::IDP_STRING));
  func.add_pointer("variable")
      .struct_type("ProjectVariable")
      .label("")
      .description("Newly created project variable")
      .rna_pointer()
      .function_return();

  /* BlenderProject.variables.remove(variable) */
  func = srna.add_function("remove", "rna_ProjectVariables_remove");
  func.use_reports().description("Remove a variable from the project");
  func.add_pointer("variable")
      .struct_type("ProjectVariable")
      .label("Variable")
      .description("The variable to remove")
      .required()
      .rna_pointer();

  /* BlenderProject.variables.move(from_index, to_index) */
  func = srna.add_function("move", "rna_ProjectVariables_move");
  func.use_reports().description(
      "Move a variable from one position to another in the list of variables");
  func.add_int("from_index")
      .label("From Index")
      .description("The index of the variable to move")
      .range(0, INT_MAX)
      .required();
  func.add_int("to_index")
      .label("To Index")
      .description("The index to move the variable to")
      .range(0, INT_MAX)
      .required();
}

static void rna_def_project_asset_library_collection(BlenderRNA *brna,
                                                     rna::CollectionPropertyBuilder cprop)
{
  cprop.srna("ProjectAssetLibraryCollection");
  rna::StructBuilder srna = rna::add_struct(brna, "ProjectAssetLibraryCollection");
  srna.label("Project Asset Libraries").description("Collection of project asset libraries");

  rna::FunctionBuilder func = srna.add_function("new", "rna_BlenderProject_asset_library_new");
  func.use_context().no_self().description("Add a new Project Asset Library");
  func.add_string("name").label("Name").maxlength(sizeof(bUserAssetLibrary::name));
  func.add_string("directory").label("Directory").maxlength(sizeof(bUserAssetLibrary::dirpath));
  func.add_string("uuid").label("UUID").maxlength(sizeof(bUserAssetLibrary::uuid));
  func.add_string("remote_url")
      .label("Remote URL")
      .description("When set, add a remote asset library instead of a local directory")
      .maxlength(sizeof(bUserAssetLibrary::remote_url));
  /* return type */
  func.add_pointer("library")
      .struct_type("ProjectAssetLibrary")
      .label("")
      .description("Newly added asset library")
      .function_return();

  func = srna.add_function("remove", "rna_BlenderProject_asset_library_remove");
  func.use_context().use_reports().no_self().description("Remove a Project Asset Library");
  func.add_pointer("library")
      .struct_type("ProjectAssetLibrary")
      .label("")
      .never_null()
      .required()
      .rna_pointer_ref();
}

static void rna_def_blender_project(BlenderRNA *brna)
{
  rna::StructBuilder srna = rna::add_struct(brna, "BlenderProject");
  srna.label("Blender Project");

  PropertyRNA *prop;
  srna.add_bool("is_dirty")
      .funcs("rna_BlenderProject_is_dirty_get", "rna_BlenderProject_is_dirty_set")
      .label("Dirty")
      .description("Whether the project has unsaved changes")
      .update("rna_BlenderProject_ui_update");

  srna.add_string("name")
      .funcs("rna_BlenderProject_name_get",
             "rna_BlenderProject_name_length",
             "rna_BlenderProject_name_set")
      .label("Name")
      .description("The project's name")
      .name_property()
      .update("rna_BlenderProject_name_update");

  srna.add_string("root_path", PROP_DIRPATH)
      .maxlength(FILE_MAX)
      .editable(false)
      .funcs("rna_BlenderProject_root_path_get", "rna_BlenderProject_root_path_length")
      .label("Root Folder")
      .description("The path to the root folder of the project");

  srna.add_enum("ocio_config")
      .items(rna_enum_project_ocio_config_items)
      .funcs("rna_BlenderProject_ocio_config_get", "rna_BlenderProject_ocio_config_set")
      .label("OpenColorIO Configuration")
      .description("OpenColorIO configuration to use for this project")
      .update("rna_BlenderProject_ui_update");

  srna.add_string("ocio_config_path", PROP_FILEPATH)
      .maxlength(FILE_MAX)
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_PROJECT)
      .funcs("rna_BlenderProject_ocio_config_path_get",
             "rna_BlenderProject_ocio_config_path_length",
             "rna_BlenderProject_ocio_config_path_set")
      .filepath_filter_func("rna_BlenderProject_ocio_config_path_filter")
      .label("OpenColorIO Configuration Path")
      .description(
          "Path to the OpenColorIO configuration to use for this project. May be an absolute file "
          "path, project relative path with {project_root}, or an ocio:// built-in OpenColorIO "
          "config")
      .update("rna_BlenderProject_update");

  srna.add_string("splash_image_path", PROP_FILEPATH)
      .maxlength(FILE_MAX)
      .path_supports_templates()
      .path_template_type(PROP_VARIABLES_PROJECT)
      .funcs("rna_BlenderProject_splash_image_path_get",
             "rna_BlenderProject_splash_image_path_length",
             "rna_BlenderProject_splash_image_path_set")
      .filepath_filter_func("rna_BlenderProject_splash_image_path_filter")
      .label("Splash Artwork")
      .description(
          "Image to show in the splash screen for this project. Expected size is 1000x500 pixels")
      .update("rna_BlenderProject_update");

  srna.add_int("active_variable_index")
      .funcs("rna_BlenderProject_active_variable_index_get",
             "rna_BlenderProject_active_variable_index_set",
             "rna_BlenderProject_active_variable_index_range")
      .label("Active Project Variable")
      .description("Index of the currently active variable in the UI");

  /* Collection properties. */
  prop = srna.add_collection("variables")
             .struct_type("ProjectVariable")
             .funcs("rna_iterator_BlenderProject_variables_begin",
                    "rna_iterator_array_next",
                    "rna_iterator_array_end",
                    "rna_iterator_BlenderProject_variables_get",
                    "rna_iterator_BlenderProject_variables_length")
             .label("Project Variables")
             .description("The variables in this project");
  rna_def_ProjectVariables(brna, prop);

  prop = srna.add_collection("asset_libraries")
             .funcs("rna_BlenderProject_asset_library_list_begin",
                    "rna_iterator_listbase_next",
                    "rna_iterator_listbase_end",
                    "rna_iterator_listbase_get")
             .struct_type("ProjectAssetLibrary")
             .label("Project Asset Libraries");

  rna_def_project_asset_library_collection(brna, prop);

  srna.add_int("active_asset_library")
      .funcs("rna_BlenderProject_active_asset_library_get",
             "rna_BlenderProject_active_asset_library_set")
      .label("Active Asset Library")
      .description("Index of the asset library being edited in the Project Settings UI");
}

void RNA_def_blender_project(BlenderRNA *brna)
{
  rna_def_project_variable(brna);
  rna_def_blender_project(brna);
}

}  // namespace blender

#endif
