#pragma once

#include "rayx/detail/Model/model_ir.h"
#include "rayx/detail/Rays.h"

namespace rayx {
// defined in Tracer/Tracer.h, which includes this header
struct TraceParams;
}  // namespace rayx

namespace rayx::detail {

class ITracerImpl {
  public:
    virtual ~ITracerImpl()                                                                             = default;
    virtual rayx::Rays trace(const model_ir::Beamline& beamline, const rayx::TraceParams& traceParams) = 0;
};

}  // namespace rayx::detail
