#pragma once

#include <memory>

#include "rayx/detail/Material/ScatteringFactorDatabase.h"

namespace rayx::detail {

/**
 *  The nff database, read from Data/nff_new: Henke, Gullikson, Davis, At. Data Nucl. Data Tables
 *  54(2), 181-342 (1993), f1 and f2 of Z = 1-92, mostly over 29.3 - 30000 eV. See the directory's
 *  readme.txt.
 *
 *  One instance, shared by every caller, built on first use; the element tables load lazily from
 *  there. Throws InvalidInputError if the directory cannot be read or holds no .nff file.
 */
std::shared_ptr<ScatteringFactorDatabase> getBuiltinScatteringFactorDatabase();

}  // namespace rayx::detail
