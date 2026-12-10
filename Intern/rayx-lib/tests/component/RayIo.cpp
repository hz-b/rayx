#include <gtest/gtest.h>

#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "rayx/detail/Io/CsvWriter.h"
#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Io/H5Writer.h"
#include "rayx/detail/Rays.h"

namespace fs = std::filesystem;
using rayx::RayAttrMask;
using rayx::Rays;

namespace {

/** a fresh directory under the system temp directory, removed with everything in it when the test ends */
class TempDir {
  public:
    TempDir() {
        std::random_device rd;
        m_path = fs::temp_directory_path() / ("rayx-component-io-" + std::to_string(rd()) + std::to_string(rd()));
        fs::create_directories(m_path);
    }
    ~TempDir() {
        std::error_code ec;
        fs::remove_all(m_path, ec);
    }
    fs::path operator/(const std::string& name) const { return m_path / name; }

  private:
    fs::path m_path;
};

/**
 *  doubles that a short decimal form would not reproduce: they need all 17 significant digits (0.1 + 0.2, 1/3,
 *  pi), and the extremes of the type (the largest, the smallest normal and a subnormal), a negative zero.
 */
const std::vector<double> HARD_DOUBLES = {
    0.1 + 0.2,
    1.0 / 3.0,
    -2.0 / 3.0,
    3.141592653589793,
    1e-300,
    -1.7976931348623157e308,
    std::numeric_limits<double>::min(),
    std::numeric_limits<double>::denorm_min(),
    -0.0,
    0.0,
    123456789.12345678,
    6.02214076e23,
};

double hard(const int i, const int salt) { return HARD_DOUBLES[(i * 7 + salt) % HARD_DOUBLES.size()] * ((i + salt) % 2 ? 1 : -1); }

/** every attribute filled, values chosen to stress the text form */
Rays makeAllAttributes(const int n) {
    Rays r;
    for (int i = 0; i < n; ++i) {
        r.pathId.push_back(i % 3 == 0 ? std::numeric_limits<int32_t>::max() : -i);
        r.pathEventId.push_back(i);
        r.positionX.push_back(hard(i, 0));
        r.positionY.push_back(hard(i, 1));
        r.positionZ.push_back(hard(i, 2));
        r.directionX.push_back(hard(i, 3));
        r.directionY.push_back(hard(i, 4));
        r.directionZ.push_back(hard(i, 5));
        r.electricFieldX.push_back({hard(i, 6), hard(i, 7)});
        r.electricFieldY.push_back({hard(i, 8), -hard(i, 9)});
        r.electricFieldZ.push_back({hard(i, 10), hard(i, 11)});
        r.opticalPathLength.push_back(hard(i, 12));
        r.energy.push_back(100.0 + 0.1 * i);
        r.order.push_back(i % 2 ? std::numeric_limits<int32_t>::min() : i - 5);
        r.objectId.push_back(i % 4 - 1);
        r.sourceId.push_back(i % 2);
        r.eventType.push_back(static_cast<rayx::EventType>(i % 7));  // every event type, 0 .. 6
        r.rngCtr.push_back(i == 0 ? std::numeric_limits<uint64_t>::max() : static_cast<uint64_t>(i) * 0x9E3779B97F4A7C15ull);
    }
    return r;
}

/** bitwise, so that -0.0 and 0.0 are told apart */
bool same(const double a, const double b) { return std::memcmp(&a, &b, sizeof a) == 0; }
bool same(const std::complex<double> a, const std::complex<double> b) { return same(a.real(), b.real()) && same(a.imag(), b.imag()); }
template <typename T>
bool same(const T a, const T b) {
    return a == b;
}

/** every attribute column of `got` equals that of `want`, element by element and bit for bit */
void expectSameRays(const Rays& got, const Rays& want) {
    EXPECT_EQ(got.attrMask(), want.attrMask());
    ASSERT_EQ(got.size(), want.size());
#define X(snake, upper_snake, camel, pascal, type)                                                                                     \
    ASSERT_EQ(got.camel.size(), want.camel.size()) << #snake;                                                                          \
    for (size_t i = 0; i < want.camel.size(); ++i) {                                                                                   \
        if (!same(got.camel[i], want.camel[i])) {                                                                                      \
            ADD_FAILURE() << #snake << "[" << i << "]: wrote " << std::setprecision(17) << want.camel[i] << ", read " << got.camel[i]; \
            break;                                                                                                                     \
        }                                                                                                                              \
    }
    RAYX_RAY_ATTRS(X)
#undef X
}

void writeText(const fs::path& p, const std::string& text) {
    std::ofstream f(p);
    f << text;
}

}  // namespace

// ---- csv ----

