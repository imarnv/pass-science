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
> is the hard limit. The detailed verdict is in Section 9.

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
| Nonlinear variant (Section 7) | still air h = 8 W/(m²·K) **plus radiation** ε = 0.85, 8 W input | black-anodised sink in a closed box |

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
(Figure 7) showed that the optimum sits at **ω ≈ 1.99 and moves towards 2 as the mesh is refined**. The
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
   twice as much (two triangular sweeps that cannot be vectorised), so the wall times end up close (Tables 1 and 2).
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
| Mesh convergence of the peak temperature | cube 177.6 → 178.0 °C, heat sink 54.7 → 54.7 °C (spread < 0.5 K over a 4× refinement) |

These checks are part of the project's unit tests (51 in total, all passing). The study was run on one core of an Intel Xeon at 2.1 GHz, 16 GB RAM, GCC 13 at -O3.

## 5. Results on the cube

![Cube temperature](figures/fig_cube_temperature.png)
*Figure 2. Cube, 64,000 cells. The heat enters through the chip footprint and the block is almost isothermal: 174.3 to 178.0 °C. The section shows how little the temperature varies inside.*

The cube runs at about **178 °C**. Its 2,400 mm² of surface is not enough to shed 15 W into air at
50 W/(m²·K). Thermally the part is unusable, which is exactly why a heat sink with fins exists.
Numerically, the cube is the "easy" case the brief warns about:

| Cube (cells) | Direct | SOR | PCG + IC(0) | PCG + Jacobi |
|---|---|---|---|---|
| 1,000 | 0.001 s | 0.020 s (2,235 it.) | **0.0005 s** (30 it.) | 0.0003 s (56 it.) |
| 8,000 | 0.110 s | 0.209 s (3,210 it.) | **0.006 s** (61 it.) | 0.005 s (123 it.) |
| 64,000 | 22.5 s, 456 MB | 5.9 s (6,655 it.) | **0.14 s** (120 it.) | 0.11 s (254 it.) |
| 512,000 | not possible (needs 14.5 GB) | 76.7 s (10,360 it.) | **3.5 s** (238 it.) | 2.9 s (515 it.) |

*Table 1. Wall time to a relative residual of 10⁻⁸. The temperatures from all solvers agree to better than 10⁻⁶ K.*

So on the cube **every solver gives the same answer**. That is guaranteed: the problem is linear and all
three solve the same matrix, so the only differences are speed and memory. This is the "similar results due to
linearity" situation from the brief. To compare the solvers fairly I had to change the geometry (Section 6) and
then break the linearity (Section 7).

## 6. Results on the heat sink

![Heat sink temperature](figures/fig_heatsink_temperature.png)
*Figure 3. Heat sink, 232,000 cells, the same 15 W. The peak falls from 178 °C (cube) to **54.7 °C**. Heat spreads through the 4.8 mm base. The centre fin root is about 1.4 K warmer than the outer fins (52.1 vs 50.7 °C), and each fin cools by only about 1.1 K from root to tip, because aluminium fins this short are very efficient.*

| Heat sink (cells) | Direct | SOR | PCG + IC(0) | PCG + Jacobi |
|---|---|---|---|---|
| 3,625 (h = 1.6 mm) | 0.008 s, 2.5 MB | 0.021 s (795 it.) | **0.004 s** (78 it.) | 0.004 s (172 it.) |
| 29,000 (0.8 mm) | 1.19 s, 80 MB | 0.52 s (1,980 it.) | **0.098 s** (169 it.) | 0.089 s (369 it.) |
| 232,000 (0.4 mm) | 196 s, **2.55 GB** | 10.3 s (4,115 it.) | **1.98 s** (349 it.) | 1.85 s (769 it.) |
| 1,856,000 (0.2 mm) | not possible (needs **81 GB**) | did not converge in 300 s | **46.4 s** (703 it.) | 48.6 s (1,572 it.) |

*Table 2. Same stopping test as Table 1.*

![Time vs size](figures/fig_time_vs_size.png)
*Figure 4. Wall time against problem size (log–log). Between the two finest meshes, direct time grows like n^2.5, PCG like n^1.5 and SOR like n^1.2–1.4. SOR's slope is not bad (with a re-tuned ω), but it starts 5–10× higher than PCG.*

