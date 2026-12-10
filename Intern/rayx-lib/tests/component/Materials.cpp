#include "rayx/detail/Material/Materials.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <string>
#include <vector>

#include "rayx/detail/Io/Error.h"
#include "rayx/detail/Material/Nff.h"
#include "rayx/detail/Material/ScatteringFactorDatabase.h"

using rayx::Material;
using rayx::detail::getBuiltinScatteringFactorDatabase;
using rayx::detail::MaterialRefractiveIndices;

namespace {

constexpr double EPS = std::numeric_limits<double>::epsilon();

/**
 *  linear interpolation of a table at `energy`. the closed forms below vary slowly with energy away from the edges,
 *  so how the table is interpolated does not matter at the 1 % level the comparison asks for.
 */
std::complex<double> interpolate(const MaterialRefractiveIndices& t, const double energy) {
    const auto& e = t.energies;
    if (energy <= e.front()) return t.refractiveIndices.front();
    if (energy >= e.back()) return t.refractiveIndices.back();
    size_t i = 1;
    while (e[i] < energy) ++i;
    const double w = (energy - e[i - 1]) / (e[i] - e[i - 1]);
    return (1 - w) * t.refractiveIndices[i - 1] + w * t.refractiveIndices[i];
}

void expectStrictlyIncreasing(const MaterialRefractiveIndices& t, const std::string& what) {
    ASSERT_EQ(t.energies.size(), t.refractiveIndices.size()) << what;
    ASSERT_GE(t.energies.size(), 2u) << what;
    for (size_t i = 1; i < t.energies.size(); ++i) ASSERT_LT(t.energies[i - 1], t.energies[i]) << what << " at index " << i;
}

}  // namespace

// ---- closed forms far above the edges ----

struct HighEnergyCase {
    const char* name;
    Material material;
    double oneMinusN;  ///< 1 - n at 30000 eV
    double k;          ///< imaginary part at 30000 eV, 0 if not checked
};

class Component_MaterialHighEnergy : public testing::TestWithParam<HighEnergyCase> {};

/**
 *  At 30 keV, far above every absorption edge of these elements, delta = 1 - n follows from the Thomson scattering
 *  closed form delta = r_e lambda^2 / (2 pi) * N_A * rho / M * sum(f1) with f1 close to Z (minus a small relativistic
 *  correction). The expected values are that closed form evaluated independently of rayx (Henke/CXRO); agreement
 *  within 1 % is the accuracy of the f1 ~ Z approximation and of the tabulated data.
 */
TEST_P(Component_MaterialHighEnergy, MatchesThomsonClosedForm) {
    const auto c  = GetParam();
    const auto db = getBuiltinScatteringFactorDatabase();
    const auto t  = db->getRefractiveIndices(c.material);
    ASSERT_LE(t.energies.front(), 30000.0);
    ASSERT_GE(t.energies.back(), 30000.0);
    const auto n = interpolate(t, 30000.0);
    EXPECT_NEAR(1.0 - n.real(), c.oneMinusN, 0.01 * c.oneMinusN);
    if (c.k > 0) { EXPECT_NEAR(n.imag(), c.k, 0.01 * c.k); }
}

INSTANTIATE_TEST_SUITE_P(, Component_MaterialHighEnergy,
                         testing::Values(HighEnergyCase{"Au", {"Au", 19.32}, 3.5561e-06, 0},
                                         HighEnergyCase{"Cu", {"Cu", 8.96}, 1.9033e-06, 3.0754e-08},
                                         HighEnergyCase{"Al2O3", {"Al2O3", 3.98}, 9.0132e-07, 0},
                                         HighEnergyCase{"SiO2", {"SiO2", 2.20}, 5.0734e-07, 0}),
                         [](const auto& info) { return std::string(info.param.name); });

// ---- density ----

