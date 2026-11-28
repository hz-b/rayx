#pragma once

#include "model_common.h"
#include "model_ir.h"

namespace rayx::detail {

class ITracerImpl {
  public:
    virtual ~ITracerImpl()                                               = default;
    virtual rayx::common::Rays trace(const model_ir::TraceParams& traceParams) = 0;
};

}  // namespace rayx::detail
