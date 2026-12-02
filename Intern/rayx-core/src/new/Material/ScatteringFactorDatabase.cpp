#include "ScatteringFactorDatabase.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "../../Core.h"  // Error.h uses RAYX_API without declaring it, so it has to come first
#include "../Error.h"

namespace rayx::detail {

namespace {

//////////////////////////////////////////////////////////////
// element data
//////////////////////////////////////////////////////////////

/// the molar mass of an element in g/mol. throws InvalidInputError if `symbol` is not an element.
double atomicMass(std::string_view symbol) {
    static const std::map<std::string_view, double, std::less<>> atomicMasses = {
#define X(sym, z, mass) {#sym, mass},
#include "../elements.xmacro"
#undef X
    };

    const auto it = atomicMasses.find(symbol);
    if (it == atomicMasses.end()) throw InvalidInputError() << "not an element symbol: '" << symbol << "'";
    return it->second;
}

//////////////////////////////////////////////////////////////
// chemical formulas
//////////////////////////////////////////////////////////////

bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }
bool isLower(char c) { return c >= 'a' && c <= 'z'; }
bool isDigit(char c) { return c >= '0' && c <= '9'; }

/// "Al2O3" -> {{"Al", 2}, {"O", 3}}, summing an element that occurs twice. Empty if `formula` is
/// not a chemical formula: a symbol is one upper case letter and at most one lower case one, so
/// "CO" is carbon monoxide and "Co" is cobalt, and a count, when written, is a positive integer.
std::map<std::string, int, std::less<>> parseFormula(std::string_view formula) {
    auto terms = std::map<std::string, int, std::less<>>();

    for (size_t at = 0; at < formula.size();) {
        if (!isUpper(formula[at])) return {};

        auto symbolEnd = at + 1;
        if (symbolEnd < formula.size() && isLower(formula[symbolEnd])) ++symbolEnd;

        auto countEnd = symbolEnd;
        while (countEnd < formula.size() && isDigit(formula[countEnd])) ++countEnd;

        auto count = 1;
        if (countEnd > symbolEnd) {
            count = 0;
            for (auto digit = symbolEnd; digit < countEnd; ++digit) {
                count = count * 10 + (formula[digit] - '0');
                if (count > 1'000'000) return {};  // no formula unit anyone means is that large
            }
            if (count == 0) return {};
        }

        terms[std::string(formula.substr(at, symbolEnd - at))] += count;
        at = countEnd;
    }

    return terms;
}

//////////////////////////////////////////////////////////////
// synthesizing a compound from scattering factors
//////////////////////////////////////////////////////////////

/// r_e N_A (hc)^2 / (2 pi) in eV^2 cm^3/mol: n = 1 - c rho f1 / (E^2 M), k = c rho f2 / (E^2 M).
/// Exactly 415.172; 415.252 is what rayx and Ray-UI have always used, 0.02% off and kept so the new
/// code agrees with the old. rayx writes absorption as +ik, the nff readme as -i*beta.
constexpr double ScatteringFactorToIndex = 415.252;

struct Term {
    const ElementScatteringFactors* factors;
    int count;
};

/// f1 + i f2 of one element at `energy`, which must lie inside its tabulated range
std::complex<double> interpolate(const ElementScatteringFactors& factors, double energy) {
    const auto it   = std::lower_bound(factors.energies.begin(), factors.energies.end(), energy);
    const auto next = static_cast<size_t>(it - factors.energies.begin());
    if (*it == energy) return factors.scatteringFactors[next];  // a grid point of this element: exact, no interpolation

    const auto t = (energy - factors.energies[next - 1]) / (factors.energies[next] - factors.energies[next - 1]);
    return factors.scatteringFactors[next - 1] + t * (factors.scatteringFactors[next] - factors.scatteringFactors[next - 1]);
}

/// n and k of one formula unit of `terms` at `density`, over every energy all its elements cover
MaterialRefractiveIndices synthesize(std::string_view formula, const std::vector<Term>& terms, double molarMass, double density) {
    // only the range they all cover can be synthesized, there is no extrapolating one element
    auto low  = terms.front().factors->energies.front();
    auto high = terms.front().factors->energies.back();
    for (const auto& term : terms) {
        low  = std::max(low, term.factors->energies.front());
        high = std::min(high, term.factors->energies.back());
    }
    if (!(low < high))
        throw InvalidInputError() << "the elements of '" << formula << "' share no energy range: the widest one common to all of them is [" << low
                                  << ", " << high << "] eV";

    // every grid point of every element inside that range, so no absorption edge is smoothed away
    auto energies = std::vector<double>();
    for (const auto& term : terms)
        for (const auto energy : term.factors->energies)
            if (low <= energy && energy <= high) energies.push_back(energy);
    std::sort(energies.begin(), energies.end());
    energies.erase(std::unique(energies.begin(), energies.end()), energies.end());

    auto refractiveIndices = std::vector<std::complex<double>>();
    refractiveIndices.reserve(energies.size());
    for (const auto energy : energies) {
        auto f1 = 0.0;
        auto f2 = 0.0;
        for (const auto& term : terms) {
            const auto f = interpolate(*term.factors, energy);
            f1 += term.count * f.real();
            f2 += term.count * f.imag();
        }
        const auto scale = ScatteringFactorToIndex * density / (energy * energy * molarMass);
        refractiveIndices.emplace_back(1.0 - scale * f1, scale * f2);
    }

    return MaterialRefractiveIndices{.energies = std::move(energies), .refractiveIndices = std::move(refractiveIndices)};
}

}  // unnamed namespace