/**
 *  1 - n and k are linear in the density (the documented formula of ScatteringFactorDatabase). Doubling the density
 *  is a multiplication by 2, which is exact in floating point, so k doubles exactly. n itself is stored as a double
 *  near 1, so 1 - n can only be compared to within the spacing of doubles near 1: a few eps, absolute.
 */
TEST(Component_Material, LinearInDensity) {
    const auto db = getBuiltinScatteringFactorDatabase();
    const auto lo = db->getRefractiveIndices({"Au", 10.0});
    const auto hi = db->getRefractiveIndices({"Au", 20.0});
    ASSERT_EQ(lo.energies, hi.energies) << "the energy grid does not depend on the density";
    for (size_t i = 0; i < lo.energies.size(); ++i) {
        const double dLo = 1.0 - lo.refractiveIndices[i].real(), dHi = 1.0 - hi.refractiveIndices[i].real();
        ASSERT_NEAR(dHi, 2.0 * dLo, 4 * EPS) << "at " << lo.energies[i] << " eV";
        ASSERT_EQ(hi.refractiveIndices[i].imag(), 2.0 * lo.refractiveIndices[i].imag()) << "at " << lo.energies[i] << " eV";
    }
}

/** The documented contract of getRefractiveIndices: a density that is not positive is invalid input. */
TEST(Component_Material, NonPositiveOrNanDensityThrows) {
    const auto db = getBuiltinScatteringFactorDatabase();
    EXPECT_THROW(db->getRefractiveIndices({"Au", 0.0}), rayx::InvalidInputError);
    EXPECT_THROW(db->getRefractiveIndices({"Au", -1.0}), rayx::InvalidInputError);
    EXPECT_THROW(db->getRefractiveIndices({"Au", std::numeric_limits<double>::quiet_NaN()}), rayx::InvalidInputError);
}

// ---- formulas ----

/** Chemical formulas as written in chemistry, from one element to a five element glass ceramic, all synthesizable. */
TEST(Component_Material, AcceptsChemicalFormulas) {
    const auto db = getBuiltinScatteringFactorDatabase();
    for (const char* f : {"Au", "Al2O3", "B4C", "C22H10N2O5", "Si8O26Al4Li2P", "Co", "CO", "CH3OCH3", "C2H6O"}) {
        EXPECT_TRUE(db->hasMaterial(f)) << f;
        EXPECT_NO_THROW(db->getRefractiveIndices({f, 1.0})) << f;
    }
}

/** Case matters in chemistry: Co is cobalt, CO is carbon monoxide; two different materials give different tables. */
TEST(Component_Material, CaseDistinguishesCobaltFromCarbonMonoxide) {
    const auto db = getBuiltinScatteringFactorDatabase();
    const auto co = db->getRefractiveIndices({"Co", 1.0});
    const auto CO = db->getRefractiveIndices({"CO", 1.0});
    // cobalt (Z = 27) has its K edge at 7709 eV; carbon and oxygen have no edge there. compare 1-n at 10 keV:
    // per gram, cobalt has Z/A = 0.458, CO 14/28 = 0.5, so even the bulk values differ, and k differs by an order of
    // magnitude because cobalt absorbs far more above its K edge.
    const auto nCo = interpolate(co, 10000.0), nCO = interpolate(CO, 10000.0);
    EXPECT_GT(nCo.imag(), 5 * nCO.imag()) << "Co must be cobalt, absorbing much more than CO above 7.7 keV";
    EXPECT_NE(nCo.real(), nCO.real());
}

/**
 *  A formula means its atom counts, so an element written twice adds up: CH3OCH3 (dimethyl ether) is C2H6O. The
 *  documented formula depends only on sum(count_i f1_i) and sum(count_i A_i), so both give the same table; a few eps
 *  of 1 - n allow for a different summation order.
 */
