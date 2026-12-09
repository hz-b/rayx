/**
 *  @file
 *  @brief Where rayx reads its data from: the material tables.
 */

#pragma once

#include <filesystem>

#include "rayx/BuildConfig.h"

namespace rayx {

/**
 *  Adds a directory to search for rayx's data, a directory holding nff/ with the material tables.
 *
 *  Optional. rayx takes the first directory that holds nff/, searching those added here in the order they were added,
 *  then
 *  - Data/ next to librayx-core, where building rayx puts it
 *  - the Data/ of an installed rayx, relative to librayx-core: <prefix>/share/RAYX/Data for <prefix>/lib/librayx-core.so
 *    on Linux, for any <prefix> rayx was installed to
 *  - Data/ next to the running executable
 *
 *  Building rayx puts Data/ next to librayx-core, and installing it puts it at <prefix>/share/RAYX/Data. A project
 *  including rayx with cmake puts it next to its own targets with rayx_copy_data(<target>): needed for an executable
 *  linking librayx-core statically, and for anything moved or packaged with its data.
 *
 *  Add directories before the first trace: the data is read once, after which the directory is fixed and adding one
 *  throws InvalidInputError. If no directory holds nff/, the first trace throws InvalidInputError naming every directory
 *  searched.
 */
RAYX_API void addDataDirectory(const std::filesystem::path& directory);

}  // namespace rayx

namespace rayx::detail {

/// the directory holding rayx's data, searched as documented on rayx::addDataDirectory. The first call fixes it
std::filesystem::path dataDirectory();

}  // namespace rayx::detail
