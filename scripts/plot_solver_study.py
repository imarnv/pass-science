"""Figures for the solver study (reads the CSVs written by solver_study).

Usage: python3 scripts/plot_solver_study.py <results_dir> <figure_dir>
"""
import csv
import sys
from collections import defaultdict
from pathlib import Path

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt
import numpy as np
from mpl_toolkits.mplot3d.art3d import Poly3DCollection

res = Path(sys.argv[1])
out = Path(sys.argv[2])
out.mkdir(parents=True, exist_ok=True)

plt.rcParams.update({
    "font.size": 9, "axes.titlesize": 10, "axes.labelsize": 9, "legend.fontsize": 8,
    "axes.spines.top": False, "axes.spines.right": False, "figure.dpi": 150,
    "axes.grid": True, "grid.alpha": 0.3,
})
COL = {"Direct": "#2a6f97", "SOR": "#c8553d", "PCG + IC(0)": "#2d936c", "PCG + Jacobi": "#8f7ac2",
       "Gauss-Seidel": "#e0a458", "PCG": "#2d936c"}


def rows(name):
    with open(res / name) as f:
        return list(csv.DictReader(f))


def short(s):
    if s.startswith("Direct"):
        return "Direct"
    return s


def save(fig, name):
    fig.savefig(out / name, bbox_inches="tight", dpi=200)
    plt.close(fig)


# ---------------------------------------------------------------- 3-D fields
def load_field(name):
    p = res / name
    with open(p) as f:
        head = f.readline()
    meta = dict(kv.split("=") for kv in head[1:].split())
    nx, ny, nz, h = int(meta["nx"]), int(meta["ny"]), int(meta["nz"]), float(meta["h_m"]) * 1e3
    d = np.loadtxt(p, delimiter=",", skiprows=2)
    T = np.full((nx, ny, nz), np.nan)
    T[d[:, 0].astype(int), d[:, 1].astype(int), d[:, 2].astype(int)] = d[:, 3]
    return T, h


def surface_render(ax, T, h, vmin, vmax, cmap="inferno", stride=1, shade=False):
    """Draws every exposed voxel face, coloured by its cell temperature."""
    if stride > 1:
        T = T[::stride, ::stride, ::stride]
        h = h * stride
    solid = ~np.isnan(T)
    nx, ny, nz = T.shape
    pad = np.zeros((nx + 2, ny + 2, nz + 2), bool)
    pad[1:-1, 1:-1, 1:-1] = solid
    polys, vals = [], []
    dirs = [((1, 0, 0), 0), ((-1, 0, 0), 0), ((0, 1, 0), 1), ((0, -1, 0), 1), ((0, 0, 1), 2), ((0, 0, -1), 2)]
    idx = np.argwhere(solid)
    for (dx, dy, dz), axis in dirs:
        nb = pad[idx[:, 0] + 1 + dx, idx[:, 1] + 1 + dy, idx[:, 2] + 1 + dz]
        sel = idx[~nb]
        if dz == -1:
            continue  # bottom is hidden in the chosen view
        for i, j, k in sel:
            x0, y0, z0 = i * h, j * h, k * h
            if axis == 0:
                x = x0 + (h if dx > 0 else 0)
                q = [(x, y0, z0), (x, y0 + h, z0), (x, y0 + h, z0 + h), (x, y0, z0 + h)]
            elif axis == 1:
                y = y0 + (h if dy > 0 else 0)
                q = [(x0, y, z0), (x0 + h, y, z0), (x0 + h, y, z0 + h), (x0, y, z0 + h)]
            else:
                z = z0 + h
                q = [(x0, y0, z), (x0 + h, y0, z), (x0 + h, y0 + h, z), (x0, y0 + h, z)]
            polys.append(q)
            vals.append({0: 0.62, 1: 0.78, 2: 0.92}[axis] if shade else T[i, j, k])
    cm = plt.get_cmap(cmap)
    norm = plt.Normalize(vmin, vmax)
    if shade:
        fc = [(0.55 * v, 0.62 * v, 0.72 * v + 0.1, 1.0) for v in vals]
    else:
        fc = cm(norm(np.array(vals)))
    pc = Poly3DCollection(polys, facecolors=fc, edgecolors="none", linewidths=0)
    ax.add_collection3d(pc)
    ax.set_xlim(0, nx * h); ax.set_ylim(0, ny * h); ax.set_zlim(0, nz * h)
    ax.set_box_aspect((nx, ny, nz))
    ax.set_xlabel("x [mm]"); ax.set_ylabel("y [mm]"); ax.set_zlabel("z [mm]")
    ax.view_init(elev=28, azim=-62)
    ax.grid(False)
    ax.tick_params(labelsize=7, pad=0)
    ax.zaxis.set_major_locator(plt.MaxNLocator(3))
    return plt.cm.ScalarMappable(norm=norm, cmap=cm)


