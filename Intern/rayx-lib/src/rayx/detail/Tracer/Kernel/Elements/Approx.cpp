#include "rayx/detail/Tracer/Kernel/Elements/Approx.h"

namespace rayx::detail::kernel {

ALPAKA_FN_ACC
double dpow(const double a, const int b) {
    double res = 1;
    for (int i = 1; i <= b; i++) { res *= a; }
    return res;
}

}  // namespace rayx::detail::kernel
