/**
 *  @file
 *  @brief What imported RAY-UI beamlines consist of, and that an imported ellipsoid focusses.
 *
 *  The reading of the files follows RmlInterpretation.cpp (placement from world*, image planes turned to rayx's frame,
 *  areas as RectArea{along local x, along the other surface axis}) and Rml.h: sources first, then elements in file
 *  order; what rayx does not support (here the Circle and Pixel sources) is skipped.
 */

#include <gtest/gtest.h>

#include <cmath>
#include <string>
#include <variant>
#include <vector>

#include "reference/RayUi.h"
#include "support/Backends.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::reference;

namespace {

Beamline importOrThrow(const std::string& file) { return importRml(input(file)); }

/// the largest difference of the rotation and position parts
double transformDiff(const glm::dmat4& a, const glm::dmat4& b) {
    double d = 0;
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 3; ++row) d = std::max(d, std::abs(a[col][row] - b[col][row]));
    return d;
}

/// a frame from the world* values of a file: columns x, y, z, position
glm::dmat4 frame(const glm::dvec3 position, const glm::dvec3 x, const glm::dvec3 y, const glm::dvec3 z) {
    glm::dmat4 m(1.0);
    m[0] = glm::dvec4(x, 0);
    m[1] = glm::dvec4(y, 0);
    m[2] = glm::dvec4(z, 0);
    m[3] = glm::dvec4(position, 1);
    return m;
}

template <typename B>
bool hasBehavior(const Object& o) {
    const auto* e = std::get_if<SurfaceElement>(&o);
    return e && std::holds_alternative<B>(e->behavior);
}

}  // namespace

//////////////////////////////////////////////////////////////
// structure
//////////////////////////////////////////////////////////////

/**
 *  allBeamlineObjects.rml: six sources (Point, Circle, Dipole, Matrix, Pixel, Simple Undulator) and twelve elements
 *  (Cone, Cylinder, Ellipsoid, Paraboloid, Plane Mirror, Toroid, Slit, Plane Grating, Spherical Grating, Sphere,
 *  Reflection Zoneplate, ImagePlane), in that file order. rayx has no Circle or Pixel source, and Rml.h says unsupported objects are skipped: 4
 * sources, then the 12 elements, 16 objects. Checked per position: the kind of source (Point -> PointSource, Dipole -> DipoleSource, Matrix
 *  -> PointSource or ProductSource, as Reference_RmlImport.SourcesComeFirst allows, Simple Undulator ->
 *  SimpleUndulatorSource) and of behavior (mirrors MirrorBehavior, slit SlitBehavior, gratings GratingBehavior, zone
 *  plate RzpBehavior, image plane DetectorBehavior).
 */
TEST(Reference_RmlBeamlines, AllObjectsImportExceptUnsupportedSources) {
    const auto beamline = importOrThrow("allBeamlineObjects.rml");
    ASSERT_EQ(beamline.objects.size(), 16u) << "4 supported sources and 12 elements";
    const auto& o = beamline.objects;
    EXPECT_TRUE(std::holds_alternative<PointSource>(o[0])) << "Point Source";
    EXPECT_TRUE(std::holds_alternative<DipoleSource>(o[1])) << "Dipole Source";
    EXPECT_TRUE(std::holds_alternative<PointSource>(o[2]) || std::holds_alternative<ProductSource>(o[2])) << "Matrix Source";
    EXPECT_TRUE(std::holds_alternative<SimpleUndulatorSource>(o[3])) << "Simple Undulator";
    const std::vector<std::string> mirrors = {"Cone", "Cylinder", "Ellipsoid", "Paraboloid", "Plane Mirror", "Toroid"};
    for (size_t k = 0; k < mirrors.size(); ++k) EXPECT_TRUE(hasBehavior<MirrorBehavior>(o[4 + k])) << mirrors[k];
    EXPECT_TRUE(hasBehavior<SlitBehavior>(o[10])) << "Slit";
    EXPECT_TRUE(hasBehavior<GratingBehavior>(o[11])) << "Plane Grating";
    EXPECT_TRUE(hasBehavior<GratingBehavior>(o[12])) << "Spherical Grating";
    EXPECT_TRUE(hasBehavior<MirrorBehavior>(o[13])) << "Sphere";
    EXPECT_TRUE(hasBehavior<RzpBehavior>(o[14])) << "Reflection Zoneplate";
    EXPECT_TRUE(hasBehavior<DetectorBehavior>(o[15])) << "ImagePlane";
}

