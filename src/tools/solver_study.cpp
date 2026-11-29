// Solver comparison study for the 3-D thermal model (assignment extension).
//
// Runs the same steady thermal problem with three solvers - direct envelope
// Cholesky, SOR and IC(0)-preconditioned conjugate gradients - on
//   A) a 20 mm aluminium cube (the original object),
//   B) a 40 mm plate-fin heat sink (more complex 3-D geometry),
//   C) the heat sink with radiation (nonlinear),
//   D) the heat sink with many load cases on one matrix (chip placement sweep),
// and writes CSV tables and temperature fields to the output directory.
//
// Usage: solver_study <out_dir> [--quick]

#include "core/system/system_info.h"
#include "core/thermal3d/solvers.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

using namespace wb::thermal3d;
namespace fs = std::filesystem;

namespace {

struct Case {
    std::string object;
    double h;
    Grid grid;
};

Grid heatSink(double h) { return makeFinnedHeatSink(0.040, 0.0048, 7, 0.0016, 0.016, h); }
Grid cube(double h) { return makeCube(0.020, h); }

double maxOf(const std::vector<double>& v) { return *std::max_element(v.begin(), v.end()); }
double maxDiff(const std::vector<double>& a, const std::vector<double>& b) {
    double m = 0.0;
    for (std::size_t i = 0; i < a.size(); ++i) m = std::max(m, std::fabs(a[i] - b[i]));
    return m;
}

void writeField(const fs::path& file, const Grid& g, const LinearSystem& sys, const std::vector<double>& T) {
    std::ofstream out(file);
    out << "# nx=" << g.nx << " ny=" << g.ny << " nz=" << g.nz << " h_m=" << g.h << "\n";
    out << "i,j,k,T_C\n" << std::setprecision(7);
    for (std::size_t u = 0; u < sys.size(); ++u) {
        const std::size_t c = sys.cellOf[u];
        out << c % g.nx << ',' << (c / g.nx) % g.ny << ',' << c / (static_cast<std::size_t>(g.nx) * g.ny) << ','
            << T[u] << '\n';
    }
}

void writeHistory(const fs::path& file, const std::string& label, const std::vector<double>& h, int stride) {
    const bool fresh = !fs::exists(file);
    std::ofstream out(file, std::ios::app);
    if (fresh) out << "solver,iteration,relative_residual\n";
    for (std::size_t i = 0; i < h.size(); ++i) out << label << ',' << (i + 1) * static_cast<std::size_t>(stride) << ',' << h[i] << '\n';
}

// Best of 'repeats' runs (wall time), to damp timer noise on small meshes.
template <class F>
SolveStats best(int repeats, F run, std::vector<double>& x) {
    SolveStats keep;
    double bestT = 1e300;
    for (int r = 0; r < repeats; ++r) {
        std::vector<double> trial;
        SolveStats s = run(trial);
        const double t = s.setupSeconds + s.solveSeconds;
        if (t < bestT) { bestT = t; keep = s; x = trial; }
        if (t > 2.0) break; // long runs are not timer-noise limited
    }
    return keep;
}

double sorOmegaFor(double h, const Grid&) {
    // Tuned on the heat-sink meshes (see sor_omega.csv). The optimum is very
    // close to 2 because the system is nearly singular (Biot number ~ 1e-4:
    // aluminium conducts far better than air removes heat), and 2 - omega
    // roughly halves with each halving of h.
    if (h > 1.5e-3) return 1.975;
    if (h > 0.7e-3) return 1.99;
    if (h > 0.3e-3) return 1.995;
    return 1.998;
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2) { std::cerr << "usage: solver_study <out_dir> [--quick]\n"; return 2; }
    const fs::path outDir = argv[1];
    const bool quick = argc > 2 && std::string(argv[2]) == "--quick";
    fs::create_directories(outDir);
    for (const char* f : {"histories.csv"}) fs::remove(outDir / f);

    {
        const auto info = wb::sys::querySystemInfo();
        std::ofstream s(outDir / "system.txt");
        s << "cpu: " << info.cpuModel << "\nlogical_cores: " << info.logicalCpus
          << "\nram_gb: " << static_cast<double>(info.totalRamBytes) / 1e9 << "\ncompiler: " << info.compiler
          << "\nbuild: " << info.buildType << " " << info.buildFlags << "\nthreads_used: 1\n";
    }

    Loads forced; // aluminium, h_c = 50 W/m^2K, 15 W through a 12 x 12 mm chip
    IterativeOptions opt;
    opt.tolerance = 1e-8;
    opt.maxSeconds = quick ? 20.0 : 300.0;

    // ---------------------------------------------------------------- A + B
    std::vector<Case> cases;
    for (double h : {2.0e-3, 1.0e-3, 0.5e-3, 0.25e-3}) cases.push_back({"cube", h, cube(h)});
    for (double h : {1.6e-3, 0.8e-3, 0.4e-3, 0.2e-3}) cases.push_back({"heatsink", h, heatSink(h)});
    if (quick) cases.erase(std::remove_if(cases.begin(), cases.end(), [](const Case& c) { return c.h < 0.4e-3; }), cases.end());

