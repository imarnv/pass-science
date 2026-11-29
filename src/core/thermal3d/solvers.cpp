#include "core/thermal3d/solvers.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <deque>
#include <numeric>
#include <stdexcept>

namespace wb::thermal3d {

namespace {
using Clock = std::chrono::steady_clock;
double secondsSince(Clock::time_point t0) {
    return std::chrono::duration<double>(Clock::now() - t0).count();
}
double dot(const std::vector<double>& a, const std::vector<double>& b) {
    double s = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) s += a[i] * b[i];
    return s;
}
double norm(const std::vector<double>& a) { return std::sqrt(dot(a, a)); }
} // namespace

// ============================================================================
// 1. Direct: RCM + envelope Cholesky
// ============================================================================
EnvelopeCholesky::EnvelopeCholesky(const LinearSystem& sys) {
    const int n = static_cast<int>(sys.size());
    std::vector<int> degree(static_cast<std::size_t>(n), 0);
    for (int u = 0; u < n; ++u)
        for (int c : sys.nbr[static_cast<std::size_t>(u)]) degree[static_cast<std::size_t>(u)] += c >= 0 ? 1 : 0;

    // Reverse Cuthill-McKee, one BFS per connected component, each started
    // from a pseudo-peripheral node (two BFS sweeps from a minimum-degree node).
    std::vector<int> order;
    order.reserve(static_cast<std::size_t>(n));
    std::vector<char> visited(static_cast<std::size_t>(n), 0);
    std::vector<int> level(static_cast<std::size_t>(n), -1);
    auto farthest = [&](int start) {
        std::fill(level.begin(), level.end(), -1);
        std::deque<int> q{start};
        level[static_cast<std::size_t>(start)] = 0;
        int last = start;
        while (!q.empty()) {
            const int u = q.front();
            q.pop_front();
            if (level[static_cast<std::size_t>(u)] > level[static_cast<std::size_t>(last)] ||
                (level[static_cast<std::size_t>(u)] == level[static_cast<std::size_t>(last)] &&
                 degree[static_cast<std::size_t>(u)] < degree[static_cast<std::size_t>(last)]))
                last = u;
            for (int v : sys.nbr[static_cast<std::size_t>(u)])
                if (v >= 0 && level[static_cast<std::size_t>(v)] < 0) {
                    level[static_cast<std::size_t>(v)] = level[static_cast<std::size_t>(u)] + 1;
                    q.push_back(v);
                }
        }
        return last;
    };
    for (int seed = 0; seed < n; ++seed) {
        if (visited[static_cast<std::size_t>(seed)]) continue;
        int start = farthest(farthest(seed));
        std::deque<int> q{start};
        visited[static_cast<std::size_t>(start)] = 1;
        while (!q.empty()) {
            const int u = q.front();
            q.pop_front();
            order.push_back(u);
            std::vector<int> next;
            for (int v : sys.nbr[static_cast<std::size_t>(u)])
                if (v >= 0 && !visited[static_cast<std::size_t>(v)]) {
                    visited[static_cast<std::size_t>(v)] = 1;
                    next.push_back(v);
                }
            std::sort(next.begin(), next.end(), [&](int a, int b) {
                return degree[static_cast<std::size_t>(a)] < degree[static_cast<std::size_t>(b)];
            });
            for (int v : next) q.push_back(v);
        }
    }
    std::reverse(order.begin(), order.end());
    perm_ = order;
    iperm_.assign(static_cast<std::size_t>(n), 0);
    for (int i = 0; i < n; ++i) iperm_[static_cast<std::size_t>(perm_[static_cast<std::size_t>(i)])] = i;

    first_.assign(static_cast<std::size_t>(n), 0);
    rowStart_.assign(static_cast<std::size_t>(n) + 1, 0);
    for (int i = 0; i < n; ++i) {
        int f = i;
        for (int c : sys.nbr[static_cast<std::size_t>(perm_[static_cast<std::size_t>(i)])])
            if (c >= 0) f = std::min(f, iperm_[static_cast<std::size_t>(c)]);
        first_[static_cast<std::size_t>(i)] = f;
        bandwidth_ = std::max(bandwidth_, static_cast<std::size_t>(i - f));
        rowStart_[static_cast<std::size_t>(i) + 1] = rowStart_[static_cast<std::size_t>(i)] + static_cast<std::size_t>(i - f + 1);
    }
    envelopeSize_ = rowStart_.back();
}