/**
 *  NoSource.rml: a plane mirror and an image plane, no source. Rml.h makes no source an error, so: it imports, with the two elements in file order
 * (mirror, then detector).
 */
TEST(Reference_RmlBeamlines, BeamlineWithoutSourceImportsItsElements) {
    Beamline beamline;
    try {
        beamline = importOrThrow("NoSource.rml");
    } catch (const std::exception& e) { FAIL() << "importRml threw: " << e.what(); }
    ASSERT_EQ(beamline.objects.size(), 2u);
    EXPECT_TRUE(hasBehavior<MirrorBehavior>(beamline.objects[0])) << "Plane Mirror";
    EXPECT_TRUE(hasBehavior<DetectorBehavior>(beamline.objects[1])) << "ImagePlane";
}

/**
 *  ObjectsOutOfOrder.rml: a plane mirror, then the matrix source, then an image plane. Rml.h: sources first, elements in
 *  file order, so object ids 0, 1, 2 are source, mirror, image plane. Each object is identified by
 *  its frame as written in the file (world*, 20 digits): the mirror at (0, 0, 1000) with x = (s, 0, s),
 *  y = (-s, 0, s), z = (0, -1, 0), s = 1/sqrt(2), whose frame is rayx's; the image plane at (1000, 0, 1000) with
 *  x = (0, 0, 1), y = (0, 1, 0), z = (-1, 0, 0), turned to rayx's frame: columns (X, -Z, Y). 1e-12: rounding of the
 *  written values. The file is hand trimmed (the mirror has no reflectivity parameters, and its normal and the image
 *  plane face along the beam), so only the order and placement are checked, not tracing.
 */
TEST(Reference_RmlBeamlines, SourcesComeFirstInAHandWrittenFile) {
    const auto beamline = importOrThrow("ObjectsOutOfOrder.rml");
    ASSERT_EQ(beamline.objects.size(), 3u);
    EXPECT_TRUE(std::holds_alternative<PointSource>(beamline.objects[0]) || std::holds_alternative<ProductSource>(beamline.objects[0]));
    const double s = std::sqrt(0.5);
    ASSERT_TRUE(isSurfaceElement(beamline.objects[1]));
    ASSERT_TRUE(isSurfaceElement(beamline.objects[2]));
    EXPECT_LE(transformDiff(std::get<SurfaceElement>(beamline.objects[1]).globalTransform, frame({0, 0, 1000}, {s, 0, s}, {-s, 0, s}, {0, -1, 0})),
              1e-12)
        << "object 1 is not the plane mirror";
    EXPECT_TRUE(hasBehavior<DetectorBehavior>(beamline.objects[2])) << "object 2 is not the image plane";
    EXPECT_LE(transformDiff(std::get<SurfaceElement>(beamline.objects[2]).globalTransform, frame({1000, 0, 1000}, {0, 0, 1}, {1, 0, 0}, {0, 1, 0})),
              1e-12)
        << "object 2 is not placed as the image plane";
}

/**
 *  ImagePlaneRectangle.rml: a matrix source of 4 rays without divergence, and 1 m behind it an image plane with
 *  geometricalShape rectangle, totalWidth 50, totalHeight 200. Ray-UI's image plane frame
 *  has the beam along Z and the plane in X, Y; rayx's (screenAt) has the surface in local x, z with Ray-UI's Y as local
 *  z. So the area is RectArea{width 50 along x, height 200 along local z}, the plane screenAt((0, 0, 1000)). And the 4
 *  rays (at +-0.0325, +-0.02 mm, parallel) all land inside it, at their source positions.
 */
