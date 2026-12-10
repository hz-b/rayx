#include "rayx/detail/Tracer/Kernel/Elements/Collision.h"

#include <cmath>
#include <limits>
#include <variant>

#include "rayx/detail/Tracer/Kernel/Elements/ApplySlopeError.h"
#include "rayx/detail/Tracer/Kernel/Elements/AreaFns.h"
#include "rayx/detail/Tracer/Kernel/Elements/Cubic.h"
#include "rayx/detail/Tracer/Kernel/Throw.h"
#include "rayx/detail/Tracer/Kernel/Utils.h"

namespace {
constexpr double COLLISION_EPSILON = 1e-6;
}  // unnamed namespace

namespace rayx::detail::kernel {

/**************************************************************
 *                    Quadric collision
 **************************************************************/
ALPAKA_FN_ACC
OptCollisionPoint getQuadricCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                      const model_core::QuadricCurvature& __restrict q) {
    CollisionPoint col;
    col.hitpoint = glm::dvec3(0, 0, 0);
    col.normal   = glm::dvec3(0, 0, 0);

    int cs     = 1;
    int d_sign = q.icurv;
    if (glm::abs(rayDirection[1]) >= glm::abs(rayDirection[0]) && glm::abs(rayDirection[1]) >= glm::abs(rayDirection[2])) {
        cs = 2;
    } else if (glm::abs(rayDirection[2]) >= glm::abs(rayDirection[0]) && glm::abs(rayDirection[2]) >= glm::abs(rayDirection[1])) {
        cs = 3;
    }

    double x = 0;
    double y = 0;
    double z = 0;
    double a = 0;
    double b = 0;
    double c = 0;

    if (cs == 1) {
        double aml = rayDirection[1] / rayDirection[0];
        double anl = rayDirection[2] / rayDirection[0];
        y          = rayPosition[1] - aml * rayPosition[0];
        z          = rayPosition[2] - anl * rayPosition[0];
        d_sign     = int(glm::sign(rayDirection[0]) * q.icurv);

        a = q.a11 + 2 * q.a12 * aml + q.a22 * aml * aml + 2 * q.a13 * anl + 2 * q.a23 * aml * anl + q.a33 * anl * anl;
        b = q.a14 + q.a24 * aml + q.a34 * anl + (q.a12 + q.a22 * aml + q.a23 * anl) * y + (q.a13 + q.a23 * aml + q.a33 * anl) * z;
        c = q.a44 + q.a22 * y * y + 2 * q.a34 * z + q.a33 * z * z + 2 * y * (q.a24 + q.a23 * z);

        double bbac = b * b - a * c;
        if (bbac < 0) {
            return std::nullopt;
        } else {
            if (glm::abs(a) > glm::abs(c) * 1e-10) {
                x = (-b + d_sign * sqrt(bbac)) / a;
            } else {
                x = (-c / 2) / b;
            }
        }
        y = y + aml * x;
        z = z + anl * x;
    } else if (cs == 2) {
        double alm = rayDirection[0] / rayDirection[1];
        double anm = rayDirection[2] / rayDirection[1];
        x          = rayPosition[0] - alm * rayPosition[1];
        z          = rayPosition[2] - anm * rayPosition[1];
        d_sign     = int(glm::sign(rayDirection[1]) * q.icurv);

        a = q.a22 + 2 * q.a12 * alm + q.a11 * alm * alm + 2 * q.a23 * anm + 2 * q.a13 * alm * anm + q.a33 * anm * anm;
        b = q.a24 + q.a14 * alm + q.a34 * anm + (q.a12 + q.a11 * alm + q.a13 * anm) * x + (q.a23 + q.a13 * alm + q.a33 * anm) * z;
        c = q.a44 + q.a11 * x * x + 2 * q.a34 * z + q.a33 * z * z + 2 * x * (q.a14 + q.a13 * z);

        double bbac = b * b - a * c;
        if (bbac < 0) {
            return std::nullopt;
        } else {
            if (glm::abs(a) > glm::abs(c) * 1e-10) {
                y = (-b + d_sign * sqrt(bbac)) / a;
            } else {
                y = (-c / 2) / b;
            }
        }
        x = x + alm * y;
        z = z + anm * y;
    } else {
        double aln = rayDirection[0] / rayDirection[2];
        double amn = rayDirection[1] / rayDirection[2];
        // firstParam = aln;
        // secondParam = amn;
        x      = rayPosition[0] - aln * rayPosition[2];
        y      = rayPosition[1] - amn * rayPosition[2];
        d_sign = int(glm::sign(rayDirection[2]) * q.icurv);

        a = q.a33 + 2 * q.a13 * aln + q.a11 * aln * aln + 2 * q.a23 * amn + 2 * q.a12 * aln * amn + q.a22 * amn * amn;
        b = q.a34 + q.a14 * aln + q.a24 * amn + (q.a13 + q.a11 * aln + q.a12 * amn) * x + (q.a23 + q.a12 * aln + q.a22 * amn) * y;
        c = q.a44 + q.a11 * x * x + 2 * q.a24 * y + q.a22 * y * y + 2 * x * (q.a14 + q.a12 * y);

        double bbac = b * b - a * c;
        if (bbac < 0) {
            return std::nullopt;
        } else {
            if (glm::abs(a) > glm::abs(c) * 1e-10) {  // pow(10, double(-10))) {
                z = (-b + d_sign * sqrt(bbac)) / a;
            } else {
                z = (-c / 2) / b;
            }
        }
        x = x + aln * z;
        y = y + amn * z;
        // rayPosition = glm::dvec3(a, b, c);
    }

    // intersection point is in the negative direction (behind the position when the direction is followed forwards), set weight to 0
    if ((x - rayPosition.x) / rayDirection.x < 0 || (y - rayPosition.y) / rayDirection.y < 0 || (z - rayPosition.z) / rayDirection.z < 0) {
        return std::nullopt;
    }

    col.hitpoint = glm::dvec3(x, y, z);

    double fx  = 2 * q.a14 + 2 * q.a11 * x + 2 * q.a12 * y + 2 * q.a13 * z;
    double fy  = 2 * q.a24 + 2 * q.a12 * x + 2 * q.a22 * y + 2 * q.a23 * z;
    double fz  = 2 * q.a34 + 2 * q.a13 * x + 2 * q.a23 * y + 2 * q.a33 * z;
    col.normal = normalize(glm::dvec3(fx, fy, fz));
    return col;
}