TEST(Component_Material, RepeatedElementsSum) {
    const auto db = getBuiltinScatteringFactorDatabase();
    const auto a  = db->getRefractiveIndices({"CH3OCH3", 0.8});
    const auto b  = db->getRefractiveIndices({"C2H6O", 0.8});
    ASSERT_EQ(a.energies, b.energies);
    for (size_t i = 0; i < a.energies.size(); ++i) {
        ASSERT_NEAR(a.refractiveIndices[i].real(), b.refractiveIndices[i].real(), 4 * EPS) << "at " << a.energies[i] << " eV";
        ASSERT_NEAR(a.refractiveIndices[i].imag(), b.refractiveIndices[i].imag(), 4 * EPS * std::abs(b.refractiveIndices[i].imag()))
            << "at " << a.energies[i] << " eV";
    }
}

/**
 *  Not chemical formulas: empty, lower case symbols, a leading count, a zero count, trailing junk. hasMaterial says no
 *  and getRefractiveIndices throws InvalidInputError, as documented.
 */
TEST(Component_Material, RejectsMalformedFormulas) {
    const auto db = getBuiltinScatteringFactorDatabase();
    for (const char* f : {"", "al2o3", "2H", "Au0", "Al2O3x"}) {
        EXPECT_FALSE(db->hasMaterial(f)) << '"' << f << '"';
        EXPECT_THROW(db->getRefractiveIndices({f, 1.0}), rayx::InvalidInputError) << '"' << f << '"';
    }
}

// ---- the database as a whole ----

/** The nff database is Henke et al. 1993, Z = 1 to 92 (Nff.h): 92 elements, hydrogen to uranium. */
TEST(Component_Material, BuiltinHasTheFirst92Elements) {
    const auto elements = getBuiltinScatteringFactorDatabase()->listElements();
    EXPECT_EQ(elements.size(), 92u);
    for (const char* e : {"H", "He", "C", "O", "Si", "Fe", "Au", "Pb", "U"})
        EXPECT_NE(std::find(elements.begin(), elements.end(), e), elements.end()) << e;
}

/** The documented invariant of MaterialRefractiveIndices: energies increase strictly, for every element and compound. */
TEST(Component_Material, EnergyGridsIncreaseStrictly) {
    const auto db = getBuiltinScatteringFactorDatabase();
    for (const auto& e : db->listElements()) expectStrictlyIncreasing(db->getRefractiveIndices({e, 1.0}), e);
    for (const char* f : {"Al2O3", "SiO2", "B4C", "C22H10N2O5", "Si8O26Al4Li2P", "GaAs", "WC"})
        expectStrictlyIncreasing(db->getRefractiveIndices({f, 1.0}), f);
}

