#pragma once

/*
 *  what goes here:
 *  - lowering (implemented in model_api_to_ir.cpp)
 */

#include "model_api.h"
#include "model_ir.h"

namespace rayx::detail {

/**
 *  lowers the api model to the intermediate representation:
 *  - some curvatures become quadrics
 *  - materials are looked up in apiParams.materialSets
 *  - material names become indices into the baked material set
 */
model_ir::TraceParams toIr(const model_api::Beamline& apiBeamline, const model_api::TraceParams& apiParams);

}  // namespace rayx::detail
