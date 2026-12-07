/**
 *  @file
 *  @brief RAY-UI's beamlines, imported and traced sequentially, compared ray by ray with Ray-UI's own exports.
 *
 *  Every case pairs a beamline file with a Ray-UI export of it (the pairs checked against the column names, ray
 *  counts and the source parameters). The sources are deterministic: matrix sources,
 *  and one point source with no width and no divergence. How the comparison works, and why, see RayUi.h:
 *
 *  1. Each Ray-UI row carries RN, the ray's number at the source. From RN and the source parameters as written in the
 *     file, the ray's emission follows in closed form. Each row is paired with the rayx ray whose emission event
 *     (event 0, in the source's frame) is that emission, so that the order in which rayx emits does not matter.
 *  2. The rayx ray's event at the exported object, converted to Ray-UI's frame of that object, must equal the row.
 *  3. Rays Ray-UI lost before the object must not reach it in rayx either, and the other way round.
 *
 *  Tolerances, the same for every case:
 *  - positions 1e-8 mm, plus the direction tolerance times the hit's distance from the object's origin. Ray-UI writes
 *    15 significant digits, 1e-12 mm at coordinates of 1e3 mm. Two correct double precision codes differ by rounding
 *    along paths of up to 1e4 mm, amplified by grazing angles down to 1 degree (factor 60): about 1e-16 * 1e4 * 60 =
 *    6e-11 mm, and 1e-8 leaves a factor of 100. A direction that differs within its tolerance moves a hit far from
 *    the origin by that much more: in PlaneGratingDevAzMisVLS the rays land 2.8 m off the image plane's centre at a
 *    grazing angle, and a direction difference of 4e-12 becomes 3.6e-8 mm there.
 *  - directions 1e-10 (unit vectors). The same rounding, without the path length; a position error of 1e-8 mm on a
 *    surface with radius >= 300 mm tilts its normal by < 1e-10.
 *  - energies 1e-9 eV. Nothing here changes a ray's energy; this is the printing of "100" and "640".
 *  - intensity (only where Ray-UI derived a reflectivity from the material, the multilayer cone) 1e-3 against S0, see
 *    there.
 *  Path length (PL) is not compared: its reference point is unknown (5.94 behind a mirror 10 m from the source). The
 *  other Stokes parameters are not compared either: their frame is not documented.
 */

#include <gtest/gtest.h>

#include <algorithm>
#include <functional>
#include <iomanip>
#include <map>
#include <optional>
#include <ostream>
#include <sstream>
#include <string>
#include <tuple>
#include <vector>

#include "reference/RayUi.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::reference;