void EnvelopeCholesky::factor(const LinearSystem& sys) {
    const int n = static_cast<int>(sys.size());
    values_.assign(envelopeSize_, 0.0);
    // Scatter A (lower triangle, new numbering) into the envelope.
    for (int i = 0; i < n; ++i) {
        const std::size_t old = static_cast<std::size_t>(perm_[static_cast<std::size_t>(i)]);
        const std::size_t base = rowStart_[static_cast<std::size_t>(i)];
        const int f = first_[static_cast<std::size_t>(i)];
        values_[base + static_cast<std::size_t>(i - f)] = sys.diag[old];
        for (int k = 0; k < 6; ++k) {
            const int c = sys.nbr[old][static_cast<std::size_t>(k)];
            if (c < 0) continue;
            const int j = iperm_[static_cast<std::size_t>(c)];
            if (j < i) values_[base + static_cast<std::size_t>(j - f)] = sys.coef[old][static_cast<std::size_t>(k)];
        }
    }
    // Row-oriented envelope Cholesky (Jennings): L L^T = A.
    for (int i = 0; i < n; ++i) {
        const int fi = first_[static_cast<std::size_t>(i)];
        double* li = &values_[rowStart_[static_cast<std::size_t>(i)]] - fi; // li[j] = L(i,j)
        for (int j = fi; j < i; ++j) {
            const int fj = first_[static_cast<std::size_t>(j)];
            const double* lj = &values_[rowStart_[static_cast<std::size_t>(j)]] - fj;
            double s = li[j];
            for (int k = std::max(fi, fj); k < j; ++k) s -= li[k] * lj[k];
            li[j] = s / lj[j];
        }
        double d = li[i];
        for (int k = fi; k < i; ++k) d -= li[k] * li[k];
        if (!(d > 0.0)) throw std::runtime_error("matrix is not positive definite");
        li[i] = std::sqrt(d);
    }
}

void EnvelopeCholesky::solve(const std::vector<double>& b, std::vector<double>& x) const {
    const int n = static_cast<int>(perm_.size());
    std::vector<double> y(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) y[static_cast<std::size_t>(i)] = b[static_cast<std::size_t>(perm_[static_cast<std::size_t>(i)])];
    for (int i = 0; i < n; ++i) { // L y = b
        const int fi = first_[static_cast<std::size_t>(i)];
        const double* li = &values_[rowStart_[static_cast<std::size_t>(i)]] - fi;
        double s = y[static_cast<std::size_t>(i)];
        for (int k = fi; k < i; ++k) s -= li[k] * y[static_cast<std::size_t>(k)];
        y[static_cast<std::size_t>(i)] = s / li[i];
    }
    for (int i = n - 1; i >= 0; --i) { // L^T z = y (column sweep)
        const int fi = first_[static_cast<std::size_t>(i)];
        const double* li = &values_[rowStart_[static_cast<std::size_t>(i)]] - fi;
        y[static_cast<std::size_t>(i)] /= li[i];
        const double yi = y[static_cast<std::size_t>(i)];
        for (int k = fi; k < i; ++k) y[static_cast<std::size_t>(k)] -= li[k] * yi;
    }
    x.resize(static_cast<std::size_t>(n));
    for (int i = 0; i < n; ++i) x[static_cast<std::size_t>(perm_[static_cast<std::size_t>(i)])] = y[static_cast<std::size_t>(i)];
}