/**************************************************************
 *                    Cubic collision
 **************************************************************/
/**
 * taken from RAY-UI Nov. 2023:
 *  new version of Th. Zeschke by Oct. 18, 2007
 *  corresponding exe-version is called ray_thomas1.exe (on VAX only)
 *
 *  calculates intersection of a straight line
 *  equation straight line:
 *  (x-x1)/al = (y-y1)/am = (z-z1)/an
 *  with a surface of 3. order
 *
 *  method: the iterative Newtonmethod is used for zero point search
 *  result is X,Y,Z of intersection
 * Ray in in element koordinates.
 */
ALPAKA_FN_ACC
OptCollisionPoint getCubicCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                    const model_core::CubicCurvature& __restrict cu) {
    // TODO: what is this and do we need it?
    // Ray r = rotateForCubic(rin, cu.psi, 1000);

    int cs = 1;
    if (glm::abs(rayDirection[1]) >= glm::abs(rayDirection[0]) && glm::abs(rayDirection[1]) >= glm::abs(rayDirection[2])) {
        cs = 2;
    } else if (glm::abs(rayDirection[2]) >= glm::abs(rayDirection[0]) && glm::abs(rayDirection[2]) >= glm::abs(rayDirection[1])) {
        cs = 3;
    }

    glm::dvec3 pos = cubicPosition(rayPosition, cu.psi);
    double x       = pos.x;
    double y       = pos.y;
    double z       = pos.z;
    double x1      = 0;
    double xx      = 0;
    double y1      = 0;
    double yy      = 0;
    double z1      = 0;
    double zz      = 0;
    double counter = 0;
    double dx      = 0;

    glm::dvec3 dir = cubicDirection(rayDirection, cu.psi);
    double al      = dir.x;
    double am      = dir.y;
    double an      = dir.z;

    if (cs == 1) {
        double aml = am / al;
        double anl = an / al;

        do {
            x1 = xx;
            y1 = y - aml * (x - xx);
            z1 = z - anl * (x - xx);

            double func = (2 * ((x1 - xx) * an - al * z1) * cu.a23 - (2 * cu.a24 + cu.b12 * pow(float(xx), 2.0)) * al +
                           ((x1 - xx) * am - al * y1) * (cu.a22 + cu.b21 * xx)) *
                          ((x1 - xx) * am - al * y1);
            func = func + pow(float(((x1 - xx) * an - al * z1)), 2.0) * cu.a33;
            func = func - ((x1 - xx) * an - al * z1) * (2 * cu.a34 + cu.b13 * pow(float(xx), 2.0) * al + cu.a44 * pow(float(al), 2.0));
            func = (func -
                    (2 * ((x1 - xx) * an - al * z1) * cu.a13 - (cu.a11 * xx + 2 * cu.a14) * al + 2 * ((x1 - xx) * am - al * y1) * cu.a12) * al * xx) *
                   al;
            func = (func - (pow(float(((x1 - xx) * am - al * y1)), 2.0) * cu.b23 + ((x1 - xx) * am - al * y1) * ((x1 - xx) * an - al * z1) * cu.b32 -
                            ((x1 - xx) * an - al * z1) * al * cu.b31 * xx) *
                               ((x1 - xx) * an - al * z1) / pow(float(al), 3));

            double dfunc = (2 * ((x1 - xx) * an - al * z1) * cu.a23 - (2 * cu.a24 + cu.b12 * pow(float(xx), 2)) * al +
                            ((x1 - xx) * am - al * y1) * (cu.a22 + cu.b21 * xx)) *
                           am;
            dfunc = dfunc - (2 * (cu.a12 * am + cu.a13 * an) + cu.a11 * al) * al * xx;
            dfunc = dfunc + (2 * ((x1 - xx) * an - al * z1) * cu.a13 - (cu.a11 * xx + 2 * cu.a14) * al + 2 * ((x1 - xx) * am - al * y1) * cu.a12);
            dfunc = dfunc * al + ((cu.a22 + cu.b21 * xx) * am + 2 * (cu.a23 * an + al * cu.b12 * xx) - ((x1 - xx) * am - al * y1) * cu.b21) *
                                     ((x1 - xx) * am - al * y1);
            dfunc =
                (dfunc + 2 * ((x1 - xx) * an - al * z1) * (cu.a33 * an + al * cu.b13 * xx) - (2 * cu.a34 + cu.b13 * pow(float(xx), 2)) * al * an) *
                al;
            dfunc = (dfunc - ((((x1 - xx) * an - al * z1) * (al * cu.b31 + am * cu.b32) - al * an * cu.b31 * xx +
                               ((x1 - xx) * am - al * y1) * (2 * am * cu.b23 + an * cu.b32)) *
                                  ((x1 - xx) * an - al * z1) +
                              (pow(float(((x1 - xx) * am - al * y1)), 2) * cu.b23 + ((x1 - xx) * am - al * y1) * ((x1 - xx) * an - al * z1) * cu.b32 -
                               ((x1 - xx) * an - al * z1) * al * cu.b31 * xx) *
                                  an));
            dfunc = dfunc / pow(float(al), 3);

            if (glm::abs(dfunc) < 0.001) { dfunc = 0.001; }

            dx = func / dfunc;
            xx = xx - dx;

            x = x1;
            y = y1;
            z = z1;

            if (counter > 1000) {
                x = -2 * y1 / 2 / aml;
                y = y1 + aml * x;
                z = z1 + anl * x;
            }
            counter++;
        } while (glm::abs(dx) > 0.001);
    } else if (cs == 2) {
        double alm = al / am;
        double anm = an / am;

        do {
            x1 = x - alm * (y - yy);
            y1 = yy;
            z1 = z - anm * (y - yy);

            double func =
                (2 * (((y1 - yy) * an - am * z1) * cu.a13 - (cu.a12 * yy + cu.a14) * am) + ((y1 - yy) * al - am * x1) * (cu.a11 + cu.b12 * yy)) *
                ((y1 - yy) * al - am * x1);
            func = func + (((y1 - yy) * an - am * z1) * cu.a33 - 2 * (cu.a23 * yy + cu.a34) * am) * ((y1 - yy) * an - am * z1) +
                   (2 * cu.a24 * yy + cu.a44 + cu.a22 * pow(float(yy), 2) * pow(float(am), 2));
            func =
                func * am + ((((y1 - yy) * an - am * z1) * cu.b32 - am * cu.b23 * yy) * am * yy - pow(float((y1 - yy) * al - am * x1), 2) * cu.b13) *
                                ((y1 - yy) * an - am * z1);
            func = func -
                   (pow(float(((y1 - yy) * an - am * z1)), 2) * cu.b31 + pow(float(am), 2) * cu.b21 * pow(float(yy), 2)) * ((y1 - yy) * al - am * x1);
            func = func / pow(float(am), 3);

            double dfunc = (pow(float((y1 - yy) * an - am * z1), 2) * cu.b31 + pow(float(am), 2) * cu.b21 * pow(float(yy), 2) * al +
                            2 * (((y1 - yy) * an - am * z1) * an * cu.b31 - pow(float(am), 2)) * cu.b21 * yy) *
                           ((y1 - yy) * al - am * x1);
            dfunc =
                dfunc - ((((y1 - yy) * an - am * z1) * cu.b32 - am * cu.b23 * yy) * am * yy - pow(float((y1 - yy) * al - am * x1), 2) * cu.b13) * an;
            dfunc = dfunc + (2 * ((y1 - yy) * al - am * x1) * al * cu.b13 - (am * cu.b23 + an * cu.b32) * am * yy +
                             (((y1 - yy) * an - am * z1) * cu.b32 - am * cu.b23 * yy) * am) *
                                ((y1 - yy) * an - am * z1);
            dfunc =
                dfunc -
                (((cu.a11 + cu.b12 * yy) * al + 2 * (cu.a12 * am + cu.a13 * an) - ((y1 - yy) * al - am * x1) * cu.b12) * ((y1 - yy) * al - am * x1) -
                 2 * (cu.a22 * pow(float(am), 2) * yy + cu.a23 * pow(float(am), 2) * z1 - cu.a23 * am * an * y1 + 2 * cu.a23 * am * an * yy +
                      cu.a24 * pow(float(am), 2) + cu.a33 * am * an * z1 - cu.a33 * pow(float(an), 2) * y1 + cu.a33 * pow(float(an), 2) * yy +
                      cu.a34 * am * an) +
                 (2 * (((y1 - yy) * an - am * z1) * cu.a13 - (cu.a12 * yy + cu.a14) * am) + ((y1 - yy) * al - am * x1) * (cu.a11 + cu.b12 * yy)) *
                     al) *
                    am;
            dfunc = dfunc / pow(float(am), 3);

            if (glm::abs(dfunc) < 0.001) { dfunc = 0.001; }

            dx = func / dfunc;
            yy = yy - dx;

            x = x1;
            y = y1;
            z = z1;

            if (counter > 1000) {
                x = x1;
                y = 0;
                z = z1;
            }
            counter++;
        } while (glm::abs(dx) > 0.001);
    } else {
        double aln = al / an;
        double amn = am / an;

        do {
            x1 = x - aln * (z - zz);
            y1 = y - amn * (z - zz);
            z1 = zz;

            double func = ((2 * (((z1 - zz) * am - an * y1) * cu.a12 - (cu.a13 * zz + cu.a14) * an) + ((z1 - zz) * al - an * x1) * cu.a11) *
                               ((z1 - zz) * al - an * x1) +
                           (((z1 - zz) * am - an * y1) * cu.a22 - 2 * (cu.a23 * zz + cu.a24) * an) * ((z1 - zz) * am - an * y1) +
                           (2 * cu.a34 * zz + cu.a44 + cu.a33 * pow(float(zz), 2)) * pow(float(an), 2)) *
                          an;
            func = func - ((((z1 - zz) * am - an * y1) * cu.b12 - an * cu.b13 * zz) * pow(float(((z1 - zz) * al - an * x1)), 2) -
                           (((z1 - zz) * am - an * y1) * cu.b23 - an * cu.b32 * zz) * ((z1 - zz) * am - an * y1) * an * zz +
                           (pow(float(((z1 - zz) * am - an * y1)), 2) * cu.b21 + pow(float(an), 2) * cu.b31 * pow(float(zz), 2)) *
                               ((z1 - zz) * al - an * x1));
            func = func / pow(float(an), 3);

            double dfunc = (((z1 - zz) * am - an * y1) * cu.a22 - 2 * (cu.a23 * zz + cu.a24) * an) * am +
                           (2 * (cu.a12 * am + cu.a13 * an) + cu.a11 * al) * ((z1 - zz) * al - an * x1);
            dfunc = dfunc + ((z1 - zz) * am - an * y1) * (cu.a22 * am + 2 * cu.a23 * an) - 2 * (cu.a33 * zz + cu.a34) * pow(float(an), 2);
            dfunc =
                (dfunc + (2 * (((z1 - zz) * am - an * y1) * cu.a12 - (cu.a13 * zz + cu.a14) * an) + ((z1 - zz) * al - an * x1) * cu.a11) * al) * an;
            dfunc = dfunc - (2 *
                                 (((z1 - zz) * am - an * y1) * am * cu.b21 - pow(float(an), 2) * cu.b31 * zz +
                                  (((z1 - zz) * am - an * y1) * cu.b12 - an * cu.b13 * zz) * al) *
                                 ((z1 - zz) * al - an * x1) +
                             (pow(float(((z1 - zz) * am - an * y1)), 2) * cu.b21 + pow(float(an), 2) * cu.b31 * pow(float(zz), 2)) * al +
                             pow(float(((z1 - zz) * al - an * x1)), 2) * (am * cu.b12 + an * cu.b13) -
                             ((z1 - zz) * am - an * y1) * (am * cu.b23 + an * cu.b32) * an * zz +
                             (((z1 - zz) * am - an * y1) * cu.b23 - an * cu.b32 * zz) * (am * z1 - 2 * am * zz - an * y1) * an);
            dfunc = (-dfunc) / pow(float(an), 3);

            if (glm::abs(dfunc) < 0.001) { dfunc = 0.001; }

            dx = func / dfunc;
            zz = zz - dx;

            x = x1;
            y = y1;
            z = z1;

            if (counter > 1000) {
                x = x1 + aln * z;
                y = y1 + amn * z;
                z = -2 * y1 / 2 / amn;
            }
            counter++;
        } while (glm::abs(dx) > 0.001);
        // rayPosition = glm::dvec3(a, b, c);
    }

    // intersection point is in the negative direction (behind the position when the direction is followed forwards), set weight to 0
    // if ((x - rayPosition.x) / rayDirection.x < 0 || (y - rayPosition.y) / rayDirection.y < 0 || (z - rayPosition.z) / rayDirection.z < 0) {
    //    col.found = false;
    //}

    double fx = 2 * cu.a14 + 2 * cu.a11 * x + 2 * cu.a12 * y + 2 * cu.a13 * z;
    double fy = 2 * cu.a24 + 2 * cu.a12 * x + 2 * cu.a22 * y + 2 * cu.a23 * z;
    double fz = 2 * cu.a34 + 2 * cu.a13 * x + 2 * cu.a23 * y + 2 * cu.a33 * z;

    const auto hitpoint = glm::dvec3(x, y * glm::cos(-cu.psi) - z * glm::sin(-cu.psi), z * glm::cos(-cu.psi) + y * glm::sin(-cu.psi));
    const auto normal   = normalize(glm::dvec3(fx, fy * glm::cos(-cu.psi) - fz * glm::sin(-cu.psi), fz * glm::cos(-cu.psi) + fy * glm::sin(-cu.psi)));

    return CollisionPoint{
        .hitpoint = hitpoint,
        .normal   = normal,
    };
}