namespace {

constexpr double POSITION_TOLERANCE  = 1e-8;   ///< mm, see the file comment
constexpr double DIRECTION_TOLERANCE = 1e-10;  ///< see the file comment
constexpr double ENERGY_TOLERANCE    = 1e-9;   ///< eV, see the file comment

/**
 *  how close a rayx emission must be to a closed form one to be paired with it. Only identifies rays: neighbouring grid
 *  points are 1e-4 rad and 4e-3 mm apart, and equivalent formulas for the grid differ by 1e-16.
 */
constexpr double EMISSION_MATCH = 1e-9;

/**
 *  A deviation from Ray-UI that is understood and documented in RAYUI_DEVIATIONS.md. Its bounds are the measured
 *  deviation with a small margin for rounding on other backends: the comparison is deterministic, so anything beyond
 *  them is new drift and fails.
 */
struct KnownDeviation {
    double position;   ///< mm
    double direction;  ///< of the unit direction
    const char* reason;
};

const char* const TOROID_NEWTON =
    "rayx intersects toroids to 1e-9 mm; Ray-UI stops its Newton iteration at steps below 1e-4 mm and keeps the point from "
    "before the last step (RAYUI_DEVIATIONS.md, toroid intersection)";

struct ReferenceCase {
    const char* name;
    const char* rml;
    const char* csv;
    /**
     *  the ray with number RN, as the source emits it; nullopt for a ray that rayx does not emit: RAY-UI repeats the
     *  first rays of its matrix source when numberRays is not a square, and the importer emits the square only
     */
    std::function<std::optional<Emission>(int)> emission;
    RayUiFrame frame;                       ///< the frame of the exported object
    /**
     *  Ray-UI's crystal drops rays at random by their reflectivity (crystal.csv and crystalRayUI.csv, two exports of the
     *  same file, keep rays 3,4,5 and 3,4 of 9). rayx keeps them and lowers their intensity, so here every Ray-UI ray
     *  must be in rayx, not the other way round.
     */
    bool rayUiDropsRays = false;
    std::optional<double> intensityTolerance = std::nullopt;  ///< compare |E|^2 with S0
    /// an understood deviation from Ray-UI, see RAYUI_DEVIATIONS.md; replaces the position and direction tolerances
    std::optional<KnownDeviation> knownDeviation = std::nullopt;
};

void PrintTo(const ReferenceCase& c, std::ostream* os) { *os << c.name; }

std::function<std::optional<Emission>(int)> matrix(const MatrixSourceParams p) {
    return [p](const int rn) -> std::optional<Emission> {
        const int n = static_cast<int>(std::floor(std::sqrt(static_cast<double>(p.numberRays)) + 1e-9));
        if (rn >= n * n) return std::nullopt;
        return matrixSourceRay(p, rn);
    };
}

// the matrix sources of the files, as written there: rays, width, height [mm], divergences [mrad], energy [eV]
const MatrixSourceParams STANDARD_20  = {20, 0.065, 0.04, 1, 1, 100};
const MatrixSourceParams STANDARD_200 = {200, 0.065, 0.04, 1, 1, 100};
const MatrixSourceParams POINT_200    = {200, 0, 0, 1, 1, 100};
const MatrixSourceParams RZP_640      = {200, 0, 0, 1, 1, 640};

std::vector<ReferenceCase> cases() {
    using F = RayUiFrame;
    return {
        // sources and image planes
        {"MatrixSource", "MatrixSource.rml", "MatrixSource.csv", matrix({100, 0.065, 0.04, 1, 1, 100}), F::Same},
        {"ImagePlane", "ImagePlane.rml", "ImagePlane.csv", matrix({4, 0.065, 0.04, 0, 0, 100}), F::Beam},
        {"BoringImagePlane", "BoringImagePlane.rml", "BoringImagePlane.csv", matrix(STANDARD_20), F::Beam},
        // plane mirrors: exported at the mirror, with azimuth, misaligned, four in a row
        {"PlaneMirror", "PlaneMirror.rml", "PlaneMirror.csv", matrix({100, 0.065, 0.04, 1, 1, 100}), F::Same},
        {"PlaneMirrorDef", "PlaneMirrorDef.rml", "PlaneMirrorDef.csv", matrix(STANDARD_20), F::Beam},
        {"PlaneMirrorMis", "PlaneMirrorMis.rml", "PlaneMirrorMis.csv", matrix(STANDARD_20), F::Beam},
        {"Ellipsoid_PM", "Ellipsoid_PM.rml", "Ellipsoid_PM.csv", matrix(POINT_200), F::Beam},
        {"globalCoordinates_20rays", "globalCoordinates_20rays.rml", "globalCoordinates_20rays.csv", matrix(STANDARD_20), F::Beam},
        // curved mirrors
        {"SphereMirrorDefault", "SphereMirrorDefault.rml", "SphereMirrorDefault.csv", matrix(STANDARD_20), F::Beam},
        // measured: 2.4e-6 mm, 3.0e-9 and 1.2e-6 mm, 1.5e-9
        {"toroid", "toroid.rml", "toroid.csv", matrix(STANDARD_200), F::Beam, false, std::nullopt, KnownDeviation{5e-6, 6e-9, TOROID_NEWTON}},
        {"toroid_swapped", "toroid_swapped.rml", "toroid_swapped.csv", matrix(STANDARD_200), F::Beam, false, std::nullopt,
         KnownDeviation{3e-6, 3e-9, TOROID_NEWTON}},
        {"Ellipsoid_DGIA", "Ellipsoid_DGIA.rml", "Ellipsoid_DGIA.csv", matrix(POINT_200), F::Beam},
        {"Ellipsoid_MB", "Ellipsoid_MB.rml", "Ellipsoid_MB.csv",
         // a point source without width or divergence: every ray leaves the origin along z
         [](int) { return Emission{{0, 0, 0}, {0, 0, 1}, 100}; }, F::Beam},
        {"ellipsoid_ip_200mirrormis", "ellipsoid_ip_200mirrormis.rml", "ellipsoid_ip_200mirrormis.csv", matrix(STANDARD_200), F::Beam},
        {"pm_ell_ip_200mirrormis", "pm_ell_ip_200mirrormis.rml", "pm_ell_ip_200mirrormis.csv", matrix(STANDARD_200), F::Beam},
        {"CylinderDefault", "CylinderDefault.rml", "CylinderDefault.csv", matrix(STANDARD_200), F::Beam},
        {"Cone", "Cone.rml", "Cone.csv", matrix(STANDARD_200), F::Beam},
        // a cone with a two layer Au coating; Ray-UI derived the reflectivity from the material, so S0 is compared.
        // 1e-3: Ray-UI prints S0 with 6 digits, and both codes compute Fresnel reflectivity from tabulated optical
        // constants (assumed Henke's for Au at 19.3 g/cm^3), whose interpolation may differ in the 4th digit
        {"MultilayerCone", "MultilayerCone.rml", "MultilayerCone.csv", matrix({9, 0.065, 0.04, 1, 1, 100}), F::Beam, false, 1e-3},
        {"MultilayerCone_AtCone", "MultilayerCone.rml", "Cone-RawRaysOutgoing.csv", matrix({9, 0.065, 0.04, 1, 1, 100}), F::Same, false, 1e-3},
        // gratings
        {"PlaneGratingDeviationDefault", "PlaneGratingDeviationDefault.rml", "PlaneGratingDeviationDefault.csv", matrix(STANDARD_20), F::Beam},
        {"PlaneGratingDeviationAz", "PlaneGratingDeviationAz.rml", "PlaneGratingDeviationAz.csv", matrix(STANDARD_20), F::Beam},
        {"PlaneGratingDeviationAzMis", "PlaneGratingDeviationAzMis.rml", "PlaneGratingDeviationAzMis.csv", matrix(STANDARD_20), F::Beam},
        {"PlaneGratingIncAzMis", "PlaneGratingIncAzMis.rml", "PlaneGratingIncAzMis.csv", matrix(STANDARD_20), F::Beam},
        {"PlaneGratingDevAzMisVLS", "PlaneGratingDevAzMisVLS.rml", "PlaneGratingDevAzMisVLS.csv", matrix(STANDARD_200), F::Beam},
        // SphereGrating.csv, not SphereGratingRayUI.csv: the latter predates the change of the file's source depth to 0
        {"SphereGrating", "SphereGrating.rml", "SphereGrating.csv", matrix(STANDARD_200), F::Beam},
        // measured: 1.2e-5 mm, 1.8e-8
        {"ToroidGrating", "ToroidGrating.rml", "ToroidGrating.csv", matrix({4, 0.065, 0.04, 1, 1, 100}), F::Beam, false, std::nullopt,
         KnownDeviation{3e-5, 4e-8, TOROID_NEWTON}},
        // reflection zone plates
        {"ReflectionZonePlateDefault", "ReflectionZonePlateDefault.rml", "ReflectionZonePlateDefault.csv", matrix(STANDARD_20), F::Beam},
        {"ReflectionZonePlateDefault200", "ReflectionZonePlateDefault200.rml", "ReflectionZonePlateDefault200.csv", matrix(STANDARD_200), F::Beam},
        // measured: 4.1e-3 mm, 3.0e-6. A hit up to 1e-4 mm off tilts the normal, and the image plane is a metre away
        {"ReflectionZonePlateDefault200Toroid", "ReflectionZonePlateDefault200Toroid.rml", "ReflectionZonePlateDefault200Toroid.csv",
         matrix(STANDARD_200), F::Beam, false, std::nullopt, KnownDeviation{1e-2, 6e-6, TOROID_NEWTON}},
        {"ReflectionZonePlateAzim200", "ReflectionZonePlateAzim200.rml", "ReflectionZonePlateAzim200.csv", matrix(STANDARD_200), F::Beam},
        {"ReflectionZonePlateMis", "ReflectionZonePlateMis.rml", "ReflectionZonePlateMis.csv", matrix(STANDARD_200), F::Beam},
        {"RZP_misalignment", "RZP_misalignment.rml", "RZP_misalignment.csv", matrix({9, 0, 0, 1, 1, 640}), F::Beam},
        {"RZP_plane", "test-rzp-1-plane.rml", "test-rzp-1-plane.csv", matrix(RZP_640), F::Beam},
        {"RZP_spherical", "test-rzp-1-spherical.rml", "test-rzp-1-spherical.csv", matrix(RZP_640), F::Beam},
        // transmission and crystals
        {"Foil", "Foil.rml", "Foil.csv", matrix({9, 0.065, 0.04, 1, 1, 100}), F::Beam},
        {"Crystal", "crystal.rml", "crystal.csv", matrix({9, 0.065, 0.04, 1, 1, 10000}), F::Beam, true},
        // measured: 7.1e-5 mm in x only, directions equal to the last digit
        {"Crystal_AtCrystal", "crystal.rml", "crystalRayUI.csv", matrix({9, 0.065, 0.04, 1, 1, 10000}), F::Same, true, std::nullopt,
         KnownDeviation{1.5e-4, DIRECTION_TOLERANCE,
                        "Ray-UI's crystal-frame export contradicts its own image plane export of the same rays (RAYUI_DEVIATIONS.md, "
                        "crystal frame)"}},
    };
}

std::string listOf(const std::vector<int>& numbers) {
    std::ostringstream os;
    for (size_t i = 0; i < numbers.size() && i < 12; ++i) os << (i ? ", " : "") << numbers[i];
    if (numbers.size() > 12) os << ", ... (" << numbers.size() << " in all)";
    return os.str();
}

std::string str(const glm::dvec3 v) {
    std::ostringstream os;
    os.precision(15);
    os << "(" << v.x << ", " << v.y << ", " << v.z << ")";
    return os.str();
}

/// the worst deviation of one quantity over all rays, and where
std::string scientific(const double value) {
    std::ostringstream os;
    os << std::scientific << std::setprecision(2) << value;
    return os.str();
}

struct Worst {
    double deviation = 0.0;
    int rn           = -1;
    std::string detail;

