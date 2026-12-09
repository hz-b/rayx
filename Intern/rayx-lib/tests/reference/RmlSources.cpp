/**
 *  @file
 *  @brief The sources of RAY-UI files, imported and traced: where they emit, and what they emit, statistically.
 *
 *  The reading of the source parameters, and its evidence (RmlInterpretation.cpp has the reading of the rest):
 *
 *  - worldPosition / world{X,Y,Z}direction place the source like any other object. Events at a source are recorded in
 *    the source's frame (tests/README.md), so a moved source emits, in its own frame, exactly what the unmoved one does.
 *  - energyDistributionType 1 ("Values") takes the energy from photonEnergy [eV] and the spread parameters; 0 ("File")
 *    takes it from the .DAT file named by photonEnergyDistributionFile, and then photonEnergy and the spread parameters
 *    are written enabled="F".
 *  - energySpreadType: the value decides, the comment is only its label, and labels differ between RAY-UI versions:
 *    0 is "white band" in most files and "HardEdge" in PointSourceHardEdgeEnergy.rml, 1 is "SoftEdge" / "soft Edge",
 *    2 is "separate Energies". (PointSourceSoftEdge.rml is, despite its name, a white band: value 0, comment "white band".)
 *  - energySpreadUnit 0 ("eV") gives energySpread in eV, 1 ("%") in percent of photonEnergy.
 *  The readings of the energy spread below are rayx's established interpretation of these parameters; the files do not
 *  spell them out, and no Ray-UI export with a spread exists to confirm them.
 *  - A white band is uniform with full width energySpread: photonEnergy +- energySpread / 2. "Band" names an interval;
 *    Reference_RmlImport.PointSource reads it the same way.
 *  - Soft edge is a gaussian about photonEnergy with standard deviation energySpread (not its FWHM).
 *  - Separate energies: SeparateEnergies (written -5) is the number of energies, |-5| = 5, evenly spaced over the band
 *    photonEnergy +- energySpread / 2 with both ends: 0, 50, 100, 150, 200 eV, equally likely. The sign of -5 is
 *    unexplained.
 *  - A .DAT energy table: a comment line, a header "count min max flag" (11 10 20 1: 11 rows from 10 to 20 eV), then
 *    rows "energy weight". loadDatFile.rml and loadDatFile2.rml differ only in the disabled energySpreadType: 0 (white
 *    band) in the first, 1 (soft edge) in the second. Read: white band draws the tabulated energies themselves, by their
 *    weights; soft edge asks for a continuous spectrum, which in rayx's model is a density linear between the tabulated
 *    points (WeightedValuesDistribution with smooth weights, model_api.h), not a histogram of bins [E, E+1).
 *  - Dipole: sourceWidth and sourceHeight [mm] are the standard deviations of the electron beam's gaussian profile
 *    (an electron beam is gaussian). horDiv [mrad] is the full horizontal fan, emitted from the arc of radius
 *    bendingRadius [m]: a photon at horizontal angle phi starts at z = R sin(phi), within +-4350 mm * 0.5 mrad = 2.2 mm. The photon energy is
 * photonEnergy with the white band as for point sources, the dipole's own spectrum within it.
 *
 *  Statistical checks draw 20000 rays with a fixed seed (the files ask for 200; numRays is raised on the imported source,
 *  which does not change its distributions) and allow K_SIGMA standard errors (support/Statistics.h).
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>
#include <vector>

#include "reference/RayUi.h"
#include "support/Backends.h"
#include "support/Beamline.h"
#include "support/Statistics.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::reference;

namespace {

constexpr int SAMPLES = 20000;

/// bounds that hold exactly up to the rounding of E +- dE / 2 near 1e4 eV
constexpr double ENERGY_BOUND_TOLERANCE = 1e-9;

Beamline importOrThrow(const std::string& file) { return importRml(input(file)); }

/// the imported source of `file`, set to emit `numRays` rays; fails the test if it has no randomly sampled source
Object sourceWithRays(const std::string& file, const int numRays) {
    const auto beamline = importOrThrow(file);
    if (beamline.objects.empty() || !isSource(beamline.objects[0])) throw std::runtime_error(file + ": no source imported");
    auto source = beamline.objects[0];
    if (auto* p = std::get_if<PointSource>(&source))
        p->numRays = numRays;
    else if (auto* d = std::get_if<DipoleSource>(&source))
        d->numRays = numRays;
    else
        throw std::runtime_error(file + ": the source is neither a PointSource nor a DipoleSource, cannot sample it");
    return source;
}

/// the emission events of `source`, traced alone
Rays emit(const Object& source, const uint64_t seed = 1) {
    TraceOptions options;
    options.seed = seed;
    return trace(Beamline{{source}}, backends().front(), options);
}

std::vector<double> energiesOf(const std::string& file, const int numRays = SAMPLES) {
    const auto rays = emit(sourceWithRays(file, numRays));
    return rays.energy;
}

Moments momentsOf(const std::vector<double>& v) {
    Moments m;
    for (const double x : v) m.add(x);
    return m;
}

/// the sample excess kurtosis
double excessKurtosis(const std::vector<double>& v) {
    const auto m = momentsOf(v);
    double m4    = 0;
    for (const double x : v) m4 += std::pow(x - m.mean, 4);
    m4 /= static_cast<double>(v.size());
    return m4 / (m.variance() * m.variance()) - 3.0;
}

/**
 *  energies uniform on [lo, hi]: every one inside, and mean and standard deviation those of the uniform distribution,
 *  (lo + hi) / 2 and (hi - lo) / sqrt(12), within K_SIGMA standard errors (excess kurtosis -1.2)
 */
