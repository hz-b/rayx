#pragma once

#include "model_common.h"
#include "model_api.h"

namespace rayx::detail {

class ITracerImpl {
  public:
    virtual ~ITracerImpl() = default;
    virtual rayx::common::Rays trace(const rayx::api::Beamline& beamline, const rayx::api::TraceParams& traceParams) = 0;
};

}  // namespace rayx