    void add(const double d, const int rayNumber, const std::function<std::string()>& describe) {
        if (d <= deviation) return;
        deviation = d;
        rn        = rayNumber;
        detail    = describe();
    }
};

}  // namespace

class Reference_RayUi : public testing::TestWithParam<std::tuple<ReferenceCase, DeviceType>> {};

TEST_P(Reference_RayUi, MatchesTheRayUiExportRayByRay) {
    const auto& [c, device] = GetParam();
    const auto rml          = input(c.rml);
    SCOPED_TRACE(c.knownDeviation ? std::string("known deviation from Ray-UI: ") + c.knownDeviation->reason : std::string("no known deviation"));

    Beamline beamline;
    try {
        beamline = importRml(rml);
    } catch (const std::exception& e) {
        FAIL() << "importRml(" << c.rml << ") threw: " << e.what();
    }

    const auto expected = readRayUiExport(input(c.csv));
    ASSERT_FALSE(expected.rows.empty());
    const auto objects = rmlObjects(rml);
    ASSERT_EQ(beamline.objects.size(), objects.size()) << "every object of " << c.rml << " is supported, none may be skipped";
    const int exportId = importedIndex(objects, expected.objectName);
    ASSERT_GE(exportId, 0) << "no object named " << expected.objectName << " in " << c.rml;

    const auto rays = trace(beamline, device);
    ASSERT_TRUE(rays.isValid());

    // per ray: its emission and its event at the exported object
    struct Path {
        int emitted = -1;
        int atExport = -1;
        bool paired = false;
    };
    std::map<int, Path> paths;
    for (int i = 0; i < rays.size(); ++i) {
        auto& path = paths[rays.pathId[i]];
        if (rays.objectId[i] == 0 && rays.eventType[i] == EventType::Emitted) path.emitted = i;
        const auto exportEvent = exportId == 0 ? EventType::Emitted : EventType::HitElement;
        if (rays.objectId[i] == exportId && rays.eventType[i] == exportEvent) path.atExport = i;
    }

    std::vector<int> notEmitted, lostInRayx, extraInRayx;
    Worst position, direction, energy, intensity;
    int compared = 0;

    for (const auto& row : expected.rows) {
        const auto emission = c.emission(row.rn);
        if (!emission) continue;
        const auto& e = *emission;
        Path* match   = nullptr;
        for (auto& [id, path] : paths) {
            if (path.paired || path.emitted < 0) continue;
            const int i = path.emitted;
            if (maxAbsDiff(test::position(rays, i), e.origin) <= EMISSION_MATCH && maxAbsDiff(test::direction(rays, i), e.direction) <= EMISSION_MATCH &&
                std::abs(rays.energy[i] - e.energy) <= EMISSION_MATCH * e.energy) {
                match = &path;
                break;
            }
        }
        if (!match) {
            notEmitted.push_back(row.rn);
            continue;
        }
        match->paired = true;
        if (match->atExport < 0) {
            lostInRayx.push_back(row.rn);
            continue;
        }

        const int i    = match->atExport;
        const auto pos = toRayUi(c.frame, test::position(rays, i));
        const auto dir = toRayUi(c.frame, test::direction(rays, i));
        ++compared;
        // the deviation relative to what this ray is allowed, see the tolerances in the file comment
        const double allowed = c.knownDeviation ? c.knownDeviation->position : POSITION_TOLERANCE + DIRECTION_TOLERANCE * glm::length(row.position);
        position.add(maxAbsDiff(pos, row.position) / allowed, row.rn, [&] {
            return "rayx " + str(pos) + ", Ray-UI " + str(row.position) + ", deviation " + scientific(maxAbsDiff(pos, row.position)) +
                   " mm, allowed " + scientific(allowed) + " mm";
        });
        direction.add(maxAbsDiff(dir, row.direction), row.rn, [&] { return "rayx " + str(dir) + ", Ray-UI " + str(row.direction); });
        energy.add(std::abs(rays.energy[i] - row.energy), row.rn,
                   [&] { return "rayx " + std::to_string(rays.energy[i]) + ", Ray-UI " + std::to_string(row.energy); });
        if (c.intensityTolerance) {
            const double rayxIntensity = test::intensity(field(rays, i));
            intensity.add(std::abs(rayxIntensity - row.s0), row.rn,
                          [&] { return "rayx |E|^2 " + std::to_string(rayxIntensity) + ", Ray-UI S0 " + std::to_string(row.s0); });
        }
    }

    for (const auto& [id, path] : paths)
        if (!path.paired && path.atExport >= 0) extraInRayx.push_back(id);

    EXPECT_TRUE(notEmitted.empty()) << notEmitted.size() << " of " << expected.rows.size()
                                    << " Ray-UI rays have no rayx ray emitted like them, RN: " << listOf(notEmitted);
    EXPECT_TRUE(lostInRayx.empty()) << lostInRayx.size() << " rays reach " << expected.objectName << " in Ray-UI but not in rayx, RN: "
                                    << listOf(lostInRayx);
    if (!c.rayUiDropsRays) {
        EXPECT_TRUE(extraInRayx.empty()) << extraInRayx.size() << " rays reach " << expected.objectName
                                         << " in rayx but not in Ray-UI, rayx path ids: " << listOf(extraInRayx);
    }

    EXPECT_LE(position.deviation, 1.0) << "worst position, relative to its allowance, of " << compared << " rays at RN " << position.rn << ": "
                                       << position.detail;
    const double directionTolerance = c.knownDeviation ? c.knownDeviation->direction : DIRECTION_TOLERANCE;
    EXPECT_LE(direction.deviation, directionTolerance) << "worst direction of " << compared << " rays at RN " << direction.rn << ": "
                                                        << direction.detail;
    EXPECT_LE(energy.deviation, ENERGY_TOLERANCE) << "worst energy at RN " << energy.rn << ": " << energy.detail;
    if (c.intensityTolerance) {
        EXPECT_LE(intensity.deviation, *c.intensityTolerance) << "worst intensity at RN " << intensity.rn << ": " << intensity.detail;
    }
}

