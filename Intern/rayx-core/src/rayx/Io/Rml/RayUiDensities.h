/**
 *  @file
 *  @brief RAY-UI's densities of elements and compounds, for RML files that leave a density out.
 *
 *  From RAY-UI's RHOATOM.DAT. RAY-UI fills in these values where a file
 *  gives no density (they appear in RML files as densities marked auto="T"), so an imported beamline uses them too,
 *  rather than rayx's own table (Material/Materials.h), whose handbook values differ slightly (Au: 19.32 there, 19.3
 *  here). Names as RAY-UI spells them; entries that are not chemical formulas (AIR, GLASS, ...) are left out.
 */

#pragma once

#include <optional>
#include <string_view>

namespace rayx::detail::rml {

struct RayUiDensity {
    std::string_view name;
    double density;  ///< g/cm^3
};

inline constexpr RayUiDensity RAY_UI_DENSITIES[] = {
    {"H", 0.0708},
    {"He", 0.122},
    {"Li", 0.533},
    {"Be", 1.845},
    {"B", 2.34},
    {"C", 2.26},
    {"N", 0.81},
    {"O", 1.14},
    {"F", 1.108},
    {"Ne", 1.207},
    {"Na", 0.969},
    {"Mg", 1.735},
    {"Al", 2.6941},
    {"Si", 2.32},
    {"P", 1.82},
    {"S", 2.07},
    {"Cl", 1.56},
    {"Ar", 1.40},
    {"K", 0.860},
    {"Ca", 1.55},
    {"Sc", 2.980},
    {"Ti", 4.53},
    {"V", 6.10},
    {"Cr", 7.18},
    {"Mn", 7.43},
    {"Fe", 7.860},
    {"Co", 8.9},
    {"Ni", 8.876},
    {"Cu", 8.94},
    {"Zn", 7.112},
    {"Ga", 5.877},
    {"Ge", 5.307},
    {"As", 5.72},
    {"Se", 4.78},
    {"Br", 3.11},
    {"Kr", 2.6},
    {"Rb", 1.529},
    {"Sr", 2.54},
    {"Y", 4.456},
    {"Zr", 6.494},
    {"Nb", 8.55},
    {"Mo", 10.20},
    {"Tc", 11.48},
    {"Ru", 12.39},
    {"Rh", 12.39},
    {"Pd", 12.00},
    {"Ag", 10.48},
    {"Cd", 8.63},
    {"In", 7.30},
    {"Sn", 7.30},
    {"Sb", 6.679},
    {"Te", 6.23},
    {"I", 4.92},
    {"Xe", 3.52},
    {"Cs", 1.870},
    {"Ba", 3.5},
    {"La", 6.127},
    {"Ce", 6.637},
    {"Pr", 6.761},
    {"Nd", 6.994},
    {"Pm", 7.20},
    {"Sm", 7.51},
    {"Eu", 5.228},
    {"Gd", 7.8772},
    {"Tb", 8.214},
    {"Dy", 8.525},
    {"Ho", 8.769},
    {"Er", 9.039},
    {"Tm", 9.294},
    {"Yb", 6.953},
    {"Lu", 9.811},
    {"Hf", 13.29},
    {"Ta", 16.624},
    {"W", 19.3},
    {"Re", 20.98},
    {"Os", 22.53},
    {"Ir", 22.39},
    {"Pt", 21.41},
    {"Au", 19.3},
    {"Hg", 13.522},
    {"Tl", 11.83},
    {"Pb", 11.33},
    {"Bi", 9.730},
    {"Po", 9.30},
    {"At", 9999.},
    {"Rn", 4.4},
    {"Fr", 9999.},
    {"Ra", 5.0},
    {"Ac", 10.05},
    {"Th", 11.70},
    {"Pa", 15.34},
    {"U", 18.92},
    {"AL2O3", 3.97},
    {"B4C", 2.52},
    {"MgF2", 3.15},
    {"Si8O26Al4Li2P", 2.40},
    {"SiC", 3.21},
    {"SiO2", 2.65},
    {"C3H6", 0.90},
    {"CdTe", 6.2},
    {"CrO", 6.2},
    {"GaAs", 5.31},
    {"GaP", 4.1},
    {"InSb", 5.76},
    {"In2O3", 7.18},
    {"InP", 4.8},
    {"LiF", 2.635},
    {"Li2O", 2.01},
    {"P2O5", 2.39},
    {"SiO", 2.13},
    {"Si3N4", 3.44},
    {"SnO2", 6.95},
    {"TiO2", 4.26},
    {"TiO", 3.7},
    {"TiN", 5.22},
    {"ZnO", 5.61},
    {"ZrO2", 5.6},
    {"C10H14S", 1.2},
    {"C10H18S", 1.4},
};

/// RAY-UI's density of `name`, nullopt if RAY-UI has none
inline std::optional<double> rayUiDensity(const std::string_view name) {
    for (const auto& entry : RAY_UI_DENSITIES)
        if (entry.name == name) return entry.density;
    return std::nullopt;
}

}  // namespace rayx::detail::rml