void expectUniform(const std::vector<double>& energies, const double lo, const double hi) {
    ASSERT_EQ(energies.size(), static_cast<size_t>(SAMPLES));
    const double tol = ENERGY_BOUND_TOLERANCE * std::max(std::abs(lo), std::abs(hi));
    int outside      = 0;
    for (const double e : energies)
        if (e < lo - tol || e > hi + tol) ++outside;
    EXPECT_EQ(outside, 0) << "energies outside [" << lo << ", " << hi << "], min " << *std::min_element(energies.begin(), energies.end()) << ", max "
                          << *std::max_element(energies.begin(), energies.end());

    const auto m    = momentsOf(energies);
    const double sd = (hi - lo) / std::sqrt(12.0);
    EXPECT_NEAR(m.mean, (lo + hi) / 2, K_SIGMA * standardError(sd, m.n)) << "mean";
    EXPECT_NEAR(m.sd(), sd, K_SIGMA * standardErrorOfSd(sd, m.n, -1.2)) << "standard deviation";
}

}  // namespace

//////////////////////////////////////////////////////////////
// where a moved source emits
//////////////////////////////////////////////////////////////

/**
 *  MatrixSourceMoved.rml is MatrixSource.rml with worldPosition (5, -5, 3) instead of the origin, nothing else changed.
 *  Comparing the moved source's emission events with MatrixSource.csv (Ray-UI's export of the unmoved source) alone
 *  would also pass if the importer dropped the position, so this test checks both halves:
 *  1. every emission event, in the source's frame, equals the row of MatrixSource.csv it is paired with (paired by
 *     position and direction within 1e-9, see RayUiComparison.cpp's EMISSION_MATCH), to 1e-12: the export prints 15
 *     digits of numbers below 1 (Reference_RayUiMatrixSource checks the closed form against it to 1e-15);
 *  2. a detector placed by hand perpendicular to global z at z = 100 is hit at the global point
 *     (5, -5, 3) + origin + t direction, t = (100 - 3) / direction.z: the rays do start at the moved source. 1e-10 mm:
 *     rounding along a 100 mm path.
 */
