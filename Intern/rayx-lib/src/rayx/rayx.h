/**
 *  @file
 *  @brief The public header of rayx. Including this one is enough.
 *
 *  Include only this header. Every other header lives under rayx/detail/: include none of them directly, they may move
 *  or change without notice. They do document the api this header declares, though: Model/model_api.h the beamline,
 *  Tracer/Tracer.h tracing, Rays.h the result. Everything in the namespace rayx::detail is internal.
 */

#pragma once

#include "rayx/detail/Io/CsvWriter.h"
#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/H5Writer.h"
#include "rayx/detail/Io/Locate.h"
#include "rayx/detail/Io/Logging.h"
#include "rayx/detail/Io/Rml.h"
#include "rayx/detail/Material/Materials.h"
#include "rayx/detail/Model/model_api.h"
#include "rayx/detail/Tracer/DeviceConfig.h"
#include "rayx/detail/Tracer/Tracer.h"

namespace rayx {

// the model lives in its own namespace, because every layer of rayx has a model and they share
// type names. for a user there is only one, so it is flattened into rayx here.
using namespace model_api;

}  // namespace rayx
