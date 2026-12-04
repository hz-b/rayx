/**
 *  @file
 *  @brief The image types an RZP can be designed for, the values of RzpBehavior::imageType.
 *
 *  The numbers are chosen to be compatible with RAY-UI.
 */

#pragma once

namespace rayx::detail::kernel {

constexpr int IT_POINT2POINT                     = 0;
constexpr int IT_POINT2HORIZONTAL_LINE           = 4;
constexpr int IT_POINT2HORIZONTAL_DIVERGENT_LINE = 5;
constexpr int IT_ASTIGMATIC2ASTIGMATIC           = 12;

}  // namespace rayx::detail::kernel