def field_figure(fname, title, outname, stride=1):
    T, h = load_field(fname)
    vmin, vmax = np.nanmin(T), np.nanmax(T)
    fig = plt.figure(figsize=(10, 4.2))
    ax = fig.add_subplot(1, 2, 1, projection="3d")
    sm = surface_render(ax, T, h, vmin, vmax, stride=stride)
    ax.set_title(title + "\nsurface temperature", fontsize=9)
    fig.colorbar(sm, ax=ax, shrink=0.6, pad=0.12, label="T [°C]")
    ax2 = fig.add_subplot(1, 2, 2)
    j = T.shape[1] // 2
    sl = T[:, j, :].T
    nx, nz = T.shape[0], T.shape[2]
    im = ax2.imshow(sl, origin="lower", extent=(0, nx * h, 0, nz * h), cmap="inferno", vmin=vmin, vmax=vmax,
                    aspect="equal")
    ax2.set_title(f"Section at y = {(j + 0.5) * h:.1f} mm (mid-plane)")
    ax2.set_xlabel("x [mm]"); ax2.set_ylabel("z [mm]"); ax2.grid(False)
    ax2.set_facecolor("#e8eef4")
    fig.colorbar(im, ax=ax2, shrink=0.75, label="T [°C]")
    save(fig, outname)
    return vmin, vmax


field_figure("field_cube_linear.csv", "Cube 20 mm (h = 0.5 mm)", "fig_cube_temperature.png", stride=1)
field_figure("field_heatsink_linear.csv", "Heat sink, forced air (h = 0.4 mm)", "fig_heatsink_temperature.png")
field_figure("field_heatsink_radiation.csv", "Heat sink, still air + radiation (h = 0.4 mm)",
             "fig_heatsink_radiation.png")

# ---------------------------------------------------------------- geometry sketch
fig = plt.figure(figsize=(11, 3.9))
for n, (fname, title) in enumerate([("field_cube_linear.csv", "Object 1: 20 mm aluminium cube"),
                                    ("field_heatsink_linear.csv", "Object 2: 7-fin aluminium heat sink")]):
    T, h = load_field(fname)
    ax = fig.add_subplot(1, 3, n + 1, projection="3d")
    surface_render(ax, T, h, 0, 1, stride=4 if n == 0 else 2, shade=True)
    ax.set_title(title, fontsize=9)
ax = fig.add_subplot(1, 3, 3)
ax.add_patch(plt.Rectangle((0, 0), 40, 40, fc="#c9d3df", ec="#5a6b80"))
ax.add_patch(plt.Rectangle((14, 14), 12, 12, fc="#d62828", ec="none"))
ax.text(20, 20, "chip\n15 W", color="white", ha="center", va="center", fontsize=8, weight="bold")
ax.text(20, 4, "insulated (on the PCB)", ha="center", fontsize=7.5, color="#333")
ax.set_xlim(-2, 42); ax.set_ylim(-2, 42); ax.set_aspect("equal"); ax.grid(False)
ax.set_xlabel("x [mm]"); ax.set_ylabel("y [mm]")
ax.set_title("Bottom face (both objects): heat input", fontsize=9)
fig.text(0.5, -0.02, "Every other surface loses heat by convection to 25 °C air (h = 50 W/m²K). "
         "Cube: the chip is the same 12 × 12 mm square, centred on its 20 × 20 mm bottom face.",
         ha="center", fontsize=8)
