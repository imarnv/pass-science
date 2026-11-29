# Three solvers, one thermal problem: a cube and a finned heat sink

*Assignment extension, second round · Arnav Mehta · Reg. no. RA2311056010137 · 29 November 2026*

> **In one paragraph.** I solved the same steady 3-D thermal problem with three solvers I wrote in C++:
> a **direct** solver (Cholesky factorisation), a **stationary iterative** solver (SOR) and a
> **Krylov** solver (conjugate gradients with an incomplete-Cholesky preconditioner, PCG). I ran them
> first on a 20 mm aluminium cube and then on a 40 mm, seven-fin aluminium heat sink. Every solver returns the same
> temperature field to within 10⁻⁶ K, so the cube alone cannot separate them. What separates them is
> cost: time, memory, and how that cost grows when the geometry becomes thin-walled and the mesh is
> refined. Overall, **PCG is the best general choice**. The **direct solver wins** only on small
> meshes and when one matrix is solved for many load cases. **SOR** is only worth using when memory
> is the hard limit. The detailed verdict is in Section 8.

## 1. What changed since the first round

In the first round I solved a 1-D conducting rod with a tridiagonal (Thomas) solver. That problem is too easy to
compare solvers on: every reasonable method solves a tridiagonal system in O(N). For this round I moved
to a real 3-D model, kept everything in C++ as before, and set up two objects:

1. **Object 1, the cube** (as the brief asks): a 20 × 20 × 20 mm aluminium block.
2. **Object 2, a plate-fin heat sink** (the "more complex 3-D design" the brief allows): a 40 × 40 × 4.8 mm base
   with seven fins, each 1.6 mm thick and 16 mm tall, with 4.8 mm gaps. It is the same kind of part as the
   heat sink in my first submission. I adjusted the dimensions slightly so that every wall is a whole number of cells
   on all the meshes I used (1.6, 0.8, 0.4 and 0.2 mm).

![Geometry](figures/fig_geometry.png)
*Figure 1. The two objects. Grey: exposed surfaces (convection to air). Red square: the 12 × 12 mm heat source on the bottom face.*

## 2. The thermal problem

Both objects get exactly the same loading, so that only the geometry differs:

| Item | Value | Reason |
|---|---|---|
| Material | Aluminium 6063, k = 200 W/(m·K) | typical heat-sink alloy |
| Heat input | 15 W through a 12 × 12 mm footprint centred on the bottom face | a small processor or regulator |
| Rest of the bottom face | insulated | part sits on a circuit board |
| All other surfaces | convection, h = 50 W/(m²·K) to 25 °C air | gentle forced air |
| Nonlinear variant (Section 6) | still air h = 8 W/(m²·K) **plus radiation** ε = 0.85, 8 W input | black-anodised sink in a closed box |

**Governing equation.** Steady conduction, ∇·(k∇T) = 0 inside the solid, with heat flux q″ = P/A_chip
on the footprint and −k ∂T/∂n = h(T − T∞) on every exposed face.

**Discretisation.** I used cell-centred finite volumes on cubic voxels of edge *h*, with one unknown
temperature per solid cell. I picked voxels over tetrahedral FEM deliberately. They make the geometry exact for
this part (it is made of boxes), they give a matrix with a known, regular structure (at most seven non-zeros per row),
and they let me change the mesh size with one number. Each pair of neighbouring cells is connected by a
conductance kA/h. An exposed face connects the cell to the air through the half-cell and the air film in
series, G = 1 / (h/(2kA) + 1/(h_c A)). The result is a symmetric positive-definite system **A T = b**. This
matters for the solver choice: Cholesky and conjugate gradients both need exactly this property.

| Mesh | Cube unknowns | Heat-sink unknowns |
|---|---|---|
| coarse | 1,000 (h = 2 mm) | 3,625 (h = 1.6 mm) |
| medium | 8,000 (1 mm) | 29,000 (0.8 mm) |
| fine | 64,000 (0.5 mm) | 232,000 (0.4 mm) |
| very fine | 512,000 (0.25 mm) | 1,856,000 (0.2 mm) |

## 3. How I built the three solvers

All three are single-threaded, take the same matrix and right-hand side, and stop at the same accuracy
(relative residual ‖b − AT‖/‖b‖ < 10⁻⁸). That way I am comparing the algorithms, not the hardware.
They are deliberately from three different families.

### 3.1 Solver 1: Direct (RCM ordering + envelope Cholesky)

A direct solver factorises A = LLᵀ once and then gets T by one forward and one backward substitution. It
needs no tolerance or tuning, and the answer is exact up to round-off. The catch is **fill-in**: L has non-zeros
where A has zeros. For a 3-D mesh this fill is what decides whether the method is usable at all.