/**************************************************************
 *                    Toroid Collision
 **************************************************************/
// this uses newton to approximate a solution.
ALPAKA_FN_ACC
OptCollisionPoint getToroidCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                     const model_core::ToroidCurvature& __restrict toroid, bool isTriangul) {
    // Constants
    const double NEW_TOLERANCE   = 1e-9;  // mm
    const int NEW_MAX_ITERATIONS = 50;

    double longRad  = toroid.longRadius;
    double shortRad = (toroid.toroidType == model_core::ToroidType::Convex) ? -toroid.shortRadius : toroid.shortRadius;

    // sign radius: +1 = concave, -1 = convex
    double isigro = glm::sign(shortRad);

    // double aln = rayDirection.x / rayDirection.z;
    // double amn = rayDirection.y / rayDirection.z;

    glm::dvec4 normal         = glm::dvec4(0, 0, 0, 0);
    double xx                 = 0.0;
    double zz                 = 0.0;
    double yy                 = 0.0;
    double dz                 = 0.0;
    glm::dvec3 normalized_dir = glm::dvec3(rayDirection) / rayDirection.z;

    // the point on the ray at depth z, the toroid's (unnormalized) normal there, and the toroid's equation, which is
    // zero on the surface
    const auto evaluate = [&](const double z) {
        zz = z;
        xx = rayPosition.x + normalized_dir.x * (zz - rayPosition.z);
        if (xx * xx > shortRad * shortRad) { xx = xx / glm::abs(xx) * 0.95 * shortRad; }
        yy        = rayPosition.y + normalized_dir.y * (zz - rayPosition.z);
        double sq = sqrt(shortRad * shortRad - xx * xx);
        double rx = (longRad - shortRad + isigro * sq);

        normal.x = (-2 * xx * isigro / sq) * rx;
        normal.y = -2 * (yy - longRad);
        normal.z = -2 * zz;

        return -rx * rx + (yy - longRad) * (yy - longRad) + zz * zz;
    };

    // Newton's method along the ray. It converges quadratically, so the point after the last step is far closer to the
    // surface than the one before it: take that step too
    int n = 0;
    do {
        const double func = evaluate(zz + dz);
        const double df   = normalized_dir.x * normal.x + normalized_dir.y * normal.y + normal.z;  // dot(normalized_dir, glm::dvec3(normal));
        dz                = func / df;
        n += 1;
        if (n >= NEW_MAX_ITERATIONS) { return std::nullopt; }
    } while (glm::abs(dz) > NEW_TOLERANCE);
    evaluate(zz + dz);

    CollisionPoint col;
    col.normal   = normalize(glm::dvec3(normal));
    col.hitpoint = glm::dvec3(xx, yy, zz);

    if (isTriangul)  // TODO: Hack, Triangulation sensetive to direction apparently. Actual fix or func rework is needed!
        return col;

    glm::dvec3 rayToHitpoint = col.hitpoint - rayPosition;
    // edit: if ray points away from the hitpoint, no collision can be found.
    // Note that multiplying the rays direction with -1 SHOULD totally have an effect on the collision detection - in most cases this 180° rotation
    // will make the ray point away from the toroid, and hence preventing a Collision completely. The above code however, is unaffected when
    // multiplying the ray direction with -1. Due to it having no effect on `glm::dvec3 normalized_dir = glm::dvec3(rayDirection) / rayDirection.z;`
    if (dot(rayToHitpoint, rayDirection) <= 0.0) return std::nullopt;

    return col;
}

