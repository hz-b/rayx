/**
 *  @file
 *  @brief Physical and mathematical constants used by the kernel.
 *
 *  Ported from old/Shader/Constants.h unchanged; the old file's includes of Core.h, EventType.h and
 *  ImageType.h are dropped because nothing here uses them.
 */

#pragma once

namespace rayx::detail {

// nm * eV, converts between photon energy and wavelength
constexpr double INV_NM_TO_EVOLT = 1239.841984332002622;

constexpr double PI = 3.14159265358979323846264338327950;

constexpr double ELECTRON_VOLT = 1.602176634e-19;

// Checked 2019-7-25, PB, NIST (exact): speed of light in vacuo [m/s]
constexpr double SPEED_OF_LIGHT = 299792458;

// Checked 2019-7-25, PB, NIST (exact): minus charge of electron [As] or [C]
constexpr double ELEMENTARY_CHARGE = 1.602176634e-19;

// Checked 2019-7-25, PB, NIST (exact): Planck constant [Js]
constexpr double PLANCK = 6.62607015e-34;

constexpr double PLANCK_BAR = PLANCK / (2 * PI);

// Checked 2019-7-25, PB, NIST: mass of electron [kg]
constexpr double ELECTRON_MASS = 9.1093837015e-31;

constexpr double FACTOR_ELECTRON_ENERGY_SC = 1957;

// Checked 2020-2-18, PB, NIST: fine-structure constant, no units
constexpr double FINE_STRUCTURE_CONSTANT = 7.2973525693e-3;

// Checked 2019-7-25, PB, NIST: dielectricity of vacuum, or vacuum electric permittivity
constexpr double ELECTRIC_PERMITTIVITY = 8.8541878128e-12;

constexpr double FACTOR_SCHWINGER_RAY = 1.2556937e15;

constexpr double ELECTRIC_PERMITIVITY_MULTIPLIES_SPEED_OF_LIGHT = 2.6544187279929558624e-3;

// Classical electron radius (nm)
constexpr double ELECTRON_RADIUS = 2.8179403205e-6;

}  // namespace rayx::detail