**What the geometry changes.** Compare rows with similar n. The cube with 64,000 cells needs 120 PCG iterations;
the heat sink needs 169 already at 29,000 cells, and 349 at 232,000 cells. The thin fins add many cells that have
air on two sides and solid on only a few sides. They also make the paths that heat has to travel long
(chip → base → up a 16 mm fin), and both effects worsen the conditioning. The direct solver suffers in a different
way: RCM cannot find a narrow ordering for a part that is wide in two directions, so its bandwidth reached 1,958 and the
factor alone took 2.55 GB at h = 0.4 mm (Figure 5). SOR became more sensitive to ω (Section 6.2).

![Memory](figures/fig_memory.png)
*Figure 5. Extra memory each solver needs on the heat sink. The direct factor grows about 30× per mesh halving; PCG + IC(0) needs 6 vectors (48 bytes per cell).*

### 6.1 How the iterative solvers converge

![Convergence](figures/fig_convergence_history.png)
*Figure 6. Residual history on the fine meshes (log iteration axis). Plain Gauss–Seidel (ω = 1) stalls at a residual of about 0.1 and would need hundreds of thousands of sweeps.*

Figure 6 shows the same physics from the solver's side. **Gauss–Seidel stalls.** It removes local
errors quickly, but the part-wide error (the whole part being a few kelvin too hot or too cold) decays only
through the weak link to the air, so the residual sits near 0.1 for thousands of sweeps. Over-relaxation
pushes that error out much faster, but only with the right ω. PCG has no such problem: conjugate gradients are
built to remove the slow, smooth error components. That is why it needs 349 iterations where SOR needs 4,115.
PCG with Jacobi takes twice as many iterations as with IC(0). Because each IC(0) iteration does two extra
sweeps, the wall times end up nearly equal.

### 6.2 SOR is only as good as its ω

![Omega](figures/fig_sor_omega.png)
*Figure 7. SOR iterations against ω on three heat-sink meshes (× = still not converged after 30 s).*

The best ω was 1.975, 1.99 and 1.995 on the three meshes. A small miss is expensive: at h = 0.4 mm,
ω = 1.99 instead of 1.995 doubles the time, and ω = 1.975 does not converge within 30 s. The optimum
depends on the mesh, the geometry and the boundary conditions, so a user would have to re-tune it for every new
model. In practice this is SOR's biggest weakness, even more than its raw speed.

## 7. Breaking linearity: radiation from the heat sink

For this case I changed the boundary to still air (h = 8 W/(m²·K)) plus radiation from a black-anodised
surface (ε = 0.85), with 8 W input. Radiation goes as T⁴, so the problem becomes **nonlinear**. I solved it by
Picard iteration: I linearise the radiation as an extra film coefficient
h_rad = εσ(T² + T∞²)(T + T∞) using the previous temperature field, solve the linear system, and repeat until no
cell changes by more than 10⁻⁴ K. Every outer step changes the matrix, so the direct solver must
**re-factorise every time**. The iterative solvers can instead start from the previous field
(a "warm start").

![Radiation](figures/fig_heatsink_radiation.png)
*Figure 8. Still air + radiation, 8 W. Peak 74.5 °C. Without radiation the same part would reach 112.8 °C. At these temperatures the radiation film coefficient (≈ 6.5 W/(m²·K)) is almost as large as still-air convection, so radiation carries close to half of the heat and cannot be ignored.*

| Heat sink, radiation | Outer iterations | Inner iterations | Direct | SOR | PCG + IC(0) |
|---|---|---|---|---|---|
| 29,000 cells | 7 (all solvers) | SOR 28,625 · PCG 880 | 7.5 s | 7.8 s | **0.54 s** |
| 232,000 cells | 7 | SOR 61,635 · PCG 1,724 | not run (2.55 GB × 7 factorisations) | 155.7 s | **9.2 s** |

*Table 3. All solvers converge to the same field (difference < 2 × 10⁻⁷ K) and the energy balance closes at 8.000 W.*

![Outer](figures/fig_nonlinear_outer.png)
*Figure 9. Picard convergence: about one decade per outer iteration, the same for every solver. The outer loop depends on the physics, not on the linear solver.*

The ranking from the linear case becomes sharper here. The direct solver loses its main advantage (reusing the
factor) and pays 7× its setup cost. PCG benefits most from the warm start: it averaged 246 iterations per outer step on the fine mesh, against 349 for a cold linear solve.