ScatteringFactorDatabase::ScatteringFactorDatabase(std::vector<std::string> elements, LoadFn load)
    : m_elements(std::move(elements)), m_load(std::move(load)) {
    // sorted and unique, so hasMaterial() can binary search and listElements() is reproducible
    std::sort(m_elements.begin(), m_elements.end());
    m_elements.erase(std::unique(m_elements.begin(), m_elements.end()), m_elements.end());
}

std::vector<std::string> ScatteringFactorDatabase::listElements() const {
    return m_elements;  // immutable after construction, no lock needed
}

bool ScatteringFactorDatabase::hasMaterial(std::string_view formula) const {
    const auto terms = parseFormula(formula);
    if (terms.empty()) return false;

    for (const auto& [element, count] : terms)
        if (!std::binary_search(m_elements.begin(), m_elements.end(), element, std::less<>{})) return false;
    return true;
}

const ElementScatteringFactors& ScatteringFactorDatabase::getElementScatteringFactors(std::string_view element) const {
    {
        std::lock_guard lock(m_mutex);
        if (const auto it = m_elementCache.find(element); it != m_elementCache.end()) return it->second;
    }

    // load outside the lock: it reads a file, and may call into python and wait for the GIL while
    // another thread holds it -- holding m_mutex across that is a deadlock
    auto factors = m_load(element);
    if (factors.energies.empty() || factors.energies.size() != factors.scatteringFactors.size())
        throw InvalidInputError() << "the scattering factors loaded for '" << element << "' are empty or of mismatched length";

    std::lock_guard lock(m_mutex);
    // if another thread loaded the same element in the meantime, its table is kept and ours is dropped
    return m_elementCache.try_emplace(std::string(element), std::move(factors)).first->second;
}

MaterialRefractiveIndices ScatteringFactorDatabase::getRefractiveIndices(const Material& material) const {
    if (!(material.density > 0.0) || !std::isfinite(material.density))
        throw InvalidInputError() << "the density of '" << material.formula << "' must be a finite, positive number, but is " << material.density
                                  << " g/cm^3. a density is never implied -- take one from Materials.h, or measure your own";

    const auto terms = parseFormula(material.formula);
    if (terms.empty()) throw InvalidInputError() << "'" << material.formula << "' is not a chemical formula";

    auto missing = std::string();
    for (const auto& [element, count] : terms)
        if (!std::binary_search(m_elements.begin(), m_elements.end(), element, std::less<>{}))
            missing += (missing.empty() ? "" : ", ") + element;
    if (!missing.empty()) {
        auto error = InvalidInputError();
        error << "this scattering factor database cannot make '" << material.formula << "': it has no " << missing;
        // an all upper case name parses as a run of one-letter elements, so say what went wrong:
        // "AU" is A and U, and "ZERODUR" is Z, E, R, O, D, U and R
        if (std::none_of(material.formula.begin(), material.formula.end(), isLower))
            error << ". element symbols are spelled as in the periodic table, so \"Au\", not \"AU\"";
        throw error;
    }

    auto elements  = std::vector<Term>();
    auto molarMass = 0.0;
    elements.reserve(terms.size());
    for (const auto& [element, count] : terms) {
        elements.push_back(Term{.factors = &getElementScatteringFactors(element), .count = count});
        molarMass += count * atomicMass(element);
    }

    return synthesize(material.formula, elements, molarMass, material.density);
}

}  // namespace rayx::detail
