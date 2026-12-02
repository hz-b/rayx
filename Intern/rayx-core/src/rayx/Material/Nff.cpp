#include "rayx/Material/Nff.h"

#include <algorithm>
#include <cctype>
#include <complex>
#include <cstddef>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include "rayx/Io/Locate.h"
#include "rayx/Io/Error.h"
#include "rayx/Io/Logging.h"
#include "rayx/Material/ScatteringFactorDatabase.h"

namespace rayx::detail {

namespace {

/// f1 reads -9999 where the table has no value, which is everything below 29 eV. see readme.txt
constexpr double NffNoValue = -9000.0;

std::filesystem::path nffDirectory() { return ResourceHandler::getInstance().getResourcePath(std::filesystem::path("Data") / "nff_new"); }

std::string toLower(std::string_view text) {
    auto lower = std::string(text);
    std::transform(lower.begin(), lower.end(), lower.begin(), [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return lower;
}

/// "au" -> "Au": file names are lower case, element symbols are not.
std::string toElementSymbol(std::string_view fileStem) {
    auto symbol = toLower(fileStem);
    if (!symbol.empty()) symbol.front() = static_cast<char>(std::toupper(static_cast<unsigned char>(symbol.front())));
    return symbol;
}

/// the elements the database has a file for, taken from the file names
std::vector<std::string> listNffElements() {
    const auto directory = nffDirectory();

    auto error     = std::error_code();
    const auto dir = std::filesystem::directory_iterator(directory, error);
    if (error) throw InvalidInputError() << "cannot read the nff database at '" << directory.string() << "': " << error.message();

    auto elements = std::vector<std::string>();
    for (const auto& file : dir) {
        if (file.path().extension() != ".nff") continue;  // the directory also holds a readme
        elements.push_back(toElementSymbol(file.path().stem().string()));
    }

    if (elements.empty()) throw InvalidInputError() << "the nff database at '" << directory.string() << "' holds no .nff file";
    return elements;
}

/**
 *  reads the three columns of one `<element>.nff` file. no density and no conversion here: turning
 *  f1/f2 into a refractive index is ScatteringFactorDatabase's job, and it needs a density to do it.
 */
ElementScatteringFactors loadNffTable(std::string_view elementSymbol) {
    const auto path = nffDirectory() / (toLower(elementSymbol) + ".nff");
    auto file       = std::ifstream(path);
    if (!file) throw InvalidInputError() << "cannot open the nff table of '" << elementSymbol << "' at '" << path.string() << "'";

    auto line = std::string();
    if (!std::getline(file, line)) throw InvalidInputError() << "the nff table '" << path.string() << "' is empty";  // the column header

    auto table      = ElementScatteringFactors();
    auto row        = std::istringstream();
    auto noValue    = size_t{0};
    auto outOfOrder = size_t{0};

    for (size_t lineNumber = 2; std::getline(file, line); ++lineNumber) {
        if (line.find_first_not_of(" \t\r\n") == std::string::npos) continue;  // the files are CRLF, and may end on a blank line

        double energy = 0, f1 = 0, f2 = 0;
        row.clear();
        row.str(line);
        if (!(row >> energy >> f1 >> f2))
            throw InvalidInputError() << "the nff table '" << path.string() << "' is malformed at line " << lineNumber
                                      << ": expected 'energy f1 f2', got '" << line << "'";

        if (f1 < NffNoValue) {
            ++noValue;
            continue;
        }
        // er, mg and pt repeat an energy at an absorption edge, and er steps back once. a trace
        // binary searches these, so a zero-width interval would interpolate to NaN.
        if (!table.energies.empty() && energy <= table.energies.back()) {
            ++outOfOrder;
            continue;
        }

        table.energies.push_back(energy);
        table.scatteringFactors.emplace_back(f1, f2);
    }

    if (table.energies.empty()) throw InvalidInputError() << "the nff table '" << path.string() << "' holds no usable row";

    if (outOfOrder > 0)
        RAYX_WARN << "dropped " << outOfOrder << " row(s) of the nff table of '" << elementSymbol
                  << "' whose energy did not increase; the file has duplicate energies";
    RAYX_VERB << "read " << table.energies.size() << " scattering factors of '" << elementSymbol << "' from " << path.filename().string()
              << ", covering " << table.energies.front() << " - " << table.energies.back() << " eV (" << noValue
              << " row(s) without an f1 value skipped)";

    return table;
}

}  // unnamed namespace

std::shared_ptr<ScatteringFactorDatabase> getBuiltinScatteringFactorDatabase() {
    // a function local static is initialized exactly once, by whichever thread gets here first, and
    // not at all if the construction throws -- so a later call tries again
    static const auto database = std::make_shared<ScatteringFactorDatabase>(listNffElements(), &loadNffTable);
    return database;
}

}  // namespace rayx::detail