save(fig, "fig_geometry.png")

# ---------------------------------------------------------------- linear runs
lin = rows("linear_runs.csv")
fig, axs = plt.subplots(1, 2, figsize=(10, 3.8), sharey=True)
for ax, obj in zip(axs, ["cube", "heatsink"]):
    by = defaultdict(list)
    for r in lin:
        if r["object"] == obj and r["converged"] == "1":
            by[short(r["solver"])].append((int(r["unknowns"]), float(r["total_s"])))
    for s, pts in by.items():
        pts.sort()
        ax.loglog(*zip(*pts), "o-", color=COL[s], label=s, ms=4)
    # timed-out SOR runs as open markers
    for r in lin:
        if r["object"] == obj and r["converged"] == "0" and r["iterations"] != "0":
            ax.loglog(int(r["unknowns"]), float(r["total_s"]), "x", color=COL["SOR"], ms=8, mew=2)
    ax.set_title({"cube": "Cube", "heatsink": "Heat sink"}[obj])
    ax.set_xlabel("unknowns (solid cells)")
axs[0].set_ylabel("wall time to 1e-8 residual [s]")
axs[0].legend(loc="upper left")
fig.text(0.5, -0.07, "× = SOR stopped at the time limit before converging; missing Direct points = factor too large for memory.",
         ha="center", fontsize=8)
save(fig, "fig_time_vs_size.png")

fig, ax = plt.subplots(figsize=(6, 3.6))
by = defaultdict(list)
for r in lin:
    if r["object"] == "heatsink":
        by[short(r["solver"])].append((int(r["unknowns"]), float(r["working_MB"]) + 1e-3))
for s, pts in by.items():
    if s == "SOR":
        continue
    pts.sort()
    ax.loglog(*zip(*pts), "o-", color=COL[s], label=s, ms=4)
ax.axhline(3000, color="grey", ls="--", lw=1)
ax.text(4e3, 3400, "memory limit used in this study (3 GB)", fontsize=7, color="grey")
ax.set_xlabel("unknowns"); ax.set_ylabel("solver working memory [MB]")
ax.set_title("Heat sink: extra memory per solver (SOR needs none)")
ax.legend()
save(fig, "fig_memory.png")

# ---------------------------------------------------------------- histories
hist = rows("histories.csv")
fig, axs = plt.subplots(1, 2, figsize=(10, 3.6), sharey=True)
for ax, prefix, title in [(axs[0], "cube_h5", "Cube, h = 0.5 mm"), (axs[1], "heatsink_h4", "Heat sink, h = 0.4 mm")]:
    by = defaultdict(list)
    for r in hist:
        if r["solver"].startswith(prefix + "_"):
            by[r["solver"][len(prefix) + 1:]].append((int(r["iteration"]), float(r["relative_residual"])))
    for s, pts in by.items():
        lab = {"PCG-IC0": "PCG + IC(0)", "PCG-Jacobi": "PCG + Jacobi"}.get(s, s)
        ax.semilogy(*zip(*pts), color=COL.get(lab, "k"), label=lab, lw=1.4)
    ax.axhline(1e-8, color="grey", ls=":", lw=1)
    ax.set_xscale("log")
    ax.set_title(title); ax.set_xlabel("iteration")
axs[0].set_ylabel("relative residual ||b - Ax|| / ||b||")
axs[0].legend()
save(fig, "fig_convergence_history.png")