## 8. The opposite scenario: one geometry, many load cases

The comparison is not one-sided. A designer often keeps the geometry fixed and asks *"where should the chip
go?"*. That means many right-hand sides with **the same matrix**, because the matrix depends only on the
geometry, the material and the film coefficient, not on where the heat enters. I solved 25 chip positions on the
29,000-cell heat sink:

![Multi RHS](figures/fig_multi_rhs.png)
*Figure 10. Cumulative time for 25 load cases. Direct: one factorisation (1.02 s), then 0.016 s per case. PCG: about 0.08 s per case. SOR: about 0.52 s per case.*

The direct solver takes the lead after about **16 load cases** and finishes all 25 in 1.41 s, against 2.03 s for PCG
and 13.1 s for SOR. On a small or medium mesh with many loads, Cholesky is the right tool. As a by-product, the study gives the designer a real result:

![Placement](figures/fig_placement.png)
*Figure 11. Peak temperature against chip position. Centred: 54.8 °C. In a corner: 57.7 °C. Keeping the chip within ±6 mm of the centre costs less than 1 K.*

## 9. Which solver, when: my recommendation

| Scenario | Best solver | Why (from my measurements) |
|---|---|---|
| Small model (≲ 10⁴ unknowns), one solve | **Direct** or PCG | everything takes milliseconds; direct needs no tolerance or tuning and gives an exact answer |
| Same small or medium model, **many load cases** (sweeps, chip placement, transient with a fixed time step) | **Direct** | factorise once, then each case costs 1/5 of a PCG solve (Section 8) |
| Medium to large 3-D model (10⁵ unknowns and up), one solve | **PCG + IC(0)** | 100× faster than direct at 232k cells; direct is impossible at 1.9M (81 GB) |
| **Complex, thin-walled geometry** | **PCG + IC(0)** | the fins hurt every solver, but PCG least (iterations only double per mesh halving, and no tuning) |
| **Nonlinear** (radiation, k(T), contact) | **PCG** with warm start | the matrix changes every step, so the direct solver's reusable factor is lost |
| Very tight memory, regular grid, ω known from experience | SOR | zero extra memory, trivial to write and to parallelise in red–black form; otherwise not recommended |

**The trade-off in one sentence:** as the geometry gets more complex and the mesh finer, cost moves
from "how much memory can I afford?" (direct) to "how many iterations will I need?" (iterative). A
well-preconditioned Krylov solver is the one whose iteration count grows most slowly, and it needs no
problem-specific tuning.

This matches what commercial codes do. ANSYS Mechanical, for example, offers both a sparse direct solver and a PCG
iterative solver, and recommends the iterative one for large, bulky 3-D models. My results show
the same crossover. The main difference is that a supernodal direct solver with nested-dissection ordering would
move the crossover to larger models than my envelope solver can reach.

## 10. Limitations and what I would do next

- **Envelope Cholesky is not state of the art.** Nested-dissection ordering would cut the direct
  memory from O(n^5/3) to roughly O(n log n) in practice. My direct numbers are therefore an upper bound.
- **Single-threaded on purpose.** PCG parallelises well, apart from the IC(0) sweeps. SOR parallelises
  well in red–black order. Direct factorisation is the hardest to scale.
- **Voxel geometry.** Exact for this box-shaped part, but a curved part would need a body-fitted FEM mesh.
  That changes the matrix, but not the ranking of the solver families.
- **One material, constant h.** A real board-level model would add a thermal interface layer (k ≈ 3 W/(m·K)) and a
  correlation-based h. The interface layer would raise the material contrast about 70×, which would hurt SOR and
  Jacobi-PCG more than IC(0)-PCG.
- **Next step:** a multigrid preconditioner. It is the standard cure for the slow part-wide error mode seen in
  Figure 6, and it should make the PCG iteration count almost independent of the mesh.

---

*How this was produced.* All solvers, the mesh generator and the study driver are my own C++17 code,
extending the workbench from round one (46 → 51 unit tests). Figures were made with Python/matplotlib from the
CSV output. As the brief asks, no source code is attached. The code and raw CSV results are available on request.
As in round one, I used an AI coding assistant during development. I checked every number in this report against the
raw outputs and the verification tests in Section 4.
