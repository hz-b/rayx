#pragma once

/*
 *  the public header of rayx. including this one is enough.
 */

#include "Tracer/DeviceConfig.h"
#include "Io/Error.h"
#include "Io/Logging.h"
#include "Material/Materials.h"
#include "Tracer/Tracer.h"
#include "Model/model_api.h"

namespace rayx {

// the model lives in its own namespace, because every layer of rayx has a model and they share
// type names. for a user there is only one, so it is flattened into rayx here.
using namespace model_api;

}  // namespace rayx