TEST(Reference_RmlSources, MovedSourceEmitsInItsOwnFrame) {
    auto beamline = importOrThrow("MatrixSourceMoved.rml");
    ASSERT_EQ(beamline.objects.size(), 1u);
    ASSERT_TRUE(isSource(beamline.objects[0]));
    const glm::dvec3 sourcePosition(5, -5, 3);
    constexpr double screenZ = 100;
    beamline.objects.push_back(detector(screenAt({0, 0, screenZ})));

    const auto rays    = trace(beamline, backends().front());
    const auto csv     = readRayUiExport(input("MatrixSource.csv"));
    const auto emitted = eventsAt(rays, 0);
    ASSERT_EQ(emitted.size(), csv.rows.size()) << "one emission per Ray-UI ray (100 = 10 x 10, no repeats)";

    std::vector<bool> used(emitted.size(), false);
    for (const auto& row : csv.rows) {
        int found = -1;
        for (size_t k = 0; k < emitted.size() && found < 0; ++k)
            if (!used[k] && maxAbsDiff(position(rays, emitted[k]), row.position) <= 1e-9 &&
                maxAbsDiff(direction(rays, emitted[k]), row.direction) <= 1e-9)
                found = static_cast<int>(k);
        if (found < 0) {
            ADD_FAILURE() << "no emission event equals Ray-UI's ray " << row.rn << " (origin " << row.position.x << ", " << row.position.y << ", "
                          << row.position.z << ") in the source's frame";
            continue;
        }
        used[found] = true;
        const int i = emitted[found];
        EXPECT_LE(maxAbsDiff(position(rays, i), row.position), 1e-12) << "RN " << row.rn;
        EXPECT_LE(maxAbsDiff(direction(rays, i), row.direction), 1e-12) << "RN " << row.rn;
        EXPECT_NEAR(rays.energy[i], row.energy, 1e-9) << "RN " << row.rn;

        // the same ray at the hand placed screen, in global coordinates
        const glm::dvec3 start = sourcePosition + row.position;
        const glm::dvec3 hit   = start + (screenZ - start.z) / row.direction.z * row.direction;
        int atScreen           = -1;
        for (int j = 0; j < rays.size(); ++j)
            if (rays.pathId[j] == rays.pathId[i] && rays.objectId[j] == 1) atScreen = j;
        if (atScreen < 0) {
            ADD_FAILURE() << "RN " << row.rn << " does not reach the screen at z = 100";
            continue;
        }
        // screenAt's frame: local x = global x, local z = global y, local -y = global z
        const glm::dvec3 local(hit.x, 0.0, hit.y);
        EXPECT_LE(maxAbsDiff(position(rays, atScreen), local), 1e-10)
            << "RN " << row.rn << ": the ray did not start at the moved source; hit at local " << rays.positionX[atScreen] << ", "
            << rays.positionY[atScreen] << ", " << rays.positionZ[atScreen] << ", expected " << local.x << ", " << local.y << ", " << local.z;
    }
}

//////////////////////////////////////////////////////////////
// point source energies
//////////////////////////////////////////////////////////////

/**
 *  White bands of point sources: energies uniform over photonEnergy +- energySpread / 2 (full width, file comment), in
 *  eV or, with energySpreadUnit "%", in percent of photonEnergy.
 *  - PointSourceHardEdge: 120.97 eV, white band, 12.1 eV: [114.92, 127.02]
 *  - PointSourceHardEdgeEnergy: 100 eV, type 0 (labelled "HardEdge"), 200 eV: [0, 200]
 *  - PointSourceHardEdgePercent: 100 eV, white band, 10 %: [95, 105]
 *  - PointSourceSoftEdge: 151 eV, white band (value 0, comment "white band", despite the name), 6 eV: [148, 154]
 *  Tolerances: every energy inside the band up to rounding; mean and sd within K_SIGMA standard errors of 20000
 *  samples (expectUniform).
 */
TEST(Reference_RmlSources, WhiteBandEnergiesAreUniformOverTheFullSpread) {
    struct Case {
        const char* file;
        double energy;
        double fullWidth;  ///< eV
    };
    for (const auto& c : {Case{"PointSourceHardEdge.rml", 120.97, 12.1}, Case{"PointSourceHardEdgeEnergy.rml", 100, 200},
                          Case{"PointSourceHardEdgePercent.rml", 100, 10.0 /* 10 % of 100 eV */}, Case{"PointSourceSoftEdge.rml", 151, 6}}) {
        SCOPED_TRACE(c.file);
        std::vector<double> energies;
        try {
            energies = energiesOf(c.file);
        } catch (const std::exception& e) {
            ADD_FAILURE() << e.what();
            continue;
        }
        expectUniform(energies, c.energy - c.fullWidth / 2, c.energy + c.fullWidth / 2);
    }
}