ALPAKA_FN_ACC
OptCollisionPoint getPlaneCollision(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection) {
    // the `time` that it takes for the ray to hit the plane (if we understand the rays direction as its velocity).
    // velocity = distance/time <-> time = distance/velocity from school physics.
    // (We need to negate the position, as with positive velocity, you need a negative position to eventually reach the zero point (aka the
    // plane). Having positive position & positive velocity means that we never hit the plane as we move away from it.)
    double time = -rayPosition.y / rayDirection.y;

    // the ray should not face away from the plane (or equivalently, the ray should not come *from* the plane)
    if (time < 0) return std::nullopt;

    CollisionPoint col;
    col.normal     = glm::dvec3(0, -glm::sign(rayDirection.y), 0);
    col.hitpoint.x = rayPosition.x + rayDirection.x * time;
    col.hitpoint.z = rayPosition.z + rayDirection.z * time;
    col.hitpoint.y = 0;
    return col;
}

/**************************************************************
 *                    Collision Finder
 **************************************************************/

// TODO: remove parameter isTriangul, which is required by RAY-UI
ALPAKA_FN_ACC
OptCollisionPoint findCollisionInElementCoordsWithoutSlopeError(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                                                const model_core::Curvature& __restrict curvature,
                                                                const model_core::Area& __restrict area, const bool isTriangul) {
    // without std::visit there is no exhaustiveness check, so this stands in for one
    static_assert(std::variant_size_v<model_core::Curvature> == 4, "an alternative was added to Curvature -- extend the dispatch below");

    OptCollisionPoint col = std::nullopt;

    if (std::holds_alternative<model_core::FlatCurvature>(curvature)) {
        col = getPlaneCollision(rayPosition, rayDirection);
    } else if (const auto* quadric = std::get_if<model_core::QuadricCurvature>(&curvature)) {
        col = getQuadricCollision(rayPosition, rayDirection, *quadric);
    } else if (const auto* cubic = std::get_if<model_core::CubicCurvature>(&curvature)) {
        col = getCubicCollision(rayPosition, rayDirection, *cubic);
    } else if (const auto* toroid = std::get_if<model_core::ToroidCurvature>(&curvature)) {
        col = getToroidCollision(rayPosition, rayDirection, *toroid, isTriangul);
    } else {
        RAYX_DETAIL_KERNEL_THROW("invalid curvature type!");
        return std::nullopt;
    }

    if (!col) return std::nullopt;

    // the area is applied in the XZ plane.
    if (!inArea(area, col->hitpoint.x, col->hitpoint.z)) { return std::nullopt; }

    // Both rayDirection and col.normal are in element coordinates.
    // The collision normal should point 'outward from the surface', meaning it should oppose the ray's direction.
    // In other words, we want `dot(rayDirection, col.normal) <= 0`.
    // The default normal may oppose the concave part of the overall shape
    // Depending on whether the element is hit on a concave or convex surface,
    // we flip the normal to ensure it points against the ray's direction.
    if (dot(rayDirection, col->normal) > 0.0) { col->normal *= -1.0; }
    return col;
}

