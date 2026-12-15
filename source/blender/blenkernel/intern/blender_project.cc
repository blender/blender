/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup bke
 */

#include <map>
#include <mutex>
#include <shared_mutex>
#include <vector>

#include "BKE_blender_project.hh"
#include "BKE_global.hh"
#include "BKE_main.hh"
#include "BKE_path_templates.hh"
#include "BKE_preferences.h"
#include "BKE_recents.hh"
#include "BKE_toml_byte_string.hh"

#include "BLI_fileops.hh"
#include "BLI_function_ref.hh"
#include "BLI_listbase.hh"
#include "BLI_path_utils.hh"
#include "BLI_string.hh"
#include "BLI_string_ref.hh"
#include "BLI_string_utf8.hh"
#include "BLI_string_utils.hh"

#include "RNA_types.hh"

#include "DNA_asset_types.h"
#include "DNA_userdef_types.h"

namespace blender {

/**
 * Get a reference to the global Blender project.
 *
 * As a general rule, the project's mutex should be held while accessing this to
 * prevent data races. The public APIs `BKE_blender_project_read_callback()` and
 * `BKE_blender_project_write_callback()` enforce this (if not abused) and should be
 * used where possible.
 *
 * \see get_project_mutex()
 *
 * \see BKE_blender_project_read_callback()
 *
 * \see BKE_blender_project_write_callback()
 */
static std::optional<bke::BlenderProject> &get_project()
{
  /* Construct on First Use idiom. */
  static std::optional<bke::BlenderProject> project;

  return project;
}

/**
 * Get a reference to the global Blender project's mutex.
 *
 * \see get_project()
 */
static std::shared_mutex &get_project_mutex()
{
  /* Construct on First Use idiom. */
  static std::shared_mutex project_mutex;

  return project_mutex;
}

namespace bke {

ProjectVariable::ProjectVariable(StringRef name, ProjectVariableType type)
{
  /* This variable is a hack to get around IDProperties having no value-based APIs for property
   * creation, only pointer-based. We free this after copying its data to `this`. */
  IDProperty *tmp_property;

  /* Guard against invalid types, in case of enum casts from integers.
   * We could instead do this as the `default` case in the switch below, but
   * then we don't get nice compiler warnings if someone adds a type but
   * forgets to handle it here. */
  BLI_assert(ELEM(
      type, ProjectVariableType::INT, ProjectVariableType::FLOAT, ProjectVariableType::STRING));

  switch (type) {
    case ProjectVariableType::INT: {
      IDPropertyTemplate prop_template{0};
      prop_template.i = 0;
      tmp_property = IDP_New(eIDPropertyType::IDP_INT, &prop_template, name, eIDPropertyFlag(0));
      break;
    }

    case ProjectVariableType::FLOAT: {
      IDPropertyTemplate prop_template{0};
      prop_template.f = 0.0f;
      tmp_property = IDP_New(eIDPropertyType::IDP_FLOAT, &prop_template, name, eIDPropertyFlag(0));
      break;
    }

    case ProjectVariableType::STRING: {
      tmp_property = IDP_NewString("", name, eIDPropertyFlag(0));
      break;
    }
  }

  IDP_ui_data_ensure(tmp_property);
  tmp_property->ui_data->description = BLI_strdup("");

  this->prop() = *tmp_property;

  /* Shallow delete, so the pointers copied to `this` remain valid. */
  MEM_delete_void(static_cast<void *>(tmp_property));
}

ProjectVariable::~ProjectVariable()
{
  IDP_ClearProperty(this);
}

ProjectVariable::ProjectVariable(ProjectVariable &&other) noexcept
{
  this->prop() = other.prop();
  other.prop() = {};
}

ProjectVariable &ProjectVariable::operator=(ProjectVariable &&other) noexcept
{
  if (this != &other) {
    IDP_ClearProperty(this);
    this->prop() = other.prop();
    other.prop() = {};
  }
  return *this;
}

StringRefNull ProjectVariable::name_get() const
{
  return StringRefNull(this->name);
}

ProjectVariableType ProjectVariable::type_get() const
{
  return ProjectVariableType(this->type);
}

ProjectVariableStringSubtype ProjectVariable::string_subtype_get() const
{
  return ProjectVariableStringSubtype(this->ui_data->rna_subtype);
}

void ProjectVariable::string_subtype_set(ProjectVariableStringSubtype type)
{
  BLI_assert(this->type_get() == ProjectVariableType::STRING);
  this->ui_data->rna_subtype = PropertySubType(type);
  if (type == ProjectVariableStringSubtype::NONE) {
    /* Unlike paths, strings must be valid UTF8. */
    std::string value = this->value_string_get();
    if (const int stripped = BLI_str_utf8_invalid_strip(value.data(), value.size())) {
      value.resize(value.size() - stripped);
      this->value_set(value);
    }
  }
}

StringRefNull ProjectVariable::value_string_get() const
{
  return StringRefNull(IDP_string_get(this));
}

int ProjectVariable::value_int_get() const
{
  return IDP_int_get(this);
}

float ProjectVariable::value_float_get() const
{
  return IDP_float_get(this);
}

void ProjectVariable::value_set(StringRefNull value)
{
  IDP_AssignString(this, value.c_str());
}

void ProjectVariable::value_set(int value)
{
  IDP_int_set(this, value);
}

void ProjectVariable::value_set(float value)
{
  IDP_float_set(this, value);
}

StringRefNull ProjectVariable::description_get() const
{
  if (this->ui_data->description == nullptr) {
    return StringRefNull();
  }
  return StringRefNull(this->ui_data->description);
}

void ProjectVariable::description_set(StringRef description)
{
  MEM_delete(this->ui_data->description);
  this->ui_data->description = MEM_new_array<char>(description.size() + 1,
                                                   "ProjectVariable description");
  description.copy_unsafe(this->ui_data->description);
}

void BlenderProject::set_name(StringRef name)
{
  BLI_assert(!name.is_empty());

  this->name_ = name;

  this->is_dirty = true;
}

void BlenderProject::set_root_path(StringRef root_path)
{
  BLI_assert(!root_path.is_empty());

  this->root_path_ = root_path;

  this->is_dirty = true;
}

void BlenderProject::set_ocio_config_path(StringRef ocio_config_path)
{
  this->ocio_config_path_ = ocio_config_path;

  this->is_dirty = true;
}

void BlenderProject::set_splash_image_path(StringRef splash_image_path)
{
  this->splash_image_path_ = splash_image_path;

  this->is_dirty = true;
}

StringRefNull BlenderProject::get_name() const
{
  return StringRefNull(this->name_);
}

StringRefNull BlenderProject::get_root_path() const
{
  return StringRefNull(this->root_path_);
}

StringRefNull BlenderProject::get_ocio_config_path() const
{
  return StringRefNull(this->ocio_config_path_);
}

StringRefNull BlenderProject::get_splash_image_path() const
{
  return StringRefNull(this->splash_image_path_);
}

int BlenderProject::find_variable_index(ProjectVariable *var)
{
  BLI_assert(var != nullptr);
  if (var == nullptr) {
    return -1;
  }

  for (int i : this->variables.index_range()) {
    if (this->variables[i].get() == var) {
      return i;
    }
  }

  return -1;
}

ProjectVariable *BlenderProject::new_variable(StringRef name, ProjectVariableType type)
{
  const std::string new_name = ensure_is_valid_project_variable_name(name);

  this->variables.append(std::make_unique<ProjectVariable>("", type));
  this->rename_variable(this->variables.size() - 1, new_name); /* Also ensures name uniqueness. */

  this->is_dirty = true;

  return this->variables.last().get();
}

int BlenderProject::remove_variable(ProjectVariable *var)
{
  const int index = this->find_variable_index(var);
  if (index == -1) {
    return -1;
  }

  this->variables.remove(index);

  if (this->active_variable_index > index) {
    this->active_variable_index -= 1;
  }
  this->active_variable_index = std::min(this->active_variable_index,
                                         int(this->variables.size() - 1));

  this->is_dirty = true;
  return index;
}

void BlenderProject::move_variable(int from_index, int to_index)
{
  BLI_assert(from_index < this->variables.size());
  BLI_assert(to_index < this->variables.size());

  /* No-op. */
  if (from_index == to_index) {
    return;
  }

  if (from_index < to_index) {
    std::rotate(this->variables.data() + from_index,
                this->variables.data() + from_index + 1,
                this->variables.data() + to_index + 1);
  }
  else if (from_index > to_index) {
    std::rotate(this->variables.data() + to_index,
                this->variables.data() + from_index,
                this->variables.data() + from_index + 1);
  }

  this->is_dirty = true;
}

void BlenderProject::rename_variable(int variable_index, StringRef name)
{
  BLI_assert(variable_index >= 0 && variable_index < this->variables.size());
  if (variable_index < 0 || variable_index >= this->variables.size()) {
    return;
  }

  const std::string new_name = ensure_is_valid_project_variable_name(name);

  auto is_variable_name_used = [&](StringRef name) -> bool {
    for (int i = 0; i < this->variables.size(); i++) {
      if (i == variable_index) {
        /* Skip the variable we're renaming. */
        continue;
      }

      if (this->variables[i]->name_get() == name) {
        return true;
      }
    }

    return false;
  };

  this->variables[variable_index]->prop().name[0] = '\0';
  BLI_uniquename_cb(
      is_variable_name_used,
      new_name.c_str(),
      '_',
      MutableCStr(this->variables[variable_index]->prop().name, sizeof(IDProperty::name)));
}

void with_blender_project_read_lock(FunctionRef<void()> lambda)
{
  std::shared_lock<std::shared_mutex> lock(get_project_mutex());
  lambda();
}

void with_blender_project_write_lock(FunctionRef<void()> lambda)
{
  std::unique_lock<std::shared_mutex> lock(get_project_mutex());
  lambda();
}

bool is_valid_project_variable_name(StringRef name)
{
  return name == ensure_is_valid_project_variable_name(name);
}

std::string ensure_is_valid_project_variable_name(StringRef name)
{
  std::string new_name(name);

  /* Shouldn't be empty. */
  if (new_name.size() == 0) {
    new_name.push_back('_');
  }

  /* Shouldn't start with a numerical digit. */
  if (new_name[0] >= '0' && new_name[0] <= '9') {
    new_name[0] = '_';
  }

  /* All characters should be alphanumeric or underscore.
   *
   * Note: this is utf8-safe because all non-ascii characters get substituted,
   * and thus any multi-byte code points just end up as multiple underscores
   * rather than being e.g. only partially substituted. This perhaps isn't a
   * pleasing result in some cases, but the string always ends up being valid
   * utf8.
   */
  for (int i = 0; i < new_name.size(); i++) {
    const char c = new_name[i];
    const bool is_valid_identifier_char = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                                          (c >= '0' && c <= '9') || c == '_';
    if (!is_valid_identifier_char) {
      new_name[i] = '_';
    }
  }

  return new_name;
}

}  // namespace bke

std::string BKE_is_path_inside_blender_project(const char *path)
{
  char project_root_path[FILE_MAX];
  if (BLI_is_file(path)) {
    BLI_path_split_dir_part(path, project_root_path);
  }
  else {
    /* Note this function is used for paths that don't yet exist. We still
     * check its parent directories then. */
    STRNCPY(project_root_path, path);
  }

  bool found_project = false;
  char project_root_path_test[FILE_MAX];

  /* Loop as long as project_root_path has a parent dir.
   * Stop if project_root_path contains a .blender_project folder.
   */
  do {
    STRNCPY(project_root_path_test, project_root_path);
    BLI_path_append(project_root_path_test, BLENDER_PROJECT_CONFIG_DIR);
    found_project = BLI_is_dir(project_root_path_test);
  } while (!found_project && BLI_path_parent_dir(project_root_path));

  if (found_project) {
    /* Ensure that we don't have a trailing slash in the path.
     * IE, we always return "/my/folder" and not "/my/folder/".
     */
    BLI_path_slash_rstrip(project_root_path);
    return project_root_path;
  }
  return "";
}

bke::BlenderProject *BKE_blender_project_get(const Main *bmain)
{
  if (bmain == nullptr || !bmain->is_part_of_project) {
    return nullptr;
  }

  std::optional<bke::BlenderProject> &project = get_project();
  if (!project.has_value()) {
    return nullptr;
  }

  return &*project;
}

bool BKE_blender_project_init(StringRef name, StringRef root_path)
{
  if (name.is_empty() || root_path.is_empty()) {
    return false;
  }

  BKE_blender_project_clear();

  bke::with_blender_project_write_lock([&] {
    std::optional<bke::BlenderProject> &project = get_project();

    project = bke::BlenderProject();

    project->set_name(name);
    project->set_root_path(root_path);
  });

  return true;
}

void BKE_blender_project_refresh(Main *bmain, const char *filepath)
{
  if (!bmain || !filepath[0]) {
    return;
  }

  const std::string new_root_path = BKE_is_path_inside_blender_project(filepath);
  if (new_root_path.empty()) {
    /* The current .blend file is not located in any project, clear the active project. */
    BKE_blender_project_clear();
    return;
  }

  bke::BlenderProject *project = BKE_blender_project_get(bmain);
  if (project != nullptr && new_root_path == project->get_root_path()) {
    /* Same project as before, do nothing. */
    return;
  }

  BKE_blender_project_clear();

  /* Load the new project. */
  BKE_blender_project_init_from_root_path(bmain, new_root_path);
}

void BKE_blender_project_clear()
{
  bke::with_blender_project_write_lock([&] {
    std::optional<bke::BlenderProject> &project = get_project();

    for (auto &user_library : U.asset_libraries.items_mutable()) {
      if ((user_library.flag & ASSET_LIBRARY_PROJECT_DEFINED)) {
        /* Usually we also poke some UI code when removing asset libraries.
         * However this should be fine as the UI should be refreshed when
         * we are in the process of clearing out the project data.
         */
        BKE_preferences_asset_library_remove(&U, &user_library);
      }
    }

    project = std::nullopt;
  });
}

std::string BKE_blender_project_path_make_relative(const StringRef path,
                                                   const bool path_is_template,
                                                   const bke::BlenderProject &project)
{
  const std::string path_str = path;
  const std::string path_escaped = path_is_template ? path_str :
                                                      BKE_path_template_escape(path_str);

  /* If a path is blend file relative or not an absolute regular file path, keep it unchanged. */
  if (BLI_path_is_rel(path_str.c_str()) || !BLI_path_is_abs_from_cwd(path_str.c_str())) {
    return path_escaped;
  }

  /* Compare against the root in the same form as the path. */
  const std::string root = path_is_template ? BKE_path_template_escape(project.get_root_path()) :
                                              std::string(project.get_root_path());

  const bool walk_up = false;
  char path_relative[FILE_MAX];
  if (!BLI_path_relative_to(path_str.c_str(), root.c_str(), walk_up, path_relative)) {
    return path_escaped;
  }
  if (path_relative[0] == '\0') {
    return "{project_root}";
  }

  /* Forward slashes for project configuration portability. */
  BLI_path_slash_forward_from_native(path_relative);
  const std::string path_relative_escaped = path_is_template ?
                                                std::string(path_relative) :
                                                BKE_path_template_escape(path_relative);
  return "{project_root}/" + path_relative_escaped;
}

std::string BKE_blender_project_path_resolve(const StringRef path,
                                             const bke::BlenderProject &project)
{
  /* Resolve path templates. */
  char path_expanded[FILE_MAX];
  path.copy_bytes_truncated(path_expanded);

  bke::path_templates::VariableMap variables;
  BKE_add_template_variables_for_project(variables, project);
  if (!BKE_path_apply_template(path_expanded, variables).is_empty()) {
    return "";
  }

  /* Require absolute path, and no // blend file relative path. */
  if (BLI_path_is_rel(path_expanded) || !BLI_path_is_abs_from_cwd(path_expanded)) {
    return "";
  }

  return path_expanded;
}

bool BKE_blender_project_dir_is_project(StringRef path)
{
  const std::string project_config_dir = path + SEP_STR + BLENDER_PROJECT_CONFIG_DIR;

  return BLI_is_dir(project_config_dir.c_str());
}

/* -------------------------------------------------------------------- */
/** \name Recent Projects
 *
 * Stored in #BLENDER_RECENTS_FILE.
 * \{ */

/* Stored as `{name = "...", path = "..."}` tables. */
using RecentProjectsTOML = std::vector<std::map<std::string, bke::TomlByteString>>;

Vector<RecentProject> BKE_blender_project_recent_get()
{
  Vector<RecentProject> projects;
  for (const auto &item : recents::Section("project").get<RecentProjectsTOML>("recent")) {
    const auto path = item.find("path");
    if (path == item.end() || path->second.empty()) {
      continue;
    }
    const auto name = item.find("name");
    std::string project_name = (name != item.end() && !name->second.empty()) ?
                                   std::string(name->second) :
                                   BLI_path_basename(path->second.c_str());
    /* Labels must be valid UTF8, unlike the folder name used when there is no name.
     * Substitute rather than strip, as stripping could remove all text. */
    BLI_str_utf8_invalid_substitute(project_name.data(), project_name.size(), '_');
    projects.append({path->second, std::move(project_name)});
  }
  return projects;
}

static void recent_projects_set(const Span<RecentProject> projects)
{
  RecentProjectsTOML items;
  for (const RecentProject &project : projects) {
    items.push_back({{"name", project.name}, {"path", project.path}});
  }

  recents::Section section("project");
  if (section.get<RecentProjectsTOML>("recent") != items) {
    section.set("recent", items);
    recents::save();
  }
}

void BKE_blender_project_recent_update(const Main *bmain)
{
  const std::optional<RecentProject> active = BKE_blender_project_read_callback(
      bmain, [](const bke::BlenderProject *project) -> std::optional<RecentProject> {
        if (project == nullptr) {
          return std::nullopt;
        }
        char path[FILE_MAX];
        STRNCPY(path, project->get_root_path().c_str());
        BLI_path_normalize(path);
        BLI_path_slash_rstrip(path);
        return RecentProject{path, project->get_name()};
      });
  if (!active) {
    return;
  }

  Vector<RecentProject> projects = BKE_blender_project_recent_get();
  projects.remove_if([&](const RecentProject &project) {
    return BLI_path_cmp(project.path.c_str(), active->path.c_str()) == 0;
  });
  projects.insert(0, *active);

  if (projects.size() > U.recent_files) {
    projects.resize(U.recent_files);
  }
  recent_projects_set(projects);
}

void BKE_blender_project_recent_clear(const bool only_missing)
{
  Vector<RecentProject> projects = BKE_blender_project_recent_get();
  projects.remove_if([&](const RecentProject &project) {
    return !only_missing || !BKE_blender_project_dir_is_project(project.path);
  });
  recent_projects_set(projects);
}

/** \} */

}  // namespace blender
