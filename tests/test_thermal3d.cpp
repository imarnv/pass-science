#include "core/thermal3d/solvers.h"
#include "test_framework.h"

#include <algorithm>
#include <cmath>

using namespace wb::thermal3d;

namespace {
double maxDiff(const std::vector<double>& a, const std::vector<double>& b) {
    double m = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) m = std::max(m, std::fabs(a[i] - b[i]));
    return m;
}
} // namespace

TEST_CASE("thermal3d: heat sink grid has the designed solid volume") {
    const Grid g = makeFinnedHeatSink(0.040, 0.0048, 7, 0.0016, 0.016, 0.8e-3);
    std::size_t solid = 0;
    for (auto s : g.solid) solid += s;
    // base 40 x 40 x 4.8 mm^3 + 7 fins 1.6 x 40 x 16 mm^3, cell 0.8^3 mm^3
    CHECK_NEAR(static_cast<double>(solid) * 0.512, 7680.0 + 7168.0, 1e-6);
}

TEST_CASE("thermal3d: uniform temperature is an exact solution with no heat input") {
    Loads L;
    L.power = 0.0;
    L.fixedBottomTemperature = 25.0; // equal to ambient
    const Grid g = makeCube(0.004, 1e-3);
    const LinearSystem s = assemble(g, L);
    std::vector<double> x;
    solveDirect(s, x);
    for (double t : x) CHECK_NEAR(t, 25.0, 1e-10);
}

TEST_CASE("thermal3d: 2-cell bar matches a hand-calculated resistance network") {
    // Two 1 mm cells stacked in z, chip covers the bottom face of the lower one.
    // Lower cell: 4 side faces exposed; upper cell: 4 sides + top exposed.
    Grid g;
    g.nx = g.ny = 1; g.nz = 2; g.h = 1e-3; g.solid = {1, 1};
    Loads L;
    L.footprintSide = 0.002;
    L.power = 0.1;
    const LinearSystem s = assemble(g, L);
    std::vector<double> x;
    solveDirect(s, x);
    const double A = 1e-6, k = 200.0, hc = 50.0;
    const double gf = 1.0 / (0.5e-3 / (k * A) + 1.0 / (hc * A)); // one exposed face
    const double gi = k * A / 1e-3;
    // [4gf+gi, -gi; -gi, 5gf+gi] [t1; t2] = [P + 4gf Ta; 5gf Ta] with t = T - Ta
    const double a11 = 4 * gf + gi, a22 = 5 * gf + gi, det = a11 * a22 - gi * gi;
    const double t1 = (a22 * 0.1) / det, t2 = (gi * 0.1) / det;
    CHECK_NEAR(x[0], 25.0 + t1, 1e-9);
    CHECK_NEAR(x[1], 25.0 + t2, 1e-9);
}

TEST_CASE("thermal3d: all three solvers agree and conserve energy on the heat sink") {
    const Grid g = makeFinnedHeatSink(0.040, 0.0048, 7, 0.0016, 0.016, 1.6e-3);
    Loads L;
    const LinearSystem s = assemble(g, L);
    std::vector<double> xd, xs, xp;
    IterativeOptions o;
    o.tolerance = 1e-11;
    o.omega = 1.8;
    CHECK(solveDirect(s, xd).converged);
    CHECK(solveSOR(s, xs, o).converged);
    CHECK(solvePCG(s, xp, o).converged);
    CHECK(maxDiff(xd, xs) < 1e-6);
    CHECK(maxDiff(xd, xp) < 1e-6);
    CHECK_NEAR(heatOut(g, L, s, xd), L.power, 1e-8);
}

TEST_CASE("thermal3d: radiation lowers the peak temperature and still balances energy") {
    const Grid g = makeFinnedHeatSink(0.040, 0.0048, 7, 0.0016, 0.016, 1.6e-3);
    Loads L;
    L.filmCoefficient = 8.0;
    L.power = 8.0;
    IterativeOptions o;
    std::vector<double> lin, rad;
    solvePCG(assemble(g, L), lin, o);
    L.emissivity = 0.85;
    const NonlinearStats ns = solveNonlinear(g, L, SolverKind::PCG, rad, o, 1e-6);
    CHECK(ns.converged);
    CHECK(*std::max_element(rad.begin(), rad.end()) < *std::max_element(lin.begin(), lin.end()));
    CHECK_NEAR(heatOut(g, L, assemble(g, L, rad), rad), 8.0, 1e-3);
}
