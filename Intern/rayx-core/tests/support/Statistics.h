/**
 *  @file
 *  @brief Moments of samples, and tolerances that follow from the sample size.
 *
 *  Statistical tests use fixed seeds, so they are reproducible, and tolerances of k standard errors, so that they are
 *  neither flaky nor blind: with k = 5 a correct implementation fails about once in 1.7 million seeds.
 */

#pragma once

#include <cmath>
#include <cstddef>

namespace rayx::test {

/// mean and standard deviation of a stream of samples, by Welford's algorithm
struct Moments {
    std::size_t n = 0;
    double mean   = 0.0;
    double m2     = 0.0;

    void add(const double x) {
        ++n;
        const double delta = x - mean;
        mean += delta / static_cast<double>(n);
        m2 += delta * (x - mean);
    }

    double variance() const { return n > 1 ? m2 / static_cast<double>(n) : 0.0; }
    double sd() const { return std::sqrt(variance()); }
};

/// the standard error of a mean of n samples with standard deviation sd
inline double standardError(const double sd, const std::size_t n) { return sd / std::sqrt(static_cast<double>(n)); }

/**
 *  the standard error of a sample standard deviation of n samples from a distribution with standard deviation sd and
 *  excess kurtosis `excessKurtosis` (0 for a normal, -1.2 for a uniform distribution)
 */
inline double standardErrorOfSd(const double sd, const std::size_t n, const double excessKurtosis = 0.0) {
    return sd * std::sqrt((excessKurtosis + 2.0) / (4.0 * static_cast<double>(n)));
}

/// the standard error of an observed fraction of n samples with true probability p
inline double standardErrorOfFraction(const double p, const std::size_t n) { return std::sqrt(p * (1 - p) / static_cast<double>(n)); }

/// the number of standard errors a statistical check allows
constexpr double K_SIGMA = 5.0;

}  // namespace rayx::test