    std::ofstream tab(outDir / "linear_runs.csv");
    tab << "object,h_mm,unknowns,nonzeros,solver,converged,iterations,setup_s,solve_s,total_s,working_MB,"
           "rel_residual,Tmax_C,max_diff_vs_ref_K,heat_out_W,energy_error_pct,note\n";
    tab << std::setprecision(6);
    for (const Case& c : cases) {
        const LinearSystem sys = assemble(c.grid, forced);
        const std::size_t n = sys.size();
        const int repeats = n < 100000 ? 3 : 1;
        std::cout << c.object << " h=" << c.h * 1e3 << " mm  n=" << n << std::endl;

        std::vector<double> xd, xs, xp, xj;
        SolveStats sd = best(repeats, [&](std::vector<double>& x) { return solveDirect(sys, x, 3.0e9); }, xd);
        IterativeOptions so = opt;
        so.omega = sorOmegaFor(c.h, c.grid);
        SolveStats ss = best(repeats, [&](std::vector<double>& x) { return solveSOR(sys, x, so); }, xs);
        SolveStats sp = best(repeats, [&](std::vector<double>& x) { return solvePCG(sys, x, opt); }, xp);
        SolveStats sj = best(repeats, [&](std::vector<double>& x) { return solvePCG(sys, x, opt, Preconditioner::Jacobi); }, xj);
        ss.note += (ss.note.empty() ? "" : "; ") + std::string("omega=") + std::to_string(so.omega).substr(0, 5);

        const std::vector<double>& ref = sd.converged ? xd : xp;
        auto row = [&](const SolveStats& s, const std::vector<double>& x) {
            const bool have = !x.empty();
            const double q = have ? heatOut(c.grid, forced, sys, x) : 0.0;
            tab << c.object << ',' << c.h * 1e3 << ',' << n << ',' << sys.nonZeros() << ",\"" << s.solver << "\","
                << (s.converged ? 1 : 0) << ',' << s.iterations << ',' << s.setupSeconds << ',' << s.solveSeconds << ','
                << s.setupSeconds + s.solveSeconds << ',' << s.workingBytes / 1e6 << ',' << (have ? s.finalResidual : 0.0) << ','
                << (have ? maxOf(x) : 0.0) << ',' << (have ? maxDiff(x, ref) : 0.0) << ',' << q << ','
                << (have ? 100.0 * (q - forced.power) / forced.power : 0.0) << ",\"" << s.note << "\"\n";
            std::cout << "   " << std::left << std::setw(34) << s.solver << std::right << " it=" << std::setw(6) << s.iterations
                      << " t=" << std::setw(10) << s.setupSeconds + s.solveSeconds << " s  " << s.note << std::endl;
        };
        row(sd, xd);
        row(ss, xs);
        row(sp, xp);
        row(sj, xj);
        tab.flush();

        if ((c.object == "heatsink" && std::fabs(c.h - 0.4e-3) < 1e-9) || (c.object == "cube" && std::fabs(c.h - 0.5e-3) < 1e-9)) {
            writeField(outDir / ("field_" + c.object + "_linear.csv"), c.grid, sys, xp);
            const std::string tag = c.object + "_h" + std::to_string(static_cast<int>(std::lround(c.h * 1e4))) ;
            writeHistory(outDir / "histories.csv", tag + "_SOR", ss.history, 5);
            writeHistory(outDir / "histories.csv", tag + "_PCG-IC0", sp.history, 1);
            writeHistory(outDir / "histories.csv", tag + "_PCG-Jacobi", sj.history, 1);
            IterativeOptions gs = opt;
            gs.omega = 1.0;
            gs.maxSeconds = 30.0;
            std::vector<double> xg;
            SolveStats sg = solveSOR(sys, xg, gs);
            writeHistory(outDir / "histories.csv", tag + "_Gauss-Seidel", sg.history, 5);
        }
    }

    // ---------------------------------------------------------------- SOR omega
    {
        std::ofstream om(outDir / "sor_omega.csv");
        om << "object,h_mm,omega,iterations,converged,seconds\n";
        for (double h : {1.6e-3, 0.8e-3, 0.4e-3}) {
            const Grid g = heatSink(h);
            const LinearSystem sys = assemble(g, forced);
            for (double w : {1.0, 1.5, 1.8, 1.9, 1.95, 1.975, 1.99, 1.995, 1.998}) {
                IterativeOptions o = opt;
                o.omega = w;
                o.maxSeconds = quick ? 5.0 : 30.0;
                std::vector<double> x;
                SolveStats s = solveSOR(sys, x, o);
                om << "heatsink," << h * 1e3 << ',' << w << ',' << s.iterations << ',' << (s.converged ? 1 : 0) << ','
                   << s.solveSeconds << '\n';
            }
            std::cout << "omega sweep h=" << h * 1e3 << " done" << std::endl;
        }
    }

