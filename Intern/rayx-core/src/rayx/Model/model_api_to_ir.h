/**
 *  @file
 *  @brief Lowering the api model to the intermediate representation.
 *
 *  what goes here:
 *  - lowering (implemented in model_api_to_ir.cpp)
 */

#pragma once

#include "rayx/Model/model_api.h"
#include "rayx/Model/model_ir.h"

namespace rayx::detail {

/**
 *  lowers the api model to the intermediate representation:
 *  - some curvatures become quadrics
 *  - materials are synthesized from the built-in nff database, see Material/Nff.h
 *  - materials become indices into the baked material set
 */
model_ir::Beamline toIr(const model_api::Beamline& beamline);

}  // namespace rayx::detail