/** Every material constant rayx ships (Materials.h) must be usable with the builtin database. */
TEST(Component_Material, EveryShippedMaterialIsSynthesizable) {
    namespace b                                             = rayx::materials::bulk;
    namespace t                                             = rayx::materials::thin;
    const std::vector<std::pair<const char*, Material>> all = {
        {"bulk::Be", b::Be},
        {"bulk::B", b::B},
        {"bulk::Mg", b::Mg},
        {"bulk::Al", b::Al},
        {"bulk::Si", b::Si},
        {"bulk::Diamond", b::Diamond},
        {"bulk::Graphite", b::Graphite},
        {"bulk::GlassyCarbon", b::GlassyCarbon},
        {"bulk::Sc", b::Sc},
        {"bulk::Ti", b::Ti},
        {"bulk::V", b::V},
        {"bulk::Cr", b::Cr},
        {"bulk::Fe", b::Fe},
        {"bulk::Co", b::Co},
        {"bulk::Ni", b::Ni},
        {"bulk::Cu", b::Cu},
        {"bulk::Zn", b::Zn},
        {"bulk::Ge", b::Ge},
        {"bulk::Y", b::Y},
        {"bulk::Zr", b::Zr},
        {"bulk::Nb", b::Nb},
        {"bulk::Mo", b::Mo},
        {"bulk::Ru", b::Ru},
        {"bulk::Rh", b::Rh},
        {"bulk::Pd", b::Pd},
        {"bulk::Ag", b::Ag},
        {"bulk::Sn", b::Sn},
        {"bulk::La", b::La},
        {"bulk::Hf", b::Hf},
        {"bulk::Ta", b::Ta},
        {"bulk::W", b::W},
        {"bulk::Re", b::Re},
        {"bulk::Os", b::Os},
        {"bulk::Ir", b::Ir},
        {"bulk::Pt", b::Pt},
        {"bulk::Au", b::Au},
        {"bulk::Pb", b::Pb},
        {"bulk::Sapphire", b::Sapphire},
        {"bulk::FusedSilica", b::FusedSilica},
        {"bulk::Quartz", b::Quartz},
        {"bulk::SiliconCarbide", b::SiliconCarbide},
        {"bulk::BoronCarbide", b::BoronCarbide},
        {"bulk::SiliconNitride", b::SiliconNitride},
        {"bulk::TungstenCarbide", b::TungstenCarbide},
        {"bulk::MagnesiumFluoride", b::MagnesiumFluoride},
        {"bulk::CalciumFluoride", b::CalciumFluoride},
        {"bulk::LithiumFluoride", b::LithiumFluoride},
        {"bulk::Rutile", b::Rutile},
        {"bulk::Zerodur", b::Zerodur},
        {"bulk::ULE", b::ULE},
        {"bulk::GalliumArsenide", b::GalliumArsenide},
        {"bulk::GalliumPhosphide", b::GalliumPhosphide},
        {"bulk::IndiumAntimonide", b::IndiumAntimonide},
        {"bulk::IndiumPhosphide", b::IndiumPhosphide},
        {"bulk::CadmiumTelluride", b::CadmiumTelluride},
        {"bulk::Kapton", b::Kapton},
        {"bulk::Mylar", b::Mylar},
        {"bulk::Polypropylene", b::Polypropylene},
        {"bulk::PMMA", b::PMMA},
        {"bulk::ParyleneN", b::ParyleneN},
        {"thin::Au", t::Au},
        {"thin::Pt", t::Pt},
        {"thin::Ir", t::Ir},
        {"thin::Rh", t::Rh},
        {"thin::Ru", t::Ru},
        {"thin::W", t::W},
        {"thin::Ta", t::Ta},
        {"thin::Pd", t::Pd},
        {"thin::Ag", t::Ag},
        {"thin::Mo", t::Mo},
        {"thin::Ni", t::Ni},
        {"thin::Cu", t::Cu},
        {"thin::Cr", t::Cr},
        {"thin::Mg", t::Mg},
        {"thin::Al", t::Al},
        {"thin::Si", t::Si},
        {"thin::Sc", t::Sc},
        {"thin::Ti", t::Ti},
        {"thin::V", t::V},
        {"thin::Nb", t::Nb},
        {"thin::La", t::La},
        {"thin::AmorphousCarbon", t::AmorphousCarbon},
        {"thin::DiamondLikeCarbon", t::DiamondLikeCarbon},
        {"thin::BoronCarbide", t::BoronCarbide},
        {"thin::SiliconCarbide", t::SiliconCarbide},
        {"thin::SiliconNitride", t::SiliconNitride},
        {"thin::SiliconDioxide", t::SiliconDioxide},
        {"thin::Alumina", t::Alumina},
        {"thin::MagnesiumFluoride", t::MagnesiumFluoride},
    };
    const auto db = getBuiltinScatteringFactorDatabase();
    for (const auto& [name, m] : all) {
        EXPECT_TRUE(db->hasMaterial(m.formula)) << name;
        EXPECT_GT(m.density, 0.0) << name;
        try {
            const auto t = db->getRefractiveIndices(m);
            EXPECT_GE(t.energies.size(), 2u) << name;
            EXPECT_EQ(t.energies.size(), t.refractiveIndices.size()) << name;
        } catch (const std::exception& e) { ADD_FAILURE() << name << " throws: " << e.what(); }
    }
}