INSTANTIATE_TEST_SUITE_P(, Reference_RayUi, testing::Combine(testing::ValuesIn(cases()), testing::ValuesIn(backends())),
                         [](const testing::TestParamInfo<std::tuple<ReferenceCase, DeviceType>>& info) {
                             const auto backend = backendName(testing::TestParamInfo<DeviceType>(std::get<1>(info.param), info.index));
                             return std::string(std::get<0>(info.param).name) + "_" + backend;
                         });

/**
 *  The closed form of the matrix source (RayUi.h) against Ray-UI's own export of the source, without rayx: the evidence
 *  for the interpretation the comparisons above pair rays with. 15 printed digits of numbers below 1: 1e-15.
 */
TEST(Reference_RayUiMatrixSource, ClosedFormReproducesTheExport) {
    const auto exported = readRayUiExport(input("MatrixSource.csv"));
    ASSERT_EQ(exported.rows.size(), 100u);
    for (const auto& row : exported.rows) {
        const auto e = matrixSourceRay({100, 0.065, 0.04, 1, 1, 100}, row.rn);
        EXPECT_LE(maxAbsDiff(e.origin, row.position), 1e-15) << "RN " << row.rn;
        EXPECT_LE(maxAbsDiff(e.direction, row.direction), 1e-15) << "RN " << row.rn;
        EXPECT_EQ(e.energy, row.energy);
    }
}

/// Ray-UI repeats the first rays when the ray count is not a square: 20 rays are 16 on a 4 x 4 grid, then 0..3 again
TEST(Reference_RayUiMatrixSource, ExtraRaysRepeatTheFirstOnes) {
    const auto exported = readRayUiExport(input("BoringImagePlane.csv"));
    ASSERT_EQ(exported.rows.size(), 20u);
    for (int k = 16; k < 20; ++k) {
        EXPECT_EQ(exported.rows[k].position, exported.rows[k - 16].position) << "RN " << k;
        EXPECT_EQ(exported.rows[k].direction, exported.rows[k - 16].direction) << "RN " << k;
    }
}
