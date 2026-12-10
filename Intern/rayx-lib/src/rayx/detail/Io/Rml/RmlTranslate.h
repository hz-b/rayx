/**
 *  @file
 *  @brief Translating one object of a RAY-UI beamline file into rayx's model.
 */

#pragma once

#include <glm/glm.hpp>
#include <optional>

#include "rayx/detail/Io/Rml/RmlReader.h"
#include "rayx/detail/Model/model_api.h"

namespace rayx::detail::rml {

/**
 *  The source that the object read by `reader` describes, placed by `parentTransform` (the transform of the groups
 *  around it), or nullopt if its type is no source.
 *
 *  A source rayx cannot represent at all is skipped as a whole, reported with RAYX_VERB, and comes back as nullopt too,
 *  with `skipped` set.
 */
std::optional<model_api::Source> translateSource(ObjectReader& reader, const glm::dmat4& parentTransform, bool& skipped);

/// as translateSource, for elements
std::optional<model_api::Element> translateElement(ObjectReader& reader, const glm::dmat4& parentTransform, bool& skipped);

/**
 *  the transform from the frame that the object's worldPosition and world*direction parameters describe to the frame
 *  of its parent. throws if they are missing or not a right-handed orthonormal basis
 */
glm::dmat4 readPlacement(ObjectReader& reader);

}  // namespace rayx::detail::rml