/** A round trip through csv is the identity: every attribute, bit for bit, including 17 digit doubles and -0. */
TEST(Component_RayIoCsv, RoundTripAllAttributes) {
    TempDir dir;
    const auto rays = makeAllAttributes(40);
    ASSERT_EQ(rays.attrMask(), RayAttrMask::All);
    rayx::writeCsv(dir / "all.csv", rays);
    expectSameRays(rayx::readCsv(dir / "all.csv"), rays);
}

/** Only the attributes that hold data are written (CsvWriter.h), and only those come back. */
TEST(Component_RayIoCsv, RoundTripSubsetOfAttributes) {
    TempDir dir;
    const auto all = makeAllAttributes(25);
    Rays rays;
    rays.positionX      = all.positionX;
    rays.energy         = all.energy;
    rays.electricFieldY = all.electricFieldY;
    rays.eventType      = all.eventType;
    rays.rngCtr         = all.rngCtr;
    rayx::writeCsv(dir / "subset.csv", rays);
    const auto back = rayx::readCsv(dir / "subset.csv");
    EXPECT_EQ(back.attrMask(),
              RayAttrMask::PositionX | RayAttrMask::Energy | RayAttrMask::ElectricFieldY | RayAttrMask::EventType | RayAttrMask::RngCtr);
    expectSameRays(back, rays);
}

/** Rays without data write a file that reads back as rays without data. */
TEST(Component_RayIoCsv, RoundTripEmpty) {
    TempDir dir;
    rayx::writeCsv(dir / "empty.csv", Rays{});
    const auto back = rayx::readCsv(dir / "empty.csv");
    EXPECT_EQ(back.size(), 0);
    EXPECT_EQ(back.attrMask(), RayAttrMask::Empty);
}

/**
 *  Files that are not what writeCsv writes are input errors. Assumption: they are reported as rayx::InvalidInputError,
 *  which Error.h documents as the type for "the beamline, file or parameter handed to rayx is not usable", and which
 *  is the only type it lists for a caller's fault.
 */
TEST(Component_RayIoCsv, MalformedFileThrows) {
    TempDir dir;
    // a valid file to corrupt: written by rayx itself, so the header is right
    Rays rays;
    rays.positionX = {1.0, 2.0};
    rays.energy    = {100.0, 200.0};
    rayx::writeCsv(dir / "valid.csv", rays);
    std::ifstream in(dir / "valid.csv");
    std::string header;
    std::getline(in, header);

    struct Bad {
        const char* name;
        std::string text;
    };
    const std::vector<Bad> bad = {
        {"unknown column", "not_an_attribute\n1\n"}, {"too few fields", header + "\n1.0\n"},          {"too many fields", header + "\n1.0,100.0,7\n"},
        {"not a number", header + "\nabc,100.0\n"},  {"number with junk", header + "\n1.0x,100.0\n"},
    };
    for (const auto& b : bad) {
        const auto p = dir / "bad.csv";
        writeText(p, b.text);
        EXPECT_THROW(rayx::readCsv(p), rayx::InvalidInputError) << b.name;
    }
    EXPECT_THROW(rayx::readCsv(dir / "does-not-exist.csv"), rayx::InvalidInputError) << "missing file";
}

// ---- hdf5 ----

#ifdef RAYX_H5_ENABLED

/** A round trip through hdf5 is the identity for every attribute, and the object names come back too. */
TEST(Component_RayIoH5, RoundTripAllAttributes) {
    TempDir dir;
    const auto rays                      = makeAllAttributes(40);
    const std::vector<std::string> names = {"source", "mirror", "screen"};
    rayx::writeH5(dir / "all.h5", names, rays);
    Rays back;
    EXPECT_EQ(rayx::readH5Rays(dir / "all.h5", back), RayAttrMask::All);
    expectSameRays(back, rays);
    EXPECT_EQ(rayx::readH5ObjectNames(dir / "all.h5"), names);
}

/** Writing a subset writes only that subset, and reading reports exactly what the file held (H5Writer.h). */
TEST(Component_RayIoH5, RoundTripSubsetOfAttributes) {
    TempDir dir;
    const auto all  = makeAllAttributes(25);
    const auto mask = RayAttrMask::Position | RayAttrMask::ElectricFieldX | RayAttrMask::EventType;
    rayx::writeH5(dir / "subset.h5", {"source"}, all, mask);
    Rays back;
    EXPECT_EQ(rayx::readH5Rays(dir / "subset.h5", back), mask);
    Rays want;
    want.positionX      = all.positionX;
    want.positionY      = all.positionY;
    want.positionZ      = all.positionZ;
    want.electricFieldX = all.electricFieldX;
    want.eventType      = all.eventType;
    expectSameRays(back, want);
}

/** A file that is not hdf5 cannot be read. */
TEST(Component_RayIoH5, MalformedFileThrows) {
    TempDir dir;
    writeText(dir / "bad.h5", "this is not an hdf5 file\n");
    Rays back;
    EXPECT_THROW(rayx::readH5Rays(dir / "bad.h5", back), rayx::Error);
}

#endif