SolveStats solveDirect(const LinearSystem& sys, std::vector<double>& x, double memoryLimitBytes) {
    SolveStats st;
    st.solver = "Direct (RCM + envelope Cholesky)";
    auto t0 = Clock::now();
    EnvelopeCholesky chol(sys);
    st.workingBytes = chol.factorBytes();
    if (st.workingBytes > memoryLimitBytes) {
        st.setupSeconds = secondsSince(t0);
        st.note = "skipped: factor would need " + std::to_string(static_cast<long long>(st.workingBytes / 1e6)) + " MB";
        return st;
    }
    chol.factor(sys);
    st.setupSeconds = secondsSince(t0);
    auto t1 = Clock::now();
    chol.solve(sys.rhs, x);
    st.solveSeconds = secondsSince(t1);
    st.finalResidual = relativeResidual(sys, x);
    st.converged = true;
    st.note = "bandwidth " + std::to_string(chol.bandwidth());
    return st;
}

// ============================================================================
// 2. SOR
// ============================================================================
SolveStats solveSOR(const LinearSystem& sys, std::vector<double>& x, const IterativeOptions& opt) {
    SolveStats st;
    st.solver = opt.omega == 1.0 ? "Gauss-Seidel" : "SOR";
    const std::size_t n = sys.size();
    if (x.size() != n) x.assign(n, 0.0);
    const double bnorm = norm(sys.rhs);
    auto t0 = Clock::now();
    std::vector<double> r(n);
    const int checkEvery = 5; // a residual costs one extra mat-vec
    for (int it = 1; it <= opt.maxIterations; ++it) {
        for (std::size_t u = 0; u < n; ++u) {
            double s = sys.rhs[u];
            for (int f = 0; f < 6; ++f) {
                const int c = sys.nbr[u][static_cast<std::size_t>(f)];
                if (c >= 0) s -= sys.coef[u][static_cast<std::size_t>(f)] * x[static_cast<std::size_t>(c)];
            }
            x[u] += opt.omega * (s / sys.diag[u] - x[u]);
        }
        st.iterations = it;
        if (it % checkEvery == 0) {
            multiply(sys, x, r);
            double rr = 0.0;
            for (std::size_t u = 0; u < n; ++u) rr += (sys.rhs[u] - r[u]) * (sys.rhs[u] - r[u]);
            const double rel = std::sqrt(rr) / bnorm;
            st.history.push_back(rel);
            if (rel < opt.tolerance) { st.converged = true; break; }
            if (!std::isfinite(rel)) { st.note = "diverged"; break; }
            if (secondsSince(t0) > opt.maxSeconds) { st.note = "stopped at time limit"; break; }
        }
    }
    st.solveSeconds = secondsSince(t0);
    st.finalResidual = relativeResidual(sys, x);
    st.workingBytes = 0.0; // updates x in place
    return st;
}

