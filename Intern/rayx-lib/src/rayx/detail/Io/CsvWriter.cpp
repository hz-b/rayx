#include "rayx/detail/Io/CsvWriter.h"

#include <algorithm>
#include <bit>
#include <cctype>
#include <charconv>
#include <complex>
#include <format>
#include <fstream>
#include <queue>
#include <sstream>
#include <string>
#include <type_traits>
#include <vector>

#include "rayx/detail/Io/Error.h"

namespace rayx {

namespace fs = std::filesystem;

namespace {

constexpr int PADDING = 0;  // extra spaces on the left side in each cell for better readability

// see https://stackoverflow.com/questions/1701055/what-is-the-maximum-length-in-chars-needed-to-represent-any-double-value
// constexpr int MAX_CELL_SIZE_FLOAT  = 16 + PADDING;
constexpr int MAX_CELL_SIZE_DOUBLE = 24 + PADDING;
constexpr int MAX_CELL_SIZE_INT    = 11 + PADDING;
constexpr int MAX_CELL_SIZE_UINT64 = 20 + PADDING;
constexpr char DELIMITER           = ',';

int countSetBits(const RayAttrMask mask) { return std::popcount(static_cast<std::underlying_type_t<RayAttrMask>>(mask)); }

std::string trimWhitespaces(std::string s) {
    s.erase(s.begin(), std::find_if(s.begin(), s.end(), [](unsigned char ch) { return !std::isspace(ch); }));
    s.erase(std::find_if(s.rbegin(), s.rend(), [](unsigned char ch) { return !std::isspace(ch); }).base(), s.end());
    return s;
}

std::string formatAsString(const double v) {
    // std::format gives us the exact number of digits, that correctly represent the double.
    return std::format("{}", v);
}

std::string formatAsString(const int v) { return std::to_string(v); }

std::string formatAsString(const EventType v) {
    auto ss = std::ostringstream();
    ss << v;
    return ss.str();
}

std::string formatAsString(const RngCtr v) { return std::to_string(v); }

template <typename T>
int calcCellSize(const std::string header);

template <>
int calcCellSize<double>(const std::string header) {
    return std::max(MAX_CELL_SIZE_DOUBLE, static_cast<int>(header.size()) + PADDING);
}

template <>
int calcCellSize<int>(const std::string header) {
    return std::max(MAX_CELL_SIZE_INT, static_cast<int>(header.size()) + PADDING);
}

template <>
int calcCellSize<EventType>(const std::string header) {
    int maxSize = 0;
#define X(name, value) maxSize = std::max(maxSize, static_cast<int>(std::string_view(#name).size()));
    RAYX_EVENT_TYPES(X)
#undef X
    return std::max(maxSize, static_cast<int>(header.size()) + PADDING);
}

template <>
int calcCellSize<RngCtr>(const std::string header) {
    return std::max(MAX_CELL_SIZE_UINT64, static_cast<int>(header.size()) + PADDING);
}

std::vector<int> calcCellSizes(const RayAttrMask attr) {
    std::vector<int> cellSizes;

    auto addCellSize = [&]<typename T>(const std::string& name, const RayAttrMask flag) {
        if constexpr (std::is_same_v<T, std::complex<double>>) {
            if (containsAnyOf(attr, flag)) cellSizes.push_back(calcCellSize<typename T::value_type>(name));
        } else {
            if (containsAnyOf(attr, flag)) cellSizes.push_back(calcCellSize<T>(name));
        }
    };

#define X(snake, upper_snake, camel, pascal, type) addCellSize.operator()<type>(#snake, RayAttrMask::pascal);
    RAYX_RAY_ATTRS(X)
#undef X

    return cellSizes;
}

std::string formatAsCell(std::string s, const int size) {
    if (size < static_cast<int>(s.size()))
        throw InternalError() << "cell: string \"" << s << "\" needs to be shortened! maximum size: " << size << ", actual size: " << s.size();
    s.insert(0, size - s.size(), ' ');
    return s;
}

template <typename T>
std::string formatAsCell(const T v, const int size) {
    return formatAsCell(formatAsString(v), size);
}

void writeCsvHeader(std::ostream& os, const RayAttrMask attr, const std::vector<int>& cellSizes) {
    const auto numAttr = countSetBits(attr);
    int attrCount      = 0;

    auto writeCell = [&]<typename T>(const std::string& name, const RayAttrMask flag) {
        if constexpr (std::is_same_v<T, std::complex<double>>) {
            if (containsAnyOf(attr, flag)) {
                const auto cellSize = cellSizes.at(attrCount);
                os << formatAsCell(name + " (real)", cellSize) << DELIMITER;
                os << formatAsCell(name + " (imag)", cellSize);
                if (++attrCount < numAttr) os << DELIMITER;
            }
        } else {
            if (containsAnyOf(attr, flag)) {
                os << formatAsCell(name, cellSizes.at(attrCount));
                if (++attrCount < numAttr) os << DELIMITER;
            }
        }
    };

#define X(snake, upper_snake, camel, pascal, type) writeCell.operator()<type>(#snake, RayAttrMask::pascal);
    RAYX_RAY_ATTRS(X)
#undef X
}

void writeCsvBodyLine(std::ostream& os, const int i, const RayAttrMask attr, const Rays& rays, const std::vector<int>& cellSizes) {
    const auto numAttr = countSetBits(attr);
    auto attrCount     = 0;

    auto writeCell = [&]<typename T>(const std::vector<T>& src, const RayAttrMask flag) {
        if constexpr (std::is_same_v<T, std::complex<double>>) {
            if (containsAnyOf(attr, flag)) {
                os << formatAsCell(src[i].real(), cellSizes.at(attrCount)) << DELIMITER;
                os << formatAsCell(src[i].imag(), cellSizes.at(attrCount));
                if (++attrCount < numAttr) os << DELIMITER;
            }
        } else {
            if (containsAnyOf(attr, flag)) {
                os << formatAsCell(src[i], cellSizes.at(attrCount));
                if (++attrCount < numAttr) os << DELIMITER;
            }
        }
    };

#define X(snake, upper_snake, camel, pascal, type) writeCell(rays.camel, RayAttrMask::pascal);
    RAYX_RAY_ATTRS(X)
#undef X
}

/// where a cell came from, for error messages
struct CellLocation {
    const fs::path& filepath;
    int line;
    std::string_view column;
};

[[noreturn]] void throwBadCell(const CellLocation& at, const std::string& cell, const std::string_view expected) {
    throw InvalidInputError() << "csv " << at.filepath << ", line " << at.line << ", column '" << at.column << "': expected " << expected << ", got '"
                              << cell << "'";
}

/// parses the whole of `cell` (surrounding whitespace aside) with std::from_chars, which ignores the locale
template <typename T>
T parseNumber(const std::string& cell, const CellLocation& at, const std::string_view expected) {
    const auto trimmed = trimWhitespaces(cell);
    T value{};
    const auto [ptr, ec] = std::from_chars(trimmed.data(), trimmed.data() + trimmed.size(), value);
    if (ec != std::errc() || ptr != trimmed.data() + trimmed.size() || trimmed.empty()) throwBadCell(at, cell, expected);
    return value;
}

template <typename T>
T readCell(const std::string& cell, const CellLocation& at);

template <>
double readCell<double>(const std::string& cell, const CellLocation& at) {
    return parseNumber<double>(cell, at, "a floating point number");
}

template <>
int readCell<int>(const std::string& cell, const CellLocation& at) {
    return parseNumber<int>(cell, at, "a 32 bit integer");
}

template <>
EventType readCell<EventType>(const std::string& cell, const CellLocation& at) {
    const auto trimmed = trimWhitespaces(cell);
#define X(name, value) \
    if (trimmed == #name) return EventType::name;
    RAYX_EVENT_TYPES(X)
#undef X
    throwBadCell(at, cell, "an event type name");
}

template <>
RngCtr readCell<RngCtr>(const std::string& cell, const CellLocation& at) {
    return parseNumber<RngCtr>(cell, at, "an unsigned 64 bit integer");
}

std::vector<RayAttrMask> readCsvHeader(const std::string& line) {
    std::queue<std::string> attrStrings;
    {
        auto ss = std::istringstream(line);
        std::string item;
        while (std::getline(ss, item, DELIMITER)) attrStrings.push(trimWhitespaces(item));
    }

    auto attrs = std::vector<RayAttrMask>();

    auto consumeItem = [&](const std::string& name, const RayAttrMask flag) {
        if (attrStrings.front() == name) {
            attrs.push_back(flag);
            attrStrings.pop();
            return true;
        } else if (attrStrings.front() == name + " (real)") {
            attrs.push_back(flag);
            attrStrings.pop();
            if (attrStrings.empty() || attrStrings.front() != name + " (imag)")
                throw InvalidInputError() << "csv header: expected imaginary part of complex number after real part";
            attrStrings.pop();
            return true;
        }

        return false;
    };

    while (!attrStrings.empty()) {
#define X(snake, upper_snake, camel, pascal, type) \
    if (consumeItem(#snake, RayAttrMask::pascal)) continue;
        RAYX_RAY_ATTRS(X)
#undef X

        throw InvalidInputError() << "unknown csv header: '" << attrStrings.front() << "'";
    }

    return attrs;
}

/// the column names, one per cell: a complex attribute takes two cells
std::vector<std::string> cellNames(const std::vector<RayAttrMask>& attrs) {
    auto names = std::vector<std::string>();
    for (const auto attr : attrs) {
#define X(snake, upper_snake, camel, pascal, type)                  \
    if (attr == RayAttrMask::pascal) {                              \
        if constexpr (std::is_same_v<type, std::complex<double>>) { \
            names.push_back(#snake " (real)");                      \
            names.push_back(#snake " (imag)");                      \
        } else {                                                    \
            names.push_back(#snake);                                \
        }                                                           \
    }
        RAYX_RAY_ATTRS(X)
#undef X
    }
    return names;
}

void readCsvBodyLine(Rays& rays, const std::vector<RayAttrMask>& attrs, const std::vector<std::string>& names, const std::string& line,
                     const fs::path& filepath, const int lineNumber) {
    auto cells = std::vector<std::string>();
    {
        auto ss = std::istringstream(line);
        std::string item;
        while (std::getline(ss, item, DELIMITER)) cells.push_back(item);
    }
    if (cells.size() != names.size())
        throw InvalidInputError() << "csv " << filepath << ", line " << lineNumber << ": expected " << names.size() << " cells as in the header, got "
                                  << cells.size();

    size_t i  = 0;
    auto next = [&]<typename T>() {
        const auto& cell = cells[i];
        const auto at    = CellLocation{filepath, lineNumber, names[i]};
        ++i;
        return readCell<T>(cell, at);
    };
    auto consumeCell = [&]<typename T>(std::vector<T>& dst) {
        if constexpr (std::is_same_v<T, std::complex<double>>) {
            const auto real = next.template operator()<typename T::value_type>();
            const auto imag = next.template operator()<typename T::value_type>();
            dst.emplace_back(real, imag);
        } else {
            dst.push_back(next.template operator()<T>());
        }
    };

    for (const auto attr : attrs) {
        switch (attr) {
#define X(snake, upper_snake, camel, pascal, type) \
    case RayAttrMask::pascal:                      \
        consumeCell(rays.camel);                   \
        break;
            RAYX_RAY_ATTRS(X)
#undef X
            default:
                throw InternalError() << "unknown attribute: '" << attr << "'";
        }
    }
}

}  // namespace

void writeCsv(const fs::path& filepath, const Rays& rays) {
    if (!rays.isValid()) throw InvalidInputError() << "cannot write csv " << filepath << ": the attributes of the rays have different lengths";

    const auto attr      = rays.attrMask();
    const auto cellSizes = calcCellSizes(attr);

    auto file = std::ofstream(filepath);
    if (!file) throw InvalidInputError() << "cannot open " << filepath << " for writing";

    writeCsvHeader(file, attr, cellSizes);
    file << '\n';

    const auto size = rays.size();
    for (int i = 0; i < size; i++) {
        writeCsvBodyLine(file, i, attr, rays, cellSizes);
        file << '\n';
    }
}

Rays readCsv(const fs::path& filepath) {
    auto file = std::ifstream(filepath);
    if (!file) throw InvalidInputError() << "cannot open " << filepath << " for reading";

    std::string line;
    std::getline(file, line);
    const auto attrs = readCsvHeader(line);
    const auto names = cellNames(attrs);

    Rays rays;
    int lineNumber = 1;
    while (std::getline(file, line)) {
        ++lineNumber;
        if (trimWhitespaces(line).empty()) continue;  // blank lines, e.g. at the end of the file
        readCsvBodyLine(rays, attrs, names, line, filepath, lineNumber);
    }

    if (!rays.isValid()) throw InvalidInputError() << "csv " << filepath << ": one or more attributes have a different number of items";
    return rays;
}

}  // namespace rayx
