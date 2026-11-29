#pragma once
// Three linear solvers for the SPD 7-point system of voxel_model.h.
//
//  1. Direct  : reverse Cuthill-McKee ordering + envelope (skyline) Cholesky.
//               Factor once, then any number of right-hand sides cheaply.
//  2. SOR     : successive over-relaxation (Gauss-Seidel for omega = 1).
//               No setup, no extra memory, convergence slows as h shrinks.
//  3. PCG     : conjugate gradients preconditioned with incomplete Cholesky
//               IC(0) (or Jacobi, for comparison).
//
// All three are single-threaded so the comparison measures the algorithms,
// not the parallel implementation.

#include "core/thermal3d/voxel_model.h"

#include <cstddef>
#include <string>
#include <vector>

namespace wb::thermal3d {

struct SolveStats {
    std::string solver;
    bool converged = false;
    int iterations = 0;            // 0 for the direct solver
    double setupSeconds = 0.0;     // ordering + factorisation, or preconditioner
    double solveSeconds = 0.0;     // iterations, or forward/back substitution
    double workingBytes = 0.0;     // solver-owned storage beyond A, b and x
    double finalResidual = 0.0;    // ||b - A x|| / ||b||
    std::vector<double> history;   // relative residual per iteration (iterative)
    std::string note;
};

struct IterativeOptions {
    double tolerance = 1e-8;       // relative residual
    int maxIterations = 200000;
    double maxSeconds = 600.0;     // give up after this much wall time
    double omega = 1.9;            // SOR only
};

// ---- 1. Direct --------------------------------------------------------------
class EnvelopeCholesky {
public:
    // Computes the RCM ordering and the envelope size without factorising, so a
    // caller can decide whether the factor fits in memory.
    explicit EnvelopeCholesky(const LinearSystem& sys);
    double factorBytes() const { return 8.0 * static_cast<double>(envelopeSize_); }
    std::size_t bandwidth() const { return bandwidth_; }
    void factor(const LinearSystem& sys);
    void solve(const std::vector<double>& b, std::vector<double>& x) const;

private:
    std::vector<int> perm_;    // new -> old
    std::vector<int> iperm_;   // old -> new
    std::vector<std::size_t> rowStart_; // offset of row i in values_
    std::vector<int> first_;   // first column of row i (new numbering)
    std::vector<double> values_;
    std::size_t envelopeSize_ = 0;
    std::size_t bandwidth_ = 0;
};

SolveStats solveDirect(const LinearSystem& sys, std::vector<double>& x, double memoryLimitBytes = 4e9);

// ---- 2. SOR -----------------------------------------------------------------
SolveStats solveSOR(const LinearSystem& sys, std::vector<double>& x, const IterativeOptions& opt);

// ---- 3. PCG -----------------------------------------------------------------
enum class Preconditioner { Jacobi, IncompleteCholesky };
SolveStats solvePCG(const LinearSystem& sys, std::vector<double>& x, const IterativeOptions& opt,
                    Preconditioner pc = Preconditioner::IncompleteCholesky);

// ---- Nonlinear (radiation) driver ---------------------------------------------
enum class SolverKind { Direct, SOR, PCG };
struct NonlinearStats {
    SolverKind kind = SolverKind::PCG;
    int outerIterations = 0;
    int innerIterations = 0;       // summed over outer iterations
    double seconds = 0.0;          // total wall time incl. re-assembly
    double maxChange = 0.0;        // last outer update, max |dT| [K]
    bool converged = false;
    std::vector<double> outerChange; // max |dT| per outer iteration
};
// Picard iteration on the radiation film coefficient; each outer step solves
// the re-linearised system starting from the previous temperature field.
NonlinearStats solveNonlinear(const Grid& grid, const Loads& loads, SolverKind kind, std::vector<double>& T,
                              const IterativeOptions& opt, double outerTolerance = 1e-4, int maxOuter = 100);

const char* name(SolverKind kind);

} // namespace wb::thermal3d
