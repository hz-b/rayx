/**
 *  @file
 *  @brief The buffers one trace kernel invocation reads and writes.
 *  Ported from old/Shader/InvocationState.h.
 *
 *  The old ConstState carried a single `OpticalElement*` array plus a parallel `ObjectTransform*`.
 *  model_core splits an element into its geometry, its behavior and its transform, held in separate
 *  buffers, so this state carries the three arrays side by side. Tracer/TracerImpl.h already builds
 *  it that way.
 *
 *  The field order matters: TracerImpl.h initialises these with designated initializers, which have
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
     *  The event buffer is `numRays * maxEvents` long (Tracer/TracerImpl.h) and strided so that the
     *  k-th event of every ray is contiguous across rays, which keeps the stores coalesced. Equal to
     *  the batch's ray count. See getRecordIndex in Kernel/RecordEvent.h.
     */
    int outputEventsGridStride;
};

/// stores all mutable buffers
struct TraceKernelMutableState {
    RaysView events;
    bool* eventStoreFlags;
};

}  // namespace rayx::detail
