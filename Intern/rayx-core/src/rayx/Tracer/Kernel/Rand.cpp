#include "rayx/Tracer/Kernel/Rand.h"

#include <glm.hpp>

#include "rayx/Tracer/Kernel/Constants.h"

namespace rayx::detail {

constexpr RandCounter RNG_KEY = (RandCounter(0xc8e4fd15) << 32) | RandCounter(0x4ce32f6d);

ALPAKA_FN_ACC
RandCounter squares64(RandCounter& ctr) {
    RandCounter x, y, z, t;
    y = x = ctr * RNG_KEY;
    z     = y + RNG_KEY;
    ctr++;

    x = x * x + y;
    x = (x >> 32) | (x << 32); /* round 1 */
    x = x * x + z;
    x = (x >> 32) | (x << 32); /* round 2 */
    x = x * x + y;
    x = (x >> 32) | (x << 32); /* round 3 */
    t = x = (x * x + z);
    x     = (x >> 32) | (x << 32); /* round 4 */
    return t ^ ((x * x + y) >> 32);
}

ALPAKA_FN_ACC
double squaresDoubleRNG(RandCounter& ctr) {
    double a   = double(squares64(ctr));
    double div = double(RandCounter(0) - 1);
    return a / div;
}

ALPAKA_FN_ACC
double squaresNormalRNG(RandCounter& ctr, double mu, double sigma) {
    double U, V, R, Z;
    double two_pi = 2.0 * PI;

    U = squaresDoubleRNG(ctr);
    V = squaresDoubleRNG(ctr);
    R = squaresDoubleRNG(ctr);
    Z = glm::sqrt(-2.0 * glm::log(U));

    if (R < 0.5)
        Z *= glm::sin(two_pi * V);
    else
        Z *= glm::cos(two_pi * V);

    Z = Z * sigma + mu;

    return Z;
}

}  // namespace rayx::detail