TEST(Reference_RmlBeamlines, ImagePlaneWithRectangularArea) {
    const auto beamline = importOrThrow("ImagePlaneRectangle.rml");
    ASSERT_EQ(beamline.objects.size(), 2u);
    const auto* plane = std::get_if<SurfaceElement>(&beamline.objects[1]);
    ASSERT_NE(plane, nullptr);
    EXPECT_TRUE(std::holds_alternative<DetectorBehavior>(plane->behavior));
    EXPECT_LE(transformDiff(plane->globalTransform, screenAt({0, 0, 1000})), 1e-12);
    const auto* area = std::get_if<RectArea>(&plane->area);
    ASSERT_NE(area, nullptr) << "the image plane's area is not a rectangle";
    EXPECT_NEAR(area->width, 50, 1e-12) << "totalWidth, along x";
    EXPECT_NEAR(area->height, 200, 1e-12) << "totalHeight, along Ray-UI's y = rayx's local z";

    const auto rays = trace(beamline, backends().front());
    const auto hits = eventsAt(rays, 1);
    EXPECT_EQ(hits.size(), 4u) << "every ray reaches the image plane";
    for (const int i : hits) {
        EXPECT_NEAR(std::abs(rays.positionX[i]), 0.0325, 1e-12);
        EXPECT_NEAR(std::abs(rays.positionZ[i]), 0.02, 1e-12);
    }
}

//////////////////////////////////////////////////////////////
// imaging
//////////////////////////////////////////////////////////////

/**
 *  Ellipsoid.rml: a point source (width, height, depth 0; gaussian divergences of sigma 1 mrad) at the origin, an
 *  ellipsoid 10 m downstream at 10 degrees with entrance arm 10000 mm, exit arm 1000 mm, design angle 10 degrees
 *  (longHalfAxisA 5500 = (10000 + 1000) / 2; shortHalfAxisB 549.12 makes the foci 2 sqrt(A^2 - B^2) = 10945 mm apart,
 *  the third side of the triangle of the two arms at 180 - 2 * 10 degrees), and the image plane 1000 mm along the
 *  reflected beam. So the source sits in one focus and the image plane's centre in the other: every ray that the
 *  ellipsoid reflects hits the image plane at its centre, whatever its divergence.
 *  Checked, on 10000 rays (numRays raised on the imported source): each ray at the image plane (object 2) is at local
 *  (0, 0, 0) within 1e-8 mm, the position tolerance of RayUiComparison.cpp, derived there from rounding along paths of
 *  1e4 mm at grazing angles (1e-16 * 1e4 * 60 = 6e-11 mm, times 100); a hit off by d on a surface whose radii are
 *  >= 300 mm tilts the normal by d / 300, 1000 mm on that is 3 d, still within it. A single ray is required to arrive;
 *  how many the Au surface absorbs is not this test's subject.
 */
TEST(Reference_RmlBeamlines, EllipsoidImagesTheSourceOntoTheImagePlaneCentre) {
    auto beamline = importOrThrow("Ellipsoid.rml");
    ASSERT_EQ(beamline.objects.size(), 3u);
    auto* source = std::get_if<PointSource>(&beamline.objects[0]);
    ASSERT_NE(source, nullptr) << "a Ray-UI point source is a PointSource";
    source->numRays = 10000;

    const auto rays = trace(beamline, backends().front());
    const auto hits = eventsAt(rays, 2);
    ASSERT_FALSE(hits.empty()) << "no ray reaches the image plane";
    double worst = 0;
    int worstRay = -1;
    for (const int i : hits) {
        const double d = maxAbsDiff(position(rays, i), {0, 0, 0});
        if (d > worst) worst = d, worstRay = i;
    }
    EXPECT_LE(worst, 1e-8) << hits.size() << " rays at the image plane; the farthest from its centre at " << rays.positionX[worstRay] << ", "
                           << rays.positionY[worstRay] << ", " << rays.positionZ[worstRay];
}