/**
 *  PointSourceSoftEdgeEnergy: 100 eV, soft edge (type 1), spread 200 eV: a gaussian about 100 eV. Checked: the mean is 100 eV within K_SIGMA standard
 * errors; the sample standard deviation is the spread, 200 eV (file comment), within K_SIGMA standard errors, which the FWHM reading (84.9 eV) is far
 * outside; and the excess kurtosis is that of a gaussian, 0, within K_SIGMA times its standard error sqrt(24 / n) = 0.035, which a uniform band
 * (-1.2) cannot meet. This puts 31 % of the energies below zero. The file asks for nothing else, so they are kept here; that a source must not emit
 * them is a rule for the validation (other/validate_me.md).
 */
TEST(Reference_RmlSources, SoftEdgeEnergiesAreGaussian) {
    const auto energies = energiesOf("PointSourceSoftEdgeEnergy.rml");
    ASSERT_EQ(energies.size(), static_cast<size_t>(SAMPLES));
    const auto m = momentsOf(energies);

    const double sigma = 200;
    EXPECT_NEAR(m.mean, 100, K_SIGMA * standardError(m.sd(), m.n)) << "mean";
    EXPECT_NEAR(m.sd(), sigma, K_SIGMA * standardErrorOfSd(sigma, m.n)) << "standard deviation, expected the spread";
    EXPECT_NEAR(excessKurtosis(energies), 0.0, K_SIGMA * std::sqrt(24.0 / m.n)) << "not gaussian";
}

/**
 *  PointSourceSeparateEnergies: 100 eV, separate energies (type 2), SeparateEnergies -5, spread 200 eV. Read (file
 *  comment): 5 energies 0, 50, 100, 150, 200 eV, equally likely. Checked: every
 *  energy is one of them (to 1e-9 eV), and each occurs with frequency 1/5 within K_SIGMA standard errors of a fraction.
 */
TEST(Reference_RmlSources, SeparateEnergiesAreEvenlySpacedOverTheSpread) {
    const auto energies = energiesOf("PointSourceSeparateEnergies.rml");
    ASSERT_EQ(energies.size(), static_cast<size_t>(SAMPLES));
    const std::vector<double> expected = {0, 50, 100, 150, 200};
    std::vector<int> counts(expected.size(), 0);
    int other = 0;
    for (const double e : energies) {
        bool matched = false;
        for (size_t k = 0; k < expected.size(); ++k)
            if (std::abs(e - expected[k]) <= 1e-9) ++counts[k], matched = true;
        if (!matched && other++ < 5) ADD_FAILURE() << "energy " << e << " eV is none of 0, 50, 100, 150, 200";
    }
    EXPECT_EQ(other, 0) << "energies that are none of the five";
    for (size_t k = 0; k < expected.size(); ++k)
        EXPECT_NEAR(counts[k] / static_cast<double>(SAMPLES), 0.2, K_SIGMA * standardErrorOfFraction(0.2, SAMPLES)) << expected[k] << " eV";
}

/**
 *  loadDatFile.rml: the energies of loadDatFile.DAT, drawn as separate values (energySpreadType 0, file comment). The
 *  table has weight 1 at 12, 15, 17 eV and 0 elsewhere. Checked: every energy is 12, 15 or 17, each with frequency 1/3
 *  within K_SIGMA standard errors of a fraction.
 */
TEST(Reference_RmlSources, EnergyTableDrawsTheTabulatedValues) {
    const auto energies = energiesOf("loadDatFile.rml");
    ASSERT_EQ(energies.size(), static_cast<size_t>(SAMPLES));
    std::map<double, int> counts = {{12, 0}, {15, 0}, {17, 0}};
    int other                    = 0;
    for (const double e : energies) {
        bool matched = false;
        for (auto& [value, count] : counts)
            if (std::abs(e - value) <= 1e-9) ++count, matched = true;
        if (!matched && other++ < 5) ADD_FAILURE() << "energy " << e << " eV is none of 12, 15, 17";
    }
    EXPECT_EQ(other, 0);
    for (const auto& [value, count] : counts)
        EXPECT_NEAR(count / static_cast<double>(SAMPLES), 1.0 / 3, K_SIGMA * standardErrorOfFraction(1.0 / 3, SAMPLES)) << value << " eV";
}

