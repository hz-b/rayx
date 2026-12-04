/**
 *  @file
 *  @brief The buffers one trace kernel invocation reads and writes.
 *
 *  model_core splits an element into its geometry, its behavior and its transform, held in separate
 *  buffers, so this state carries the three arrays side by side.
 *
 *  The field order matters: Pipeline/BatchTracer.h initialises these with designated initializers, which have
 *  to appear in declaration order.
 */

#pragma once

#include <alpaka/core/Common.hpp>

#include "rayx/Rays.h"
#include "rayx/Tracer/Kernel/RaysView.h"
#include "rayx/Tracer/model_core.h"

namespace rayx::detail {

/// stores all constant buffers
struct TraceKernelConstState {
    int maxEvents;

    /// the rays this batch starts from
    RaysView rays;

    /// indexed by object id, not by element index -- see surfaceElementObjectIds
    const model_core::Transform* objectTransforms;
    /// number of objects (sources and elements), the bound of every object id
    int numObjects;

    const model_core::SurfaceElementGeometry* surfaceElementGeometries;
    const model_core::Behavior* surfaceElementBehaviors;
    const int* surfaceElementObjectIds;
    int numSurfaceElements;

    /// the source this batch was generated from. unused while tracing; ray generation needs it.
    const model_core::Source* source;

    /// holds device pointers already
    model_core::MaterialTable materials;

    /// which objects to record events for, indexed by object id
    const bool* objectRecordMask;

    RayAttrMask attrRecordMask;

    /**
     *  distance between two consecutive event slots of the same ray.
     *
     *  The event buffer is `outputEventsGridStride * maxEvents` long (Tracer/Pipeline/Batch.h) and strided
     *  so that the k-th event of every ray is contiguous across rays, which keeps the stores coalesced.
     *  The batch's ray count rounded up to EVENT_ROW_ALIGNMENT, so that every row starts aligned; the
     *  slots past the last ray stay empty. See getRecordIndex in Kernel/RecordEvent.h.
     */
    int outputEventsGridStride;
};

/// stores all mutable buffers
struct TraceKernelMutableState {
    RaysView events;
    bool* eventStoreFlags;
};

}  // namespace rayx::detail