// checks whether the ray collides with the given element, and returns a Collision accordingly.
ALPAKA_FN_ACC
OptCollisionPoint findCollisionInElementCoords(const glm::dvec3& __restrict rayPosition, const glm::dvec3& __restrict rayDirection,
                                               const model_core::SurfaceElementGeometry& __restrict geometry, Rng& __restrict rng) {
    auto col = findCollisionInElementCoordsWithoutSlopeError(rayPosition, rayDirection, geometry.curvature, geometry.area, false);

    if (!col) return std::nullopt;

    col->normal = applySlopeError(col->normal, geometry.slopeError, SlopeErrorOrientation::Cartesian, rng);

    return col;
}

namespace {

/// the nearest collision ahead of the ray among all elements, in its element's coordinates, without slope error
ALPAKA_FN_ACC OptCollisionWithElement nearestCollision(glm::dvec3 rayPosition, glm::dvec3 rayDirection,
                                                       const model_core::SurfaceElementGeometry* __restrict geometries,
                                                       const model_core::Transform* __restrict objectTransforms, const int* __restrict objectIds,
                                                       const int numSurfaceElements) {
    // global coordinates of first intersection point of ray among all elements in beamline
    OptCollisionPoint best_col = std::nullopt;

    // the distance the ray has to travel to reach `best_col`.
    auto best_dist = std::numeric_limits<double>::max();

    // best element so far
    auto best_element = 0;

    // move ray slightly forward.
    // -> prevents hitting an element very close to the previous collision.
    // -> prevents self-intersection.
    rayPosition += rayDirection * COLLISION_EPSILON;

    // Find intersection point through all elements
    for (int elementIndex = 0; elementIndex < numSurfaceElements; ++elementIndex) {
        const auto& transform = objectTransforms[objectIds[elementIndex]];
        const auto& geometry  = geometries[elementIndex];

        rayMatrixMult(transform.in, rayPosition, rayDirection);

        const auto current_col = findCollisionInElementCoordsWithoutSlopeError(rayPosition, rayDirection, geometry.curvature, geometry.area, false);
        if (current_col) {
            // calculate distance from ray start to intersection point. doing this in element coordinates is totally fine.
            const auto offset       = current_col->hitpoint - rayPosition;
            const auto current_dist = glm::length(offset);

            // only ahead of the ray: a quadric's or toroid's intersection may lie on the line behind it
            if (glm::dot(offset, rayDirection) > 0.0 && current_dist < best_dist) {
                best_col     = current_col;
                best_dist    = current_dist;
                best_element = elementIndex;
            }
        }

        rayMatrixMult(transform.out, rayPosition, rayDirection);
    }

    if (!best_col) return std::nullopt;
    return CollisionWithElement{.point = *best_col, .elementIndex = best_element};
}

}  // namespace