/**
 *  loadDatFile2.rml: the same table as a continuous spectrum (energySpreadType 1, soft edge, file comment): a density
 *  linear between the tabulated points (10 .. 20 eV, weights 0 0 1 0 0 1 0 1 0 0 0). That is three triangles of base 2
 *  and height 1, peaking at 12, 15 and 17 eV, each of probability 1/3: support [11, 13] and [14, 18], density zero
 *  elsewhere. Energies in (11, 12) and (14, 15) must occur, which a histogram of bins [E, E + 1) would exclude.
 *  Checked: no energy where the density is zero (beyond rounding, 1e-9 eV), and the empirical distribution function at
 *  every 0.25 eV from 10 to 20 equals the exact one within K_SIGMA standard errors of a fraction.
 */
TEST(Reference_RmlSources, ContinuousEnergyTableIsLinearBetweenThePoints) {
    const auto energies = energiesOf("loadDatFile2.rml");
    ASSERT_EQ(energies.size(), static_cast<size_t>(SAMPLES));

    const std::vector<double> xs = {10, 11, 12, 13, 14, 15, 16, 17, 18, 19, 20};
    const std::vector<double> ws = {0, 0, 1, 0, 0, 1, 0, 1, 0, 0, 0};
    // exact distribution function of the piecewise linear density, normalized
    double total = 0;
    for (size_t k = 0; k + 1 < xs.size(); ++k) total += (ws[k] + ws[k + 1]) / 2 * (xs[k + 1] - xs[k]);
    auto cdf = [&](const double x) {
        double area = 0;
        for (size_t k = 0; k + 1 < xs.size(); ++k) {
            if (x <= xs[k]) break;
            const double h     = std::min(x, xs[k + 1]) - xs[k];
            const double slope = (ws[k + 1] - ws[k]) / (xs[k + 1] - xs[k]);
            area += ws[k] * h + slope * h * h / 2;
        }
        return area / total;
    };

    int inZeroDensity = 0;
    for (const double e : energies) {
        const bool inSupport = (e >= 11 - 1e-9 && e <= 13 + 1e-9) || (e >= 14 - 1e-9 && e <= 18 + 1e-9);
        if (!inSupport && inZeroDensity++ < 5) ADD_FAILURE() << "energy " << e << " eV where the density is zero";
    }
    EXPECT_EQ(inZeroDensity, 0);

    for (double x = 10; x <= 20; x += 0.25) {
        const double p = cdf(x);
        const double observed =
            std::count_if(energies.begin(), energies.end(), [x](const double e) { return e <= x; }) / static_cast<double>(SAMPLES);
        // at p = 0 or 1 the standard error vanishes: allow one sample
        EXPECT_NEAR(observed, p, std::max(K_SIGMA * standardErrorOfFraction(p, SAMPLES), 1.0 / SAMPLES)) << "P(E <= " << x << " eV)";
    }
}

//////////////////////////////////////////////////////////////
// dipole sources
//////////////////////////////////////////////////////////////

/**
 *  Dipole energies lie within the white band photonEnergy +- energySpread / 2 (file comment), and are positive.
 *  - dipole_energySpread: 1000 eV, 23000 eV: (0, 12500] eV, as the band's lower end is negative. Also not all equal.
 *  - dipole_energySpread_percent: 1000 eV, 10 %: [950, 1050] eV. The band is narrow against the critical energy
 *    (Ec = 0.665 E^2 B keV with B = 3.3356 E / R = 1.304 T for E = 1.7 GeV, R = 4.35 m: 2.5 keV, so E / Ec = 0.4),
 *    where the photon number spectrum falls like E^-1.3 and the power spectrum like E^-0.3: over +-5 % the density
 *    varies by at most +-7 %, so each fifth of the band holds 0.2 +- 0.03 of the rays, plus K_SIGMA standard errors.
 *    That checks the band is filled and not, e.g., only its centre.
 */
