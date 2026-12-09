/**
 *  @file
 *  @brief The public header of rayx. Including this one is enough.
 *
 *  Include only this header. Every other header, and everything in rayx::detail, is internal and may change without
 *  notice.
 */

#pragma once

#include "rayx/Io/CsvWriter.h"
#include "rayx/Io/Error.h"
#include "rayx/Io/H5Writer.h"
#include "rayx/Io/Locate.h"
#include "rayx/Io/Logging.h"
#include "rayx/Io/Rml.h"
#include "rayx/Material/Materials.h"
#include "rayx/Model/model_api.h"
#include "rayx/Tracer/DeviceConfig.h"
#include "rayx/Tracer/Tracer.h"

namespace rayx {

// the model lives in its own namespace, because every layer of rayx has a model and they share
// type names. for a user there is only one, so it is flattened into rayx here.
using namespace model_api;

}  // namespace rayx
