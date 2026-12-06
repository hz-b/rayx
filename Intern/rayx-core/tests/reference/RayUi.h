/**
 *  @file
 *  @brief RAY-UI's beamline files and ray exports, read the way these tests understand them.
 *
 *  Everything here is an interpretation inferred from the files themselves, not from rayx's importer:
 *
 *  - A Ray-UI export (Export > RawRaysOutgoing) is a tab separated file: a `sep=` line, a header whose columns are
 *    `<object name>_<quantity>`, then one row per ray that reached the object. The quantities are RN (the ray's number
 *    at the source), RS (status, always 2 in our files), RO (always 0 at a source, 1 behind an element), OX OY OZ (the
 *    position), DX DY DZ (the direction), EN (the energy in eV), PL (a path length whose reference is unknown) and the
 *    Stokes parameters S0 S1 S2 S3. Rays lost before the object are absent: the RN column has gaps.
 *  - The position and direction are in the exported object's own frame. For a mirror, grating, zone plate or crystal
 *    that frame is rayx's too: surface in local xz, normal along +y, beam along +z (a plane mirror at 40 degrees reports
 *    DY = sin 40 degrees, OY = 0). For an image plane, a slit or a foil Ray-UI uses a frame with the beam along +z and
 *    the plane in local xy (OZ = 0, DZ about 1). rayx puts every surface in its local xz plane and a ray arriving at
 *    grazing angle theta travels along (0, -sin theta, cos theta), so at 90 degrees rayx's local -y is Ray-UI's z, and
 *    rayx's local z is Ray-UI's y (a rotation by -90 degrees about x): Ray-UI (X, Y, Z) = rayx (x, z, -y).
 *  - A matrix source emits floor(sqrt(N))^2 rays on a grid, n = floor(sqrt(N)) per axis, then repeats rays 0, 1, ...
 *    until there are N. Ray k sits at grid point ix = k mod n, iy = k div n (k taken mod n^2), and position and angle
 *    share the index: x = -W/2 + ix W/(n-1), y = -H/2 + iy H/(n-1), phi = -h/2 + ix h/(n-1), psi = -v/2 + iy v/(n-1),
 *    with W, H the source width and height [mm], h, v the divergences [mrad], and the direction
 *    (cos psi sin phi, -sin psi, cos psi cos phi) as in rayx. Checked against MatrixSource.csv to 4e-16, and against the
 *    duplicates in BoringImagePlane.csv (20 rays: 16 + rays 0..3 again) and every 200 ray export (196 + 4).
 */

#pragma once

#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <vector>

#include "rayx/rayx.h"

namespace rayx::test::reference {

/// the RAY-UI beamlines and exports, in tests/reference/input; the build passes in where that is
inline const std::filesystem::path INPUT_DIR = RAYX_TEST_REFERENCE_INPUT_DIR;

inline std::filesystem::path input(const std::string& file) { return INPUT_DIR / file; }

constexpr double DEG = 3.14159265358979323846 / 180.0;
constexpr double MRAD = 1e-3;

//////////////////////////////////////////////////////////////
// exports
//////////////////////////////////////////////////////////////

struct RayUiRow {
    int rn;
    glm::dvec3 position;
    glm::dvec3 direction;
    double energy;
    double s0;
};

struct RayUiExport {
    std::string objectName;  ///< the object the rays were exported at, from the column names
    std::vector<RayUiRow> rows;
};

inline RayUiExport readRayUiExport(const std::filesystem::path& file) {
    std::ifstream in(file);
    if (!in) throw std::runtime_error("cannot open " + file.string());

    std::string line;
    std::getline(in, line);  // sep=\t
    std::getline(in, line);  // header
    RayUiExport result;
    const auto firstColumn = line.substr(0, line.find('\t'));
    result.objectName      = firstColumn.substr(0, firstColumn.rfind("_RN"));

    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.empty()) continue;
        std::vector<double> v;
        std::istringstream cells(line);
        std::string cell;
        while (std::getline(cells, cell, '\t')) v.push_back(std::strtod(cell.c_str(), nullptr));
        if (v.size() < 12) throw std::runtime_error("short row in " + file.string() + ": " + line);
        result.rows.push_back(RayUiRow{
            .rn        = static_cast<int>(v[0]),
            .position  = {v[3], v[4], v[5]},
            .direction = {v[6], v[7], v[8]},
            .energy    = v[9],
            .s0        = v[11],
        });
    }
    return result;
}

