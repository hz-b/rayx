#pragma once

#include "rayx/Rays.h"
#include "rayx/Model/model_ir.h"

namespace rayx::detail {

class ITracerImpl {
  public:
    virtual ~ITracerImpl()                                                                              = default;
    virtual rayx::Rays trace(const model_ir::Beamline& beamline, const struct TraceParams& traceParams) = 0;
};

}  // namespace rayx::detail
