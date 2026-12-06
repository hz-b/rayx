#include <cmath>
#include <complex>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "rayx/Io/Logging.h"
#include "rayx/Io/Rml/RmlTranslate.h"

namespace rayx::detail::rml {

namespace {

using namespace model_api;

// RAY-UI's codes
constexpr int ENERGY_DISTRIBUTION_FILE   = 0;
constexpr int ENERGY_DISTRIBUTION_VALUES = 1;
constexpr int SPREAD_WHITE_BAND          = 0;  ///< also called hard edge: uniform over the full width energySpread
constexpr int SPREAD_SOFT_EDGE           = 1;  ///< gaussian with standard deviation energySpread
constexpr int SPREAD_SEPARATE_ENERGIES   = 2;  ///< SeparateEnergies equidistant energies over the full width energySpread
constexpr int SPREAD_UNIT_PERCENT        = 1;
constexpr int DIST_HARD_EDGE             = 0;
constexpr int DIST_GAUSSIAN              = 1;

/// parameters every source has that only Ray-UI's gui, or the placement in world*, needs
void ignoreSourceBookkeeping(ObjectReader& r) {
    // the misalignment is already part of worldPosition and world*direction
    r.ignore({"alignmentError", "translationXerror", "translationYerror", "translationZerror", "rotationXerror", "rotationYerror",
              "rotationZerror"});
}

/// the pulse structure in time, which rayx does not model
void readPulse(ObjectReader& r) {
    if (r.has("sourcePulseType") && r.integer("sourcePulseType") != 0)
        r.skip("sourcePulseType", "rayx emits all rays at once and models no pulse in time");
    r.ignore("sourcePulseLength");  // only enabled with a pulse type, and then reported with it
}

int readNumberOfRays(ObjectReader& r) {
    const int n = r.integer("numberRays");
    if (n < 0) r.fail("numberRays", "is negative");
    return n;
}

/// a distribution of a width that is the full width for a hard edge and the standard deviation for a gaussian
Distribution distribution(ObjectReader& r, const char* distId, const char* widthId, const double scale) {
    const double width = r.number(widthId) * scale;
    const int kind     = r.integer(distId);
    if (kind != DIST_HARD_EDGE && kind != DIST_GAUSSIAN) r.fail(distId, "is " + std::to_string(kind) + ", expected 0 (hard edge) or 1 (gaussian)");
    if (width == 0) return 0.0;
    if (kind == DIST_HARD_EDGE) return UniformDistribution{.center = 0.0, .width = width};
    return GaussianDistribution{.mean = 0.0, .standardDeviation = width};
}

/**
 *  the polarization given by the Stokes parameters linearPol_0, linearPol_45 and circularPol (S1, S2, S3 of a unit
 *  intensity S0 = 1), as the field in the ray's frame: horizontal, vertical. A partially polarized beam has no field,
 *  only its polarized part is kept.
 */
LocalElectricField readPolarization(ObjectReader& r) {
    const double s1 = r.number("linearPol_0");
    const double s2 = r.number("linearPol_45");
    const double s3 = r.number("circularPol");
    const double p  = std::sqrt(s1 * s1 + s2 * s2 + s3 * s3);

    if (p > 1 + 1e-9) r.fail("linearPol_0", "and linearPol_45, circularPol give a degree of polarization above 1");
    if (p == 0) {
        r.skip("linearPol_0", "unpolarized light cannot be represented by a field; emitting horizontally polarized light instead");
        return {std::complex<double>(1, 0), std::complex<double>(0, 0)};
    }
    if (p < 1 - 1e-9)
        r.skip("linearPol_0",
               "partially polarized light cannot be represented by a field; keeping only its polarized part, of degree " + std::to_string(p));

    const double n1 = s1 / p, n2 = s2 / p, n3 = s3 / p;
    const double ex    = std::sqrt((1 + n1) / 2);
    const double eyAbs = std::sqrt(std::max(0.0, (1 - n1) / 2));
    // the phase convention: S2 = 2 Re(Ex Ey*), S3 = 2 Im(Ex Ey*). This is the opposite handedness of rayx's Stokes
    // convention; which one RAY-UI's circularPol follows is unknown (tests/reference/RAYUI_DEVIATIONS.md)
    const double delta = -std::atan2(n3, n2);
    return {std::complex<double>(ex, 0), std::polar(eyAbs, delta)};
}

/// the spread of the energy in eV, converted from percent of photonEnergy if energySpreadUnit says so
double readEnergySpread(ObjectReader& r, const double photonEnergy) {
    const double spread = r.number("energySpread");
    const int unit      = r.optInteger("energySpreadUnit").value_or(0);
    return unit == SPREAD_UNIT_PERCENT ? photonEnergy * spread / 100.0 : spread;
}

/// the equidistant energies of the spread type "separate energies"
std::vector<double> separateEnergies(ObjectReader& r, const double photonEnergy, const double spread) {
    // the sign carries no meaning we know of; the count is its absolute value
    const int n = std::abs(r.integer("SeparateEnergies"));
    if (n == 0) r.fail("SeparateEnergies", "is 0");
    if (n == 1) return {photonEnergy};
    std::vector<double> values;
    for (int i = 0; i < n; ++i) values.push_back(photonEnergy - spread / 2 + spread * i / (n - 1));
    return values;
}

/**
 *  a .DAT energy spectrum: a title line, a line "count start end step", then one "energy weight" line per entry.
 *  nullopt if it cannot be read, with the reason in `error`
 */
std::optional<WeightedValuesDistribution> readDatFile(const std::filesystem::path& path, const bool smooth, std::string& error) {
    std::ifstream in(path);
    if (!in) {
        error = "cannot open '" + path.string() + "'";
        return std::nullopt;
    }

    std::string line;
    if (!std::getline(in, line) || !std::getline(in, line)) {
        error = "'" + path.string() + "' has no header";
        return std::nullopt;
    }

    WeightedValuesDistribution dist{.values = {}, .weights = WeightedValuesDistribution::Weights{.values = {}, .smooth = smooth}};
    double weightSum = 0;
    for (int lineNumber = 3; std::getline(in, line); ++lineNumber) {
        if (line.find_first_not_of(" \t\r") == std::string::npos) continue;
        std::istringstream s(line);
        double energy = 0, weight = 0;
        if (!(s >> energy >> weight) || weight < 0 || !std::isfinite(energy) || !std::isfinite(weight)) {
            error = "'" + path.string() + "' line " + std::to_string(lineNumber) + " is not 'energy weight': '" + line + "'";
            return std::nullopt;
        }
        if (smooth && !dist.values.empty() && energy <= dist.values.back()) {
            error = "'" + path.string() + "' is not sorted by energy at line " + std::to_string(lineNumber);
            return std::nullopt;
        }
        dist.values.push_back(energy);
        dist.weights->values.push_back(weight);
        weightSum += weight;
    }
    if (dist.values.empty() || weightSum <= 0) {
        error = "'" + path.string() + "' has no entry of positive weight";
        return std::nullopt;
    }
    return dist;
}

/**
 *  The photon energy of a source as a Distribution. When the spectrum cannot be represented the parameter is skipped,
 *  and the source emits at photonEnergy instead.
 */
Distribution readEnergy(ObjectReader& r) {
    const int distributionType = r.integer("energyDistributionType");
    const int spreadType       = r.integer("energySpreadType");

    if (distributionType == ENERGY_DISTRIBUTION_FILE) {
        r.ignore({"photonEnergy", "energySpread", "energySpreadUnit", "SeparateEnergies"});  // Ray-UI disables them for a file

        const auto file = r.text("photonEnergyDistributionFile");
        if (file.empty()) r.fail("photonEnergyDistributionFile", "is empty, but energyDistributionType is 'File'");
        auto path = std::filesystem::path(file);
        if (path.is_relative()) path = r.rmlFile().parent_path() / path;

        // a soft edge spread type, although Ray-UI disables it for a file, means a continuous spectrum
        std::string error;
        const bool smooth = spreadType == SPREAD_SOFT_EDGE;
        if (auto dist = readDatFile(path, smooth, error)) return *dist;

        r.skip("photonEnergyDistributionFile", error + "; emitting at photonEnergy instead");
        return r.number("photonEnergy");
    }

    r.ignore("photonEnergyDistributionFile");
    const double energy = r.number("photonEnergy");
    if (distributionType != ENERGY_DISTRIBUTION_VALUES) {
        r.skip("energyDistributionType", "only 'File' and 'Values' are supported; emitting at photonEnergy instead");
        r.ignore({"energySpreadType", "energySpread", "energySpreadUnit", "SeparateEnergies"});
        return energy;
    }

    const double spread = readEnergySpread(r, energy);
    switch (spreadType) {
        case SPREAD_WHITE_BAND: return spread == 0 ? Distribution(energy) : UniformDistribution{.center = energy, .width = spread};
        case SPREAD_SOFT_EDGE: return spread == 0 ? Distribution(energy) : GaussianDistribution{.mean = energy, .standardDeviation = spread};
        case SPREAD_SEPARATE_ENERGIES: return WeightedValuesDistribution{.values = separateEnergies(r, energy, spread), .weights = std::nullopt};
        default: r.fail("energySpreadType", "is " + std::to_string(spreadType) + ", expected 0, 1 or 2");
    }
}

/// the energy of a grid source: a fixed value or the values of the separate energies, nothing random
ProductDistribution readProductEnergy(ObjectReader& r) {
    const auto dist = readEnergy(r);
    return std::visit(overload{
                          [&](double e) -> ProductDistribution { return e; },
                          [&](const UniformDistribution& d) -> ProductDistribution {
                              r.skip("energySpread", "a grid source cannot draw a random energy; emitting at photonEnergy instead");
                              return d.center;
                          },
                          [&](const GaussianDistribution& d) -> ProductDistribution {
                              r.skip("energySpread", "a grid source cannot draw a random energy; emitting at photonEnergy instead");
                              return d.mean;
                          },
                          [&](const WeightedValuesDistribution& d) -> ProductDistribution {
                              // equally likely values, the separate energies, are a dimension of their own
                              if (!d.weights) return ValuesDistribution{.couplingId = std::nullopt, .values = d.values};
                              r.skip("photonEnergyDistributionFile", "a grid source cannot draw weighted energies; emitting at photonEnergy instead");
                              return r.number("photonEnergy");
                          },
                      },
                      dist);
}

/// a source's emission frame, which is its placement: it emits along its local +z
glm::dmat4 sourceTransform(ObjectReader& r, const glm::dmat4& parentTransform) { return parentTransform * readPlacement(r); }

PointSource translatePointSource(ObjectReader& r, const glm::dmat4& parentTransform) {
    ignoreSourceBookkeeping(r);
    readPulse(r);

    PointSource s{};
    s.globalTransform           = sourceTransform(r, parentTransform);
    s.numRays                   = readNumberOfRays(r);
    s.originShiftAlongDirection = 0.0;
    s.rayOrigin[0]              = distribution(r, "sourceWidthDistribution", "sourceWidth", 1.0);
    s.rayOrigin[1]              = distribution(r, "sourceHeightDistribution", "sourceHeight", 1.0);
    const double depth          = r.number("sourceDepth");
    s.rayOrigin[2]              = depth == 0 ? Distribution(0.0) : UniformDistribution{.center = 0.0, .width = depth};
    s.rayAngle[0]               = distribution(r, "horDivDistribution", "horDiv", 1e-3);  // mrad -> rad
    s.rayAngle[1]               = distribution(r, "verDivDistribution", "verDiv", 1e-3);
    s.rayEnergy                 = readEnergy(r);
    s.polarization              = readPolarization(r);
    return s;
}

/**
 *  `n` values over the full width `width`, centered on 0, as RAY-UI's matrix source places them, stepping with the
 *  other distributions of coupling `couplingId`. A width of 0 still gives n (equal) values, so that the grid keeps
 *  RAY-UI's count and order of rays.
 */
LinSpaceDistribution grid(const double width, const int n, const int couplingId) {
    if (n <= 1) return LinSpaceDistribution{.couplingId = couplingId, .start = 0.0, .end = 0.0, .numSamples = 1};
    return LinSpaceDistribution{.couplingId = couplingId, .start = -width / 2, .end = width / 2, .numSamples = n};
}

ProductSource translateMatrixSource(ObjectReader& r, const glm::dmat4& parentTransform) {
    ignoreSourceBookkeeping(r);
    readPulse(r);

    const int numberRays = readNumberOfRays(r);
    const int n          = static_cast<int>(std::floor(std::sqrt(static_cast<double>(numberRays))));

    const double width  = r.number("sourceWidth");
    const double height = r.number("sourceHeight");
    const double horDiv = r.number("horDiv") * 1e-3;  // mrad -> rad
    const double verDiv = r.number("verDiv") * 1e-3;

    // RAY-UI's matrix source is a grid of n x n rays, in which the i-th column has both the i-th x and the i-th phi,
    // and the j-th row both the j-th y and the j-th psi: x and phi step together, as do y and psi, x varying fastest
    constexpr int COLUMNS = 0, ROWS = 1;
    ProductSource s{};
    s.globalTransform           = sourceTransform(r, parentTransform);
    s.numRaysPerCombination     = numberRays == 0 ? 0 : 1;
    s.originShiftAlongDirection = 0.0;
    s.rayOrigin                 = {grid(width, n, COLUMNS), grid(height, n, ROWS), 0.0};
    s.rayAngle                  = {grid(horDiv, n, COLUMNS), grid(verDiv, n, ROWS)};
    s.rayEnergy                 = readProductEnergy(r);
    s.polarization              = readPolarization(r);

    if (numberRays != n * n)
        r.skip("numberRays", "a grid holds " + std::to_string(n * n) + " rays, the remaining " + std::to_string(numberRays - n * n) +
                                 " duplicates of Ray-UI are not emitted");
    if (const double depth = r.number("sourceDepth"); depth != 0)
        r.skip("sourceDepth", "a grid source cannot draw a random depth; all rays start at depth 0");
    return s;
}

SimpleUndulatorSource translateSimpleUndulator(ObjectReader& r, const glm::dmat4& parentTransform) {
    ignoreSourceBookkeeping(r);
    readPulse(r);

    const int sigmaType = r.integer("sigmaType");
    if (sigmaType != 0 && sigmaType != 1) r.fail("sigmaType", "is " + std::to_string(sigmaType) + ", expected 0 (standard) or 1 (accurate)");

    if (r.has("electronDistributionType") && r.integer("electronDistributionType") != 0)
        r.skip("electronDistributionType", "only the manual electron beam sizes electronSigma* are supported");

    // the undulator emits a single energy
    const auto energy = readEnergy(r);
    const double photonEnergy = std::visit(overload{
                                               [](double e) { return e; },
                                               [&](const auto&) {
                                                   r.skip("energySpreadType", "rayx's simple undulator emits a single energy; emitting at photonEnergy instead");
                                                   return r.number("photonEnergy");
                                               },
                                           },
                                           energy);

    return SimpleUndulatorSource{
        .globalTransform    = sourceTransform(r, parentTransform),
        .numRays            = readNumberOfRays(r),
        .undulatorSigmaType = sigmaType == 0 ? UndulatorSigmaType::Standard : UndulatorSigmaType::Accurate,
        .undulatorLength    = r.number("undulatorLength"),  // m
        .electronSigmaX     = r.number("electronSigmaX"),   // um
        .electronSigmaXs    = r.number("electronSigmaXs"),  // urad
        .electronSigmaY     = r.number("electronSigmaY"),
        .electronSigmaYs    = r.number("electronSigmaYs"),
        .depth              = r.number("sourceDepth"),  // mm
        .photonEnergy       = photonEnergy,
        .polarization       = readPolarization(r),
    };
}

/// the critical energy [keV] of the synchrotron radiation of electrons of `electronEnergy` [GeV] on a `bendingRadius` [m]
double criticalEnergy(const double electronEnergy, const double bendingRadius) {
    constexpr double hbarC         = 197.3269804e-9;  // eV m
    constexpr double electronRest  = 510998.95;       // eV
    const double gamma             = electronEnergy * 1e9 / electronRest;
    return 1.5 * hbarC * gamma * gamma * gamma / bendingRadius / 1000.0;
}

DipoleSource translateDipole(ObjectReader& r, const glm::dmat4& parentTransform) {
    ignoreSourceBookkeeping(r);
    readPulse(r);

    const int orientation = r.integer("electronEnergyOrientation");
    if (orientation != 0 && orientation != 1)
        r.fail("electronEnergyOrientation", "is " + std::to_string(orientation) + ", expected 0 (clockwise) or 1 (counter-clockwise)");

    const double electronEnergy = r.number("electronEnergy");  // GeV
    const double bendingRadius  = r.number("bendingRadius");   // m
    if (bendingRadius <= 0) r.fail("bendingRadius", "is not positive");

    // the dipole draws its energy after the Schwinger spectrum within a white band
    const int distributionType = r.integer("energyDistributionType");
    const int spreadType       = r.integer("energySpreadType");
    const double photonEnergy  = r.number("photonEnergy");
    double spread              = readEnergySpread(r, photonEnergy);
    r.ignore({"photonEnergyDistributionFile", "SeparateEnergies"});
    if (distributionType != ENERGY_DISTRIBUTION_VALUES)
        r.skip("energyDistributionType", "a dipole draws its energy after its own spectrum, within energySpread around photonEnergy");
    if (spreadType != SPREAD_WHITE_BAND) r.skip("energySpreadType", "a dipole draws its energy within a white band of width energySpread");

    // the vertical divergence of a dipole follows from its radiation; Ray-UI enables verDiv for it nonetheless
    r.skip("verDiv", "a dipole's vertical divergence follows from its spectrum and verEbeamDiv");
    r.skipUnless("sourceDepth", 0.0, "rays of a dipole start on its arc, which has no depth of its own");
    r.skip("photonFlux", "rayx traces relative intensities, not the absolute flux");

    return DipoleSource{
        .globalTransform                = sourceTransform(r, parentTransform),
        .numRays                        = readNumberOfRays(r),
        .bendingRadius                  = bendingRadius,
        .electronEnergyOrientation      = orientation == 0 ? ElectronEnergyOrientation::Clockwise : ElectronEnergyOrientation::Counterclockwise,
        .width                          = r.number("sourceWidth"),   // mm, sigma
        .height                         = r.number("sourceHeight"),  // mm, sigma
        .electronEnergy                 = electronEnergy,
        .criticalEnergy                 = criticalEnergy(electronEnergy, bendingRadius),
        .photonEnergy                   = photonEnergy,
        .verticalElectronBeamDivergence = r.number("verEbeamDiv"),  // as RAY-UI writes it, unconverted
        .energySpread                   = spread,
        .horizontalDivergence           = r.number("horDiv") * 1e-3,  // mrad -> rad, full width
    };
}

}  // namespace

std::optional<model_api::Source> translateSource(ObjectReader& r, const glm::dmat4& parentTransform, bool& skipped) {
    skipped           = false;
    const auto& type  = r.type();

    if (type == "Point Source") return translatePointSource(r, parentTransform);
    if (type == "Matrix Source") return translateMatrixSource(r, parentTransform);
    if (type == "Simple Undulator") return translateSimpleUndulator(r, parentTransform);
    if (type == "Dipole Source" || type == "Dipole") return translateDipole(r, parentTransform);

    if (type == "Circle Source") {
        skipped = true;
        RAYX_VERB << "RAY-UI import: skipped " << r.describe() << ": rayx has no source that emits on concentric cones";
        return std::nullopt;
    }
    if (type == "Pixel Source") {
        skipped = true;
        RAYX_VERB << "RAY-UI import: skipped " << r.describe() << ": rayx has no source that emits from a pattern of pixels";
        return std::nullopt;
    }
    return std::nullopt;
}

}  // namespace rayx::detail::rml
