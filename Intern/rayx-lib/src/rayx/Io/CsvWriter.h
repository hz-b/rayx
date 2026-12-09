/**
 *  @file
 *  @brief Rays to and from csv.
 *
 *  One column per filled attribute, named in snake case (`position_x`), a complex attribute as two
 *  columns `<name> (real)` and `<name> (imag)`. Event types are written by name.
 */

#pragma once

#include <filesystem>

#include "rayx/BuildConfig.h"
#include "rayx/Rays.h"

namespace rayx {

/// writes every attribute that holds data
RAYX_API void writeCsv(const std::filesystem::path& filepath, const Rays& rays);

/// reads the attributes named in the header
RAYX_API Rays readCsv(const std::filesystem::path& filepath);

}  // namespace rayx