# ---------------------------------------------------------------- omega
om = rows("sor_omega.csv")
fig, ax = plt.subplots(figsize=(6, 3.5))
by = defaultdict(list)
for r in om:
    by[r["h_mm"]].append((float(r["omega"]), int(r["iterations"]), r["converged"] == "1"))
for hmm, pts in sorted(by.items(), key=lambda kv: -float(kv[0])):
    w, it, ok = zip(*pts)
    l, = ax.semilogy(w, it, "o-", ms=4, label=f"h = {float(hmm):g} mm")
    for wi, ii, oki in pts:
        if not oki:
            ax.plot(wi, ii, "x", color=l.get_color(), ms=8, mew=2)
ax.set_xlabel("relaxation factor ω"); ax.set_ylabel("SOR iterations to 1e-8")
ax.set_title("SOR on the heat sink: sensitivity to ω (× = time limit hit)")
ax.legend()
save(fig, "fig_sor_omega.png")

# ---------------------------------------------------------------- nonlinear
oc = rows("nonlinear_outer.csv")
fig, ax = plt.subplots(figsize=(6, 3.5))
for r_h in sorted({r["h_mm"] for r in oc}, key=float, reverse=True):
    for s in ["Direct", "SOR", "PCG"]:
        pts = [(int(r["outer_iteration"]), float(r["max_change_K"])) for r in oc if r["h_mm"] == r_h and r["solver"] == s]
        if pts:
            ax.semilogy(*zip(*pts), "o-" if r_h == "0.8" else "s--", ms=3, color=COL[s], label=f"{s}, h = {r_h} mm")
ax.axhline(1e-4, color="grey", ls=":", lw=1)
ax.set_xlabel("Picard (outer) iteration"); ax.set_ylabel("max |ΔT| between iterations [K]")
ax.set_title("Radiation case: outer-loop convergence")
ax.legend(fontsize=7)
save(fig, "fig_nonlinear_outer.png")

# ---------------------------------------------------------------- many load cases
mr = rows("multi_rhs.csv")
fig, ax = plt.subplots(figsize=(6, 3.5))
for s in ["Direct", "SOR", "PCG"]:
    pts = [(int(r["load_cases"]), float(r["cumulative_s"])) for r in mr if r["solver"] == s]
    ax.plot(*zip(*pts), "o-", ms=3, color=COL[s], label=s)
ax.set_xlabel("number of load cases solved (chip positions)"); ax.set_ylabel("cumulative wall time [s]")
ax.set_title("25 chip positions on the same heat sink (h = 0.8 mm)")
ax.legend()
save(fig, "fig_multi_rhs.png")

pl = rows("placement_Tmax.csv")
xs = sorted({float(r["x_mm"]) for r in pl}); ys = sorted({float(r["y_mm"]) for r in pl})
Z = np.zeros((len(ys), len(xs)))
for r in pl:
    Z[ys.index(float(r["y_mm"])), xs.index(float(r["x_mm"]))] = float(r["Tmax_C"])
fig, ax = plt.subplots(figsize=(4.6, 3.8))
im = ax.imshow(Z, origin="lower", extent=(xs[0] - 3, xs[-1] + 3, ys[0] - 3, ys[-1] + 3), cmap="inferno")
for i, y in enumerate(ys):
    for j, x in enumerate(xs):
        ax.text(x, y, f"{Z[i, j]:.1f}", ha="center", va="center", fontsize=6.5,
                color="white" if Z[i, j] < Z.max() - 0.4 * (Z.max() - Z.min()) else "black")
ax.set_xlabel("chip centre x [mm]"); ax.set_ylabel("chip centre y [mm]"); ax.grid(False)
ax.set_title("Peak temperature vs chip position")
fig.colorbar(im, ax=ax, label="T_max [°C]")
save(fig, "fig_placement.png")
print("figures written to", out)