ALPAKA_FN_ACC
OptCollisionWithElement findCollisionWithElements(const glm::dvec3 rayPosition, const glm::dvec3 rayDirection,
                                                  const model_core::SurfaceElementGeometry* __restrict geometries,
                                                  const model_core::Transform* __restrict objectTransforms, const int* __restrict objectIds,
                                                  const int numSurfaceElements, Rng& __restrict rng) {
    auto col = nearestCollision(rayPosition, rayDirection, geometries, objectTransforms, objectIds, numSurfaceElements);
    if (!col) return std::nullopt;

    // the slope error is drawn only for the element hit, so that a ray draws the same random numbers as in sequential
    // tracing, and no other element's normal is tilted
    col->point.normal = applySlopeError(col->point.normal, geometries[col->elementIndex].slopeError, SlopeErrorOrientation::Cartesian, rng);
    return col;
}

ALPAKA_FN_ACC
bool hitsAnyElement(const glm::dvec3 rayPosition, const glm::dvec3 rayDirection, const model_core::SurfaceElementGeometry* __restrict geometries,
                    const model_core::Transform* __restrict objectTransforms, const int* __restrict objectIds, const int numSurfaceElements) {
    return nearestCollision(rayPosition, rayDirection, geometries, objectTransforms, objectIds, numSurfaceElements).has_value();
}

}  // namespace rayx::detail::kernel
