/**
 *  @file
 *  @brief What importRml does with files it cannot use, as Rml.h documents it: InvalidInputError for a file that
 *  cannot be read or is not a RAY-UI beamline; anything inside a beamline that rayx does not support is skipped.
 */

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "reference/RayUi.h"
#include "support/Beamline.h"

using namespace rayx;
using namespace rayx::test;
using namespace rayx::test::reference;

namespace {

/// writes `content` to a fresh file in googletest's temporary directory
std::filesystem::path writeTemporary(const std::string& name, const std::string& content) {
    const auto path = std::filesystem::path(testing::TempDir()) / ("rayx-reference-" + name);
    std::ofstream(path) << content;
    return path;
}

std::string readFile(const std::filesystem::path& path) {
    std::ifstream in(path);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

}  // namespace

TEST(Reference_RmlErrors, MissingFileIsInvalidInput) { EXPECT_THROW(importRml(input("DoesNotExist.rml")), InvalidInputError); }

TEST(Reference_RmlErrors, DirectoryIsInvalidInput) { EXPECT_THROW(importRml(INPUT_DIR), InvalidInputError); }

/// a Ray-UI export and an energy table: text, but not xml
TEST(Reference_RmlErrors, NonXmlFileIsInvalidInput) {
    EXPECT_THROW(importRml(input("PlaneMirror.csv")), InvalidInputError);
    EXPECT_THROW(importRml(input("loadDatFile.DAT")), InvalidInputError);
}

TEST(Reference_RmlErrors, EmptyFileIsInvalidInput) { EXPECT_THROW(importRml(writeTemporary("empty.rml", "")), InvalidInputError); }

/// well formed xml, but no <lab><beamline>: not a RAY-UI beamline
TEST(Reference_RmlErrors, XmlThatIsNoBeamlineIsInvalidInput) {
    EXPECT_THROW(importRml(writeTemporary("html.rml", "<?xml version=\"1.0\"?>\n<html><body>no beamline</body></html>\n")), InvalidInputError);
}

/// a beamline file cut off in the middle of an object
TEST(Reference_RmlErrors, TruncatedXmlIsInvalidInput) {
    const auto text = readFile(input("PlaneMirror.rml"));
    EXPECT_THROW(importRml(writeTemporary("truncated.rml", text.substr(0, text.size() / 2))), InvalidInputError);
}

/**
 *  An object of a type rayx does not know, between the source and the image plane of ImagePlane.rml, is skipped: the
 *  import succeeds with the source and the image plane, and the image plane is where it was without the object.
 *  "Transmission Zone Plate" is assumed not to be supported; it is not among the types of any file in the input
 *  directory, and the model has no transmissive diffractive element.
 */
TEST(Reference_RmlErrors, UnsupportedObjectIsSkipped) {
    auto text        = readFile(input("ImagePlane.rml"));
    const auto plane = text.find("<object name=\"ImagePlane\"");
    ASSERT_NE(plane, std::string::npos);
    text.insert(plane, R"(<object name="Gadget" type="Transmission Zone Plate">
    <param id="distancePreceding" enabled="T">500</param>
    <param id="worldPosition" enabled="F"><x>0</x><y>0</y><z>500</z></param>
    <param id="worldXdirection" enabled="F"><x>1</x><y>0</y><z>0</z></param>
    <param id="worldYdirection" enabled="F"><x>0</x><y>1</y><z>0</z></param>
    <param id="worldZdirection" enabled="F"><x>0</x><y>0</y><z>1</z></param>
  </object>
  )");

    Beamline beamline;
    try {
        beamline = importRml(writeTemporary("unsupported.rml", text));
    } catch (const std::exception& e) {
        FAIL() << "an unsupported object must be skipped, but the import threw: " << e.what();
    }
    ASSERT_EQ(beamline.objects.size(), 2u);
    EXPECT_TRUE(isSource(beamline.objects[0]));
    const auto* imagePlane = std::get_if<SurfaceElement>(&beamline.objects[1]);
    ASSERT_NE(imagePlane, nullptr);
    EXPECT_TRUE(std::holds_alternative<DetectorBehavior>(imagePlane->behavior));
    const auto expected = screenAt({0, 0, 1000});
    for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 3; ++row) EXPECT_NEAR(imagePlane->globalTransform[col][row], expected[col][row], 1e-9) << "column " << col << " row " << row;
}