TEST(Reference_RmlSources, DipoleEnergiesLieWithinTheSpread) {
    {
        SCOPED_TRACE("dipole_energySpread.rml");
        const auto energies = energiesOf("dipole_energySpread.rml", 5000);
        ASSERT_EQ(energies.size(), 5000u);
        const auto [lo, hi] = std::minmax_element(energies.begin(), energies.end());
        EXPECT_GT(*lo, 0.0) << "photon energies are positive";
        EXPECT_LE(*hi, 12500 * (1 + ENERGY_BOUND_TOLERANCE)) << "above the band 1000 + 23000 / 2";
        EXPECT_GT(*hi - *lo, 1.0) << "all energies equal: the spread was dropped";
    }
    {
        SCOPED_TRACE("dipole_energySpread_percent.rml");
        constexpr int n     = 5000;
        const auto energies = energiesOf("dipole_energySpread_percent.rml", n);
        ASSERT_EQ(energies.size(), static_cast<size_t>(n));
        int outside = 0;
        std::vector<int> fifths(5, 0);
        for (const double e : energies) {
            if (e < 950 * (1 - ENERGY_BOUND_TOLERANCE) || e > 1050 * (1 + ENERGY_BOUND_TOLERANCE)) {
                ++outside;
                continue;
            }
            ++fifths[std::clamp(static_cast<int>((e - 950) / 20), 0, 4)];
        }
        EXPECT_EQ(outside, 0) << "energies outside 950 .. 1050 eV";
        for (int k = 0; k < 5; ++k)
            EXPECT_NEAR(fifths[k] / static_cast<double>(n), 0.2, 0.03 + K_SIGMA * standardErrorOfFraction(0.2, n))
                << "fraction in " << 950 + 20 * k << " .. " << 970 + 20 * k << " eV";
    }
}

/**
 *  dipole_plain.rml: sourceWidth 0.065 mm, sourceHeight 0.04 mm, horDiv 1 mrad, bendingRadius 4.35 m (file comment:
 *  gaussian electron beam of those sigmas, photons from the arc).
 *  Checked, in the source's frame:
 *  - x: mean 0, sd 0.065 mm within K_SIGMA standard errors of a normal distribution. The arc moves a photon emitted at
 *    angle phi sideways by R (1 - cos phi) <= 4350 mm * (0.5 mrad)^2 / 2 = 5.4e-4 mm, which is added to the mean's
 *    tolerance; its effect on the sd (variance 3e-7 against 4.2e-3) is far below the sd's tolerance.
 *  - y: mean 0, sd 0.04 mm, likewise.
 *  - z: the arc, z = R sin(phi) with phi uniform over the 1 mrad fan: |z| <= 4350 sin(0.5 mrad) = 2.175 mm (to rounding),
 *    mean 0 and sd 2.175 / sqrt(3) within K_SIGMA standard errors of a uniform distribution. A dipole emits the same
 *    into every horizontal angle, so phi is uniform. With the electron beam's horizontal size added to z the sd would
 *    change by 1e-4 relative, below the tolerance.
 */
TEST(Reference_RmlSources, DipolePositions) {
    const auto rays = emit(sourceWithRays("dipole_plain.rml", SAMPLES));
    ASSERT_EQ(rays.size(), SAMPLES);
    Moments x, y, z;
    double maxAbsZ = 0;
    for (int i = 0; i < rays.size(); ++i) {
        x.add(rays.positionX[i]);
        y.add(rays.positionY[i]);
        z.add(rays.positionZ[i]);
        maxAbsZ = std::max(maxAbsZ, std::abs(rays.positionZ[i]));
    }
    const double sagitta = 4350 * 0.0005 * 0.0005 / 2;
    EXPECT_NEAR(x.mean, 0, K_SIGMA * standardError(0.065, x.n) + sagitta) << "x mean";
    EXPECT_NEAR(x.sd(), 0.065, K_SIGMA * standardErrorOfSd(0.065, x.n)) << "x sd (sourceWidth as sigma)";
    EXPECT_NEAR(y.mean, 0, K_SIGMA * standardError(0.04, y.n)) << "y mean";
    EXPECT_NEAR(y.sd(), 0.04, K_SIGMA * standardErrorOfSd(0.04, y.n)) << "y sd (sourceHeight as sigma)";

    const double halfArc = 4350 * std::sin(0.0005);
    EXPECT_LE(maxAbsZ, halfArc * (1 + 1e-9)) << "z beyond the arc";
    const double zSd = halfArc / std::sqrt(3.0);
    EXPECT_NEAR(z.mean, 0, K_SIGMA * standardError(zSd, z.n)) << "z mean";
    EXPECT_NEAR(z.sd(), zSd, K_SIGMA * standardErrorOfSd(zSd, z.n, -1.2)) << "z sd (the arc of the 1 mrad fan)";
}