//////////////////////////////////////////////////////////////
// beamline files, only as far as the order and names of the objects
//////////////////////////////////////////////////////////////

struct RmlObject {
    std::string name;
    std::string type;
};

inline bool isSourceType(const std::string& type) {
    return type.find("Source") != std::string::npos || type == "Simple Undulator" || type == "Dipole";
}

/// the objects of a beamline file in document order, groups flattened
inline std::vector<RmlObject> rmlObjects(const std::filesystem::path& file) {
    std::ifstream in(file);
    std::stringstream ss;
    ss << in.rdbuf();
    const auto text = ss.str();
    const std::regex objectTag(R"re(<object\s+name="([^"]*)"\s+type="([^"]*)")re");
    std::vector<RmlObject> result;
    for (auto it = std::sregex_iterator(text.begin(), text.end(), objectTag); it != std::sregex_iterator(); ++it)
        result.push_back({(*it)[1].str(), (*it)[2].str()});
    return result;
}

/// the index of the object named `name` in the imported beamline: sources first, then elements, each in file order
inline int importedIndex(const std::vector<RmlObject>& objects, const std::string& name) {
    int index = 0;
    for (const bool sources : {true, false})
        for (const auto& o : objects) {
            if (isSourceType(o.type) != sources) continue;
            if (o.name == name) return index;
            ++index;
        }
    return -1;
}

//////////////////////////////////////////////////////////////
// sources
//////////////////////////////////////////////////////////////

/// a ray as a source emits it, in the source's frame
struct Emission {
    glm::dvec3 origin;
    glm::dvec3 direction;
    double energy;
};

inline glm::dvec3 directionFromAngles(const double phi, const double psi) {
    return {std::cos(psi) * std::sin(phi), -std::sin(psi), std::cos(psi) * std::cos(phi)};
}

/// a matrix source as the RML writes it: lengths in mm, divergences in mrad, energy in eV
struct MatrixSourceParams {
    int numberRays;
    double width;
    double height;
    double horDiv;
    double verDiv;
    double energy;
};

/// ray number `rn` of a matrix source, see the file comment
inline Emission matrixSourceRay(const MatrixSourceParams& p, const int rn) {
    const int n  = static_cast<int>(std::floor(std::sqrt(static_cast<double>(p.numberRays)) + 1e-9));
    const int k  = rn % (n * n);
    const int ix = k % n, iy = k / n;
    auto at      = [n](const double full, const int i) { return n > 1 ? -full / 2 + i * full / (n - 1) : 0.0; };
    return Emission{
        .origin    = {at(p.width, ix), at(p.height, iy), 0.0},
        .direction = directionFromAngles(at(p.horDiv * MRAD, ix), at(p.verDiv * MRAD, iy)),
        .energy    = p.energy,
    };
}

//////////////////////////////////////////////////////////////
// frames
//////////////////////////////////////////////////////////////

/// the frame Ray-UI exports an object's rays in, relative to rayx's local frame of the object
enum class RayUiFrame {
    Same,  ///< sources, mirrors, gratings, zone plates, crystals: rayx's local frame
    Beam,  ///< image planes, slits, foils: beam along z, Ray-UI (X, Y, Z) = rayx (x, z, -y)
};

inline glm::dvec3 toRayUi(const RayUiFrame frame, const glm::dvec3 v) {
    return frame == RayUiFrame::Same ? v : glm::dvec3(v.x, v.z, -v.y);
}

/// the largest absolute component of a - b
inline double maxAbsDiff(const glm::dvec3 a, const glm::dvec3 b) {
    return std::max({std::abs(a.x - b.x), std::abs(a.y - b.y), std::abs(a.z - b.z)});
}

}  // namespace rayx::test::reference