How I built it:

1. **Reordering.** I renumber the unknowns with the *reverse Cuthill–McKee* (RCM) algorithm: a
   breadth-first search started from a far corner of the part, with the order then reversed. This pulls
   every non-zero close to the diagonal. Before reordering, the bandwidth equals the cell count of a whole
   grid layer.
2. **Envelope (skyline) storage.** For each row I store only the entries from its first non-zero up to the
   diagonal. Cholesky produces no fill outside this envelope, so I can size the memory exactly
   *before* factorising. I use that to refuse runs that would not fit in RAM, instead of crashing.
3. **Row-by-row Cholesky** inside the envelope, then forward and back substitution.

I chose envelope Cholesky because it is the classic direct method that I could write and fully
understand in the time available. Its weakness is that the envelope grows like n^(5/3) in 3-D. Commercial
codes (PARDISO, MUMPS) use nested-dissection ordering and supernodes, which grow more slowly. My
direct results are therefore pessimistic for very large meshes, but the trend is the same.

### 3.2 Solver 2: SOR (successive over-relaxation)

SOR sweeps through the cells and replaces each temperature by the value that balances its neighbours,
over-shooting by a factor ω. With ω = 1 it is plain Gauss–Seidel. It needs **no extra memory** and no
set-up, and it is about 15 lines of logic. That is why it was the standard solver in early CFD and
thermal codes.

How I built it: lexicographic sweep in place, residual checked every 5 sweeps (a residual costs one more
matrix-vector product, so checking every sweep would make the method look worse than it is).

The interesting part was **choosing ω**. My first guess was ω = 1.8–1.9, the textbook range. On the heat
sink this was far too low: SOR did not converge within 5 s even on the 29k-unknown mesh. A sweep of ω
(Figure 6) showed that the optimum sits at **ω ≈ 1.99 and moves towards 2 as the mesh is refined**. The
physical reason is the **Biot number**. Aluminium conducts heat about 10⁴ times better through a fin than
the air takes it off the surface (Bi = h·t/k ≈ 4 × 10⁻⁴). The matrix is therefore almost singular: the
whole part "floats" at nearly one temperature, and only a weak link to the air fixes its level. SOR is very
bad at removing such a smooth, part-wide error. For the final runs I used ω = 1.975 / 1.99 / 1.995 / 1.998
on the four mesh levels.

### 3.3 Solver 3: Preconditioned conjugate gradients, PCG + IC(0)

Conjugate gradients builds the solution from a sequence of search directions that are A-orthogonal. In
exact arithmetic it would finish in n steps, and in practice it converges in roughly √κ iterations, where κ is
the condition number. A **preconditioner** M ≈ A reduces κ. Each iteration then costs one
matrix-vector product, one preconditioner solve and a few vector updates.

How I built it:

1. **Preconditioner: incomplete Cholesky with zero fill, IC(0).** It has the same sparsity as A, so it
   costs only one extra vector of memory. For a 7-point stencil it reduces to one simple recurrence for a
   modified diagonal, D_u = a_uu − Σ a_uv²/D_v over the already-numbered neighbours. Applying it is one
   forward and one backward sweep.
2. **Jacobi (diagonal) preconditioner as a control.** I also ran PCG with just the diagonal, to check
   whether IC(0) was worth its cost. IC(0) halves the iteration count, but each IC(0) iteration costs about
   twice as much (two triangular sweeps that cannot be vectorised), so the wall times end up close (Table 2).
   I kept IC(0) as "the" PCG solver because it needs fewer matrix products. That is what counts once
   the solver is parallelised or the matrix is more expensive to apply.
3. Same stopping test as the others, and the residual history is recorded at every iteration.

## 4. Checking that the answers are right

I did not want to compare the speed of solvers that might be solving the wrong problem, so I checked
the model and the solvers separately:

| Check | Result |
|---|---|
| Hand calculation: two cells stacked, solved as a 2 × 2 resistance network on paper | solver matches to 10⁻⁹ K (unit test) |
| Uniform field: no heat input, bottom held at ambient | every cell = 25.000 °C exactly |
| **Energy balance**: heat leaving all surfaces vs 15 W put in | error < 10⁻⁶ % in every converged run |
| **Solvers agree**: max \|T_SOR − T_direct\| and \|T_PCG − T_direct\| | < 10⁻⁶ K on every mesh |
| Mesh convergence of the peak temperature | see Table 1, change < 0.2 K from the coarsest to the finest mesh |

These checks run as part of the project's unit tests (56 tests in total, all passing).

RESULTS_PLACEHOLDER
