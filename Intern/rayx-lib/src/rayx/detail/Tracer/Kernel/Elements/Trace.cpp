#include "rayx/detail/Tracer/Kernel/Elements/Trace.h"

#include "rayx/detail/Tracer/Kernel/ElectricField.h"
#include "rayx/detail/Tracer/Kernel/Elements/Behave.h"
#include "rayx/detail/Tracer/Kernel/Elements/Collision.h"
#include "rayx/detail/Tracer/Kernel/EventType.h"
#include "rayx/detail/Tracer/Kernel/RecordEvent.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"
#include "rayx/detail/Tracer/Kernel/Utils.h"

namespace rayx::detail::kernel {

#define RAYX_DETAIL_ASSERT_OBJECT_ID_IN_BOUNDS(object_id, numObjects)                                                                          \
    RAYX_DETAIL_KERNEL_DEBUG_ASSERT(0 <= object_id && object_id < numObjects, "error: ray object id '%d' is out of bounds [0, %d)", object_id, \
                                    numObjects);

ALPAKA_FN_ACC
void traceSequential(const int gid, const TraceKernelConstState& __restrict constState, TraceKernelMutableState& __restrict mutableState) {
    auto ray = loadRay(gid, constState.rays);
    RAYX_DETAIL_ASSERT_OBJECT_ID_IN_BOUNDS(ray.object_id, constState.numObjects);
    // TODO: do we want to increment here? its a design question. in case one traces one beamline and uses events to trace another beamline, the
    // ray_path_id does not overlap, because it was incremented
    ++ray.path_event_id;

    const auto stored = storeRay(getRecordIndex(gid, 0, constState.outputEventsGridStride), mutableState.eventStoreFlags, mutableState.events, ray,
                                 constState.objectRecordMask, ray.object_id, constState.attrRecordMask);
    ray.path_event_id += stored ? 1 : 0;

    // the source emits in its own frame: bring the ray into the global frame
    rayMatrixMult(constState.objectTransforms[ray.object_id].out, ray.position, ray.direction, ray.electric_field);

    for (int elementIndex = 0; elementIndex < constState.numSurfaceElements; ++elementIndex) {
        if (isRayTerminated(ray.event_type)) break;

        const auto& geometry  = constState.surfaceElementGeometries[elementIndex];
        const auto objectId   = constState.surfaceElementObjectIds[elementIndex];
        const auto& transform = constState.objectTransforms[objectId];

        rayMatrixMult(transform.in, ray.position, ray.direction, ray.electric_field);

        const auto col = findCollisionInElementCoords(ray.position, ray.direction, geometry, ray.rng);

        // no element was hit. tracing is done!
        if (!col) break;

        const auto col_optical_distance = glm::length(ray.position - col->hitpoint);
        ray.optical_path_length += col_optical_distance;
        ray.electric_field = advanceElectricField(ray.electric_field, energyToWaveLength(ray.energy), col_optical_distance);
        ray.position       = col->hitpoint;
        ray.object_id      = objectId;
        ray.event_type     = EventType::HitElement;

        behave(ray, *col, constState.surfaceElementBehaviors[elementIndex], constState.materials);

        RAYX_DETAIL_ASSERT_OBJECT_ID_IN_BOUNDS(ray.object_id, constState.numObjects);
        const auto stored = storeRay(getRecordIndex(gid, ray.object_id, constState.outputEventsGridStride), mutableState.eventStoreFlags,
                                     mutableState.events, ray, constState.objectRecordMask, ray.object_id, constState.attrRecordMask);
        ray.path_event_id += stored ? 1 : 0;

        rayMatrixMult(transform.out, ray.position, ray.direction, ray.electric_field);
    }
}

ALPAKA_FN_ACC
void traceNonSequential(const int gid, const TraceKernelConstState& __restrict constState, TraceKernelMutableState& __restrict mutableState) {
    auto ray = loadRay(gid, constState.rays);
    RAYX_DETAIL_ASSERT_OBJECT_ID_IN_BOUNDS(ray.object_id, constState.numObjects);
    // TODO: see above (traceSequential)
    ++ray.path_event_id;

    const auto stored = storeRay(getRecordIndex(gid, 0, constState.outputEventsGridStride), mutableState.eventStoreFlags, mutableState.events, ray,
                                 constState.objectRecordMask, ray.object_id, constState.attrRecordMask);
    ray.path_event_id += stored ? 1 : 0;

    // the source emits in its own frame: bring the ray into the global frame
    // TODO: object_id from previous beamline is not correct for this beamline
    rayMatrixMult(constState.objectTransforms[ray.object_id].out, ray.position, ray.direction, ray.electric_field);

    // a path records at most maxEvents events, its emission included: the hits fill slots 1 to maxEvents - 1
    for (int hitIndex = 0; hitIndex < constState.maxEvents - 1; ++hitIndex) {
        if (isRayTerminated(ray.event_type)) break;

        const auto col = findCollisionWithElements(ray.position, ray.direction, constState.surfaceElementGeometries, constState.objectTransforms,
                                                   constState.surfaceElementObjectIds, constState.numSurfaceElements, ray.rng);

        // no element was hit. tracing is done!
        if (!col) break;

        const auto objectId   = constState.surfaceElementObjectIds[col->elementIndex];
        const auto& transform = constState.objectTransforms[objectId];
        rayMatrixMult(transform.in, ray.position, ray.direction, ray.electric_field);

        const auto col_optical_distance = glm::length(ray.position - col->point.hitpoint);
        ray.optical_path_length += col_optical_distance;
        ray.electric_field = advanceElectricField(ray.electric_field, energyToWaveLength(ray.energy), col_optical_distance);
        ray.position       = col->point.hitpoint;
        ray.object_id      = objectId;
        ray.event_type     = EventType::HitElement;

        behave(ray, col->point, constState.surfaceElementBehaviors[col->elementIndex], constState.materials);

        // the last slot: a ray that would still hit an element ends here, as TooManyEvents. The ray is in the element's frame
        // here, the search needs the global one
        if (hitIndex == constState.maxEvents - 2 && !isRayTerminated(ray.event_type)) {
            auto position  = ray.position;
            auto direction = ray.direction;
            rayMatrixMult(transform.out, position, direction);
            if (hitsAnyElement(position, direction, constState.surfaceElementGeometries, constState.objectTransforms,
                               constState.surfaceElementObjectIds, constState.numSurfaceElements))
                ray.event_type = EventType::TooManyEvents;
        }

        const auto recordIndex = hitIndex + 1;  // add 1 because one source event has potentially been stored already
        RAYX_DETAIL_ASSERT_OBJECT_ID_IN_BOUNDS(ray.object_id, constState.numObjects);
        const auto stored = storeRay(getRecordIndex(gid, recordIndex, constState.outputEventsGridStride), mutableState.eventStoreFlags,
                                     mutableState.events, ray, constState.objectRecordMask, ray.object_id, constState.attrRecordMask);
        ray.path_event_id += stored ? 1 : 0;

        rayMatrixMult(transform.out, ray.position, ray.direction, ray.electric_field);
    }
}

}  // namespace rayx::detail::kernel
