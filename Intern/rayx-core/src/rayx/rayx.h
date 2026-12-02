#pragma once

/*
 *  the public header of rayx. including this one is enough.
 */

#include "rayx/Tracer/DeviceConfig.h"
#include "rayx/Io/Error.h"
#include "rayx/Io/Logging.h"
#include "rayx/Material/Materials.h"
#include "rayx/Tracer/Tracer.h"
#include "rayx/Model/model_api.h"

namespace rayx {

// the model lives in its own namespace, because every layer of rayx has a model and they share
// type names. for a user there is only one, so it is flattened into rayx here.
using namespace model_api;

}  // namespace rayx
