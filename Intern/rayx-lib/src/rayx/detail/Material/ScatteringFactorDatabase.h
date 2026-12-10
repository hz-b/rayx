#pragma once

#include <complex>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include "rayx/detail/Material/Material.h"

namespace rayx::detail {

/// n and k of one material over energy, sorted by energy ascending
struct MaterialRefractiveIndices {
    std::vector<double> energies;                         ///< eV, increases strictly
    std::vector<std::complex<double>> refractiveIndices;  ///< n + ik, same size as energies
};

/// f1 and f2 of one element over energy, the raw content of an nff file.
struct ElementScatteringFactors {
    std::vector<double> energies;                         ///< eV, must increase strictly
    std::vector<std::complex<double>> scatteringFactors;  ///< f1 + i f2, same size as energies
};

/**
 *  f1 and f2 per *element*. Not a lookup table: scattering factors are per atom, so any compound
 *  over the elements it holds can be synthesized from it, at any density.
 *
 *      n = 1 - c rho sum(count_i f1_i) / (E^2 M),   M = sum(count_i A_i)
 *
 *  That is why the density is required, and why it is not a detail: 1-n is linear in it. "Au" at
 *  19.32 and "Au" at 18.30 are two different materials here, and come out as two different tables.
 *
 *  So listElements() is short and finite while hasMaterial() says yes to far more: "Al2O3", "B4C"
 *  and "C22H10N2O5" all come out of the elements, each at the density you give. A compound is
 *  sampled on the union of its elements' energy grids, over the range they share.
 *
 *  Only the element tables are cached, because that is where the file reads are. Synthesis is
 *  cheap, is not cached, and getRefractiveIndices() therefore hands back a fresh table by value.
 *
 *  thread-safe. the load function passed in must be thread-safe itself.
 */
class ScatteringFactorDatabase {
  public:
    /// loads one element's table. called at most once per element, only for a listed one. may throw.
    using LoadFn = std::function<ElementScatteringFactors(std::string_view element)>;

    /// `elements` are the element symbols `load` serves, e.g. {"Al", "O"}. sorted and deduped.
    ScatteringFactorDatabase(std::vector<std::string> elements, LoadFn load);

    // not movable because of the mutex. shared via std::shared_ptr anyway, see Nff.h.
    ScatteringFactorDatabase(const ScatteringFactorDatabase&)            = delete;
    ScatteringFactorDatabase(ScatteringFactorDatabase&&)                 = delete;
    ScatteringFactorDatabase& operator=(const ScatteringFactorDatabase&) = delete;
    ScatteringFactorDatabase& operator=(ScatteringFactorDatabase&&)      = delete;

    /// the elements this database holds, sorted. it serves every formula built from these
    std::vector<std::string> listElements() const;

    /**
     *  whether `formula` parses and every element in it is in this database. false for "Al2O3" if
     *  it has no oxygen, and false for anything that is not a chemical formula
     */
    bool hasMaterial(std::string_view formula) const;

    /**
     *  throws InvalidInputError if the formula does not parse, an element is missing, the density is
     *  not positive, or the elements share no energy range.
     */
    MaterialRefractiveIndices getRefractiveIndices(const Material& material) const;

  private:
    /**
     *  `element`'s table, loaded on first use. the returned reference stays valid as long as this
     *  database does. the caller must hold no lock.
     */
    const ElementScatteringFactors& getElementScatteringFactors(std::string_view element) const;

    std::vector<std::string> m_elements;  // sorted and unique, immutable after construction, so read without the lock
    LoadFn m_load;

    // node based, so the reference getElementScatteringFactors() hands out stays valid
    mutable std::map<std::string, ElementScatteringFactors, std::less<>> m_elementCache;
    mutable std::mutex m_mutex;
};

}  // namespace rayx::detail
