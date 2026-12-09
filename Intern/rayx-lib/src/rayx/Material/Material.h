#pragma once

#include <string>

namespace rayx {

struct Material {
    using Formula = std::string;  ///< a chemical formula
    using Density = double;       ///< a density in g/cm^3

    Formula formula;  ///< e.g. "Au" or "Al2O3". element symbols as in the periodic table: "Au", not "AU"
    Density density;  ///< g/cm^3 of the material, must be positive
};

}  // namespace rayx