// ============================================================================
// 3. PCG
// ============================================================================
SolveStats solvePCG(const LinearSystem& sys, std::vector<double>& x, const IterativeOptions& opt, Preconditioner pc) {
    SolveStats st;
    st.solver = pc == Preconditioner::IncompleteCholesky ? "PCG + IC(0)" : "PCG + Jacobi";
    const std::size_t n = sys.size();
    if (x.size() != n) x.assign(n, 0.0);
    auto t0 = Clock::now();

    // IC(0) for a 7-point stencil in natural order: M = (D + L) D^-1 (D + L)^T
    // with D_u = a_uu - sum over lower neighbours v of a_uv^2 / D_v.
    std::vector<double> d(n);
    if (pc == Preconditioner::IncompleteCholesky) {
        for (std::size_t u = 0; u < n; ++u) {
            double s = sys.diag[u];
            for (int f = 0; f < 6; ++f) {
                const int c = sys.nbr[u][static_cast<std::size_t>(f)];
                if (c >= 0 && static_cast<std::size_t>(c) < u) {
                    const double a = sys.coef[u][static_cast<std::size_t>(f)];
                    s -= a * a / d[static_cast<std::size_t>(c)];
                }
            }
            d[u] = s;
        }
    } else {
        d = sys.diag;
    }
    st.setupSeconds = secondsSince(t0);
    std::vector<double> w(n);
    auto apply = [&](const std::vector<double>& r, std::vector<double>& z) {
        if (pc == Preconditioner::Jacobi) {
            for (std::size_t u = 0; u < n; ++u) z[u] = r[u] / d[u];
            return;
        }
        for (std::size_t u = 0; u < n; ++u) { // (D + L) w = r
            double s = r[u];
            for (int f = 0; f < 6; ++f) {
                const int c = sys.nbr[u][static_cast<std::size_t>(f)];
                if (c >= 0 && static_cast<std::size_t>(c) < u) s -= sys.coef[u][static_cast<std::size_t>(f)] * w[static_cast<std::size_t>(c)];
            }
            w[u] = s / d[u];
        }
        for (std::size_t uu = n; uu-- > 0;) { // (D + L^T) z = D w
            double s = d[uu] * w[uu];
            for (int f = 0; f < 6; ++f) {
                const int c = sys.nbr[uu][static_cast<std::size_t>(f)];
                if (c >= 0 && static_cast<std::size_t>(c) > uu) s -= sys.coef[uu][static_cast<std::size_t>(f)] * z[static_cast<std::size_t>(c)];
            }
            z[uu] = s / d[uu];
        }
    };

    auto t1 = Clock::now();
    std::vector<double> r(n), z(n), p(n), q(n);
    multiply(sys, x, q);
    for (std::size_t u = 0; u < n; ++u) r[u] = sys.rhs[u] - q[u];
    const double bnorm = norm(sys.rhs);
    apply(r, z);
    p = z;
    double rz = dot(r, z);
    for (int it = 1; it <= opt.maxIterations; ++it) {
        multiply(sys, p, q);
        const double alpha = rz / dot(p, q);
        for (std::size_t u = 0; u < n; ++u) { x[u] += alpha * p[u]; r[u] -= alpha * q[u]; }
        const double rel = norm(r) / bnorm;
        st.history.push_back(rel);
        st.iterations = it;
        if (rel < opt.tolerance) { st.converged = true; break; }
        if (secondsSince(t1) > opt.maxSeconds) { st.note = "stopped at time limit"; break; }
        apply(r, z);
        const double rzNew = dot(r, z);
        const double beta = rzNew / rz;
        rz = rzNew;
        for (std::size_t u = 0; u < n; ++u) p[u] = z[u] + beta * p[u];
    }
    st.solveSeconds = secondsSince(t1);
    st.finalResidual = relativeResidual(sys, x);
    st.workingBytes = 8.0 * static_cast<double>(n) * (pc == Preconditioner::IncompleteCholesky ? 6 : 5);
    return st;
}

// ============================================================================
// Nonlinear driver
// ============================================================================
const char* name(SolverKind kind) {
    switch (kind) {
    case SolverKind::Direct: return "Direct";
    case SolverKind::SOR: return "SOR";
    case SolverKind::PCG: return "PCG";
    }
    return "?";
}

NonlinearStats solveNonlinear(const Grid& grid, const Loads& loads, SolverKind kind, std::vector<double>& T,
                              const IterativeOptions& opt, double outerTolerance, int maxOuter) {
    NonlinearStats ns;
    ns.kind = kind;
    auto t0 = Clock::now();
    LinearSystem sys = assemble(grid, loads);
    T.assign(sys.size(), loads.ambient);
    // Inner tolerance only needs to be well below the outer one.
    IterativeOptions inner = opt;
    for (int outer = 1; outer <= maxOuter; ++outer) {
        sys = assemble(grid, loads, T);
        std::vector<double> next = T; // warm start for the iterative solvers
        if (kind == SolverKind::Direct) {
            SolveStats s = solveDirect(sys, next);
            if (!s.converged) throw std::runtime_error(s.note);
        } else if (kind == SolverKind::SOR) {
            ns.innerIterations += solveSOR(sys, next, inner).iterations;
        } else {
            ns.innerIterations += solvePCG(sys, next, inner).iterations;
        }
        double change = 0.0;
        for (std::size_t u = 0; u < T.size(); ++u) change = std::max(change, std::fabs(next[u] - T[u]));
        T.swap(next);
        ns.outerIterations = outer;
        ns.maxChange = change;
        ns.outerChange.push_back(change);
        if (change < outerTolerance) { ns.converged = true; break; }
    }
    ns.seconds = secondsSince(t0);
    return ns;
}

} // namespace wb::thermal3d