    // ---------------------------------------------------------------- C nonlinear
    {
        Loads natural = forced;
        natural.filmCoefficient = 8.0; // still air
        natural.emissivity = 0.85;     // black anodised
        natural.power = 8.0;
        Loads noRad = natural;
        noRad.emissivity = 0.0;
        std::ofstream nl(outDir / "nonlinear_runs.csv");
        nl << "object,h_mm,unknowns,solver,converged,outer_iterations,inner_iterations,total_s,Tmax_C,"
              "Tmax_without_radiation_C,heat_out_W,max_diff_vs_direct_K\n" << std::setprecision(6);
        std::ofstream oc(outDir / "nonlinear_outer.csv");
        oc << "h_mm,solver,outer_iteration,max_change_K\n";
        for (double h : {0.8e-3, 0.4e-3}) {
            const Grid g = heatSink(h);
            std::vector<double> tRef;
            std::vector<double> tLin;
            {
                LinearSystem s0 = assemble(g, noRad);
                solvePCG(s0, tLin, opt);
            }
            for (SolverKind k : {SolverKind::Direct, SolverKind::SOR, SolverKind::PCG}) {
                if (k == SolverKind::Direct && h < 0.5e-3) continue; // factor ~2.6 GB, re-done every outer step
                IterativeOptions o = opt;
                o.omega = sorOmegaFor(h, g);
                std::vector<double> T;
                NonlinearStats ns = solveNonlinear(g, natural, k, T, o);
                if (k == SolverKind::Direct || tRef.empty()) tRef = T;
                const LinearSystem s = assemble(g, natural, T);
                nl << "heatsink," << h * 1e3 << ',' << s.size() << ',' << name(k) << ',' << (ns.converged ? 1 : 0) << ','
                   << ns.outerIterations << ',' << ns.innerIterations << ',' << ns.seconds << ',' << maxOf(T) << ','
                   << maxOf(tLin) << ',' << heatOut(g, natural, s, T) << ',' << maxDiff(T, tRef) << '\n';
                for (std::size_t i = 0; i < ns.outerChange.size(); ++i)
                    oc << h * 1e3 << ',' << name(k) << ',' << i + 1 << ',' << ns.outerChange[i] << '\n';
                std::cout << "nonlinear h=" << h * 1e3 << " " << name(k) << " outer=" << ns.outerIterations
                          << " inner=" << ns.innerIterations << " t=" << ns.seconds << std::endl;
                if (k == SolverKind::PCG && std::fabs(h - 0.4e-3) < 1e-9)
                    writeField(outDir / "field_heatsink_radiation.csv", g, s, T);
            }
        }
    }

    // ---------------------------------------------------------------- D many load cases
    {
        const double h = 0.8e-3;
        const Grid g = heatSink(h);
        std::ofstream mr(outDir / "multi_rhs.csv");
        mr << "solver,load_cases,cumulative_s\n" << std::setprecision(6);
        std::vector<Loads> placements;
        for (int a = 0; a < 5; ++a)
            for (int b = 0; b < 5; ++b) {
                Loads L = forced;
                L.footprintX = 0.008 + 0.006 * a;
                L.footprintY = 0.008 + 0.006 * b;
                placements.push_back(L);
            }
        std::ofstream pl(outDir / "placement_Tmax.csv");
        pl << "x_mm,y_mm,Tmax_C\n";
        // Direct: factor once (the matrix does not depend on where the chip is).
        auto t0 = std::chrono::steady_clock::now();
        const LinearSystem base = assemble(g, placements[0]);
        EnvelopeCholesky chol(base);
        chol.factor(base);
        double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        mr << "Direct,0," << t << '\n';
        for (std::size_t i = 0; i < placements.size(); ++i) {
            auto t1 = std::chrono::steady_clock::now();
            const LinearSystem s = assemble(g, placements[i]);
            std::vector<double> x;
            chol.solve(s.rhs, x);
            t += std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
            mr << "Direct," << i + 1 << ',' << t << '\n';
            pl << placements[i].footprintX * 1e3 << ',' << placements[i].footprintY * 1e3 << ',' << maxOf(x) << '\n';
        }
        for (SolverKind k : {SolverKind::SOR, SolverKind::PCG}) {
            double tk = 0.0;
            mr << name(k) << ",0,0\n";
            for (std::size_t i = 0; i < placements.size(); ++i) {
                auto t1 = std::chrono::steady_clock::now();
                const LinearSystem s = assemble(g, placements[i]);
                std::vector<double> x;
                IterativeOptions o = opt;
                o.omega = sorOmegaFor(h, g);
                if (k == SolverKind::SOR) solveSOR(s, x, o); else solvePCG(s, x, o);
                tk += std::chrono::duration<double>(std::chrono::steady_clock::now() - t1).count();
                mr << name(k) << ',' << i + 1 << ',' << tk << '\n';
            }
        }
        std::cout << "multi-rhs done" << std::endl;
    }
    std::cout << "wrote " << outDir << std::endl;
    return 0;
}
