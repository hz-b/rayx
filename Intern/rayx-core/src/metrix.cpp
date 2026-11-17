#pragma once

#include "model0.h"
#include <gtc/matrix_transform.hpp>

using namespace rayx::model0;

void metrix() {
    auto source = PointSource {
        .globalTransform = glm::dmat4(1.0),
        .numRays = 1<<20,
        .rayOrigin = {0.0, 0.0, 0.0},
        .rayAngle = {0.0, 0.0},
        .photonEnergy = 300.0,
        .polarization = {1.0+0.0i, 0.0+0.0i},
    };

    auto mirror = Element {
        .globalTransform = glm::translate(glm::dmat4(1.0), glm::dvec3(0.0, 0.0, 1000.0)),
        .area = RectArea{1.0, 1.0},
        .curvature = FlatCurvature {},
        .slopeError = {0.0, 0.0},
        .behavior = MirrorBehavior {
            .substrate = "Au",
            .coating = {},
        },
    };

    auto detector = Element {
        .globalTransform = glm::dmat4(1.0),
        .area = RectArea{1.0, 1.0},
        .curvature = FlatCurvature {},
        .slopeError = {0.0, 0.0},
        .behavior = DetectorBehavior {},
    };

    auto beamline = Beamline {
        .objects = {source, mirror, detector},
    };

    auto traceParams = TraceParams {
        .seed = 42,
        .traceMode = TraceModeSequential {},
        .objectRecordMask = {true, true, true},
        .rayAttrRecordMask = RayAttrMask::All,
        .maxBatchSize = std::nullopt,
    };

    auto rays = trace(beamline, traceParams);

    auto ok = rays.positionX.size() == beamline.objects.size() * source.numRays;
    std::cout << "metrix: " << (ok ? "ok" : "fail") << std::endl;
}
