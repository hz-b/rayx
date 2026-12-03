/**
 *  @file
 *  @brief Loading a ray from the attribute arrays and writing events back.
 *  Ported from old/Shader/RecordEvent.h.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/Rand.h"
#include "rayx/Tracer/Kernel/RaysView.h"
#include "rayx/Tracer/Kernel/Ray.h"

namespace rayx::detail::kernel {

/**
 *  Slot of the `numRecorded`-th event of ray `gid`.
 *
 *  Strided rather than blocked, so that the same event index of consecutive rays lands in
 *  consecutive slots and the stores coalesce. `gridStride` is the batch's ray count; see
 *  TraceKernelConstState::outputEventsGridStride.
 */
ALPAKA_FN_ACC inline int getRecordIndex(const int gid, const int numRecorded, const int gridStride) { return gid + numRecorded * gridStride; }

ALPAKA_FN_ACC inline Ray loadRay(const int i, const RaysView& __restrict rays) {
    return {
        .position            = rays.position(i),
        .direction           = rays.direction(i),
        .energy              = rays.energy[i],
        .optical_path_length = rays.opticalPathLength[i],
        .electric_field      = rays.electricField(i),
        .rand                = Rand(rays.randCounter[i]),
        .path_id             = static_cast<int>(rays.pathId[i]),
        .path_event_id       = static_cast<int>(rays.pathEventId[i]),
        .order               = rays.order[i],
        .object_id           = rays.objectId[i],
        .source_id           = rays.sourceId[i],
        .event_type          = rays.eventType[i],
    };
}

ALPAKA_FN_ACC inline void storeRay(const int i, RaysView& __restrict rays, const Ray& __restrict ray) {
    rays.pathId[i]            = static_cast<uint64_t>(ray.path_id);
    rays.pathEventId[i]       = static_cast<uint32_t>(ray.path_event_id);
    rays.positionX[i]         = ray.position.x;
    rays.positionY[i]         = ray.position.y;
    rays.positionZ[i]         = ray.position.z;
    rays.eventType[i]         = ray.event_type;
    rays.directionX[i]        = ray.direction.x;
    rays.directionY[i]        = ray.direction.y;
    rays.directionZ[i]        = ray.direction.z;
    rays.energy[i]            = ray.energy;
    rays.electricFieldX[i]    = ray.electric_field.x;
    rays.electricFieldY[i]    = ray.electric_field.y;
    rays.electricFieldZ[i]    = ray.electric_field.z;
    rays.opticalPathLength[i] = ray.optical_path_length;
    rays.order[i]             = ray.order;
    rays.objectId[i]          = ray.object_id;
    rays.sourceId[i]          = ray.source_id;
    rays.randCounter[i]       = ray.rand.counter;
}

/**
 *  Writes `ray` into event slot `i`, honouring both record masks.
 *
 *  @return whether the event was written. False means the object is not being recorded, and the
 *          slot stays untouched -- the caller must not count it.
 */
ALPAKA_FN_ACC inline bool storeRay(const int i, bool* __restrict eventStoreFlags, RaysView& __restrict rays, Ray& __restrict ray,
                                   const bool* __restrict objectRecordMask, const int objectIndex, const RayAttrMask attrRecordMask) {
    // TODO: should we do a syncwarp here, to make the whole warp access gmem?

    // object record mask
    if (!objectRecordMask[objectIndex]) return false;

    // attribute record mask
    if (!!(attrRecordMask & RayAttrMask::PathId)) rays.pathId[i] = static_cast<uint64_t>(ray.path_id);
    if (!!(attrRecordMask & RayAttrMask::PathEventId)) rays.pathEventId[i] = static_cast<uint32_t>(ray.path_event_id);
    if (!!(attrRecordMask & RayAttrMask::PositionX)) rays.positionX[i] = ray.position.x;
    if (!!(attrRecordMask & RayAttrMask::PositionY)) rays.positionY[i] = ray.position.y;
    if (!!(attrRecordMask & RayAttrMask::PositionZ)) rays.positionZ[i] = ray.position.z;
    if (!!(attrRecordMask & RayAttrMask::EventType)) rays.eventType[i] = ray.event_type;
    if (!!(attrRecordMask & RayAttrMask::DirectionX)) rays.directionX[i] = ray.direction.x;
    if (!!(attrRecordMask & RayAttrMask::DirectionY)) rays.directionY[i] = ray.direction.y;
    if (!!(attrRecordMask & RayAttrMask::DirectionZ)) rays.directionZ[i] = ray.direction.z;
    if (!!(attrRecordMask & RayAttrMask::Energy)) rays.energy[i] = ray.energy;
    if (!!(attrRecordMask & RayAttrMask::ElectricFieldX)) rays.electricFieldX[i] = ray.electric_field.x;
    if (!!(attrRecordMask & RayAttrMask::ElectricFieldY)) rays.electricFieldY[i] = ray.electric_field.y;
    if (!!(attrRecordMask & RayAttrMask::ElectricFieldZ)) rays.electricFieldZ[i] = ray.electric_field.z;
    if (!!(attrRecordMask & RayAttrMask::OpticalPathLength)) rays.opticalPathLength[i] = ray.optical_path_length;
    if (!!(attrRecordMask & RayAttrMask::Order)) rays.order[i] = ray.order;
    if (!!(attrRecordMask & RayAttrMask::ObjectId)) rays.objectId[i] = ray.object_id;
    if (!!(attrRecordMask & RayAttrMask::SourceId)) rays.sourceId[i] = ray.source_id;
    if (!!(attrRecordMask & RayAttrMask::RandCounter)) rays.randCounter[i] = ray.rand.counter;

    // mark as stored
    eventStoreFlags[i] = true;
    return true;
}

}  // namespace rayx::detail::kernel
