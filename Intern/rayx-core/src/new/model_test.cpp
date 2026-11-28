#include <gtc/matrix_transform.hpp>

#include "model_api.h"
#include "model_api_to_ir.h"
#include "model_ir_to_core.h"

auto beamline_api() {
    using namespace rayx::model_api;
    using namespace rayx::common;
    using namespace std::literals;

    auto source = PointSource{
        .globalTransform = glm::dmat4(1.0),
        .numRays         = 1 << 20,
        .rayOffset       = 0.0,
        .rayOrigin       = {0.0, 0.0, 0.0},
        .rayAngle        = {0.0, 0.0},
        .rayEnergy       = 300.0,
        .polarization    = {1.0 + 0.0i, 0.0 + 0.0i},
    };

    auto mirror = SurfaceElement{
        .globalTransform = glm::translate(glm::dmat4(1.0), glm::dvec3(0.0, 0.0, 1000.0)),
        .area            = RectArea{1.0, 1.0},
        .curvature       = FlatCurvature{},
        .slopeError      = {0.0, 0.0},
        .behavior =
            MirrorBehavior{
                .substrate = "Au",
                .coating   = {},
            },
    };

    auto detector = SurfaceElement{
        .globalTransform = glm::dmat4(1.0),
        .area            = RectArea{1.0, 1.0},
        .curvature       = FlatCurvature{},
        .slopeError      = {0.0, 0.0},
        .behavior        = DetectorBehavior{},
    };

    auto beamline = Beamline{
        .objects = {source, mirror, detector},
    };

    auto traceParams = TraceParams{
        .seed             = 42,
        .traceMode        = TraceModeSequential{},
        .objectRecordMask = {true, true, true},
        .attrRecordMask   = RayAttrMask::All,
        .maxBatchSize     = std::nullopt,
        .materialSets     = {getBuiltinMaterialSet(BuiltinMaterialSetTag::Palik)},
    };

    return std::make_pair(beamline, traceParams);
}

void testABC() {
    auto [api, trace_params] = beamline_api();
    auto ir                  = rayx::detail::toIr(api, trace_params);

    const auto platformHost = alpaka::PlatformCpu{};
    const auto devHost      = alpaka::getDevByIdx(platformHost, 0);
    using Acc               = alpaka::AccCpuSerial<alpaka::DimInt<1>, int32_t>;
    const auto platformAcc  = alpaka::Platform<Acc>{};
    const auto devAcc       = alpaka::getDevByIdx(platformAcc, 0);
    using Queue             = alpaka::Queue<Acc, alpaka::Blocking>;
    auto q                  = Queue(devAcc);
    auto core               = rayx::detail::toCore<Acc>(q, devHost, devAcc, ir);

    rayx::trace(core);
}
