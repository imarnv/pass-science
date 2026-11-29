#include "core/thermal3d/voxel_model.h"

#include <cmath>
#include <stdexcept>

namespace wb::thermal3d {

namespace {
constexpr double kStefanBoltzmann = 5.670374419e-8; // [W/(m^2 K^4)]
constexpr double kKelvin = 273.15;

int cellsAlong(double length, double h) {
    const double n = length / h;
    const long r = std::lround(n);
    if (r < 1 || std::fabs(n - static_cast<double>(r)) > 1e-6)
        throw std::invalid_argument("geometry dimension is not a whole number of cells");
    return static_cast<int>(r);
}

// Film conductance of one exposed face in series with the half cell behind it.
double exposedFaceConductance(double k, double h, double film) {
    const double area = h * h;
    return 1.0 / ((0.5 * h) / (k * area) + 1.0 / (film * area));
}

double radiationFilm(double emissivity, double tCelsius, double ambientCelsius) {
    const double t = tCelsius + kKelvin;
    const double a = ambientCelsius + kKelvin;
    return emissivity * kStefanBoltzmann * (t * t + a * a) * (t + a);
}
} // namespace

Grid makeCube(double side, double h) {
    Grid g;
    g.h = h;
    g.nx = g.ny = g.nz = cellsAlong(side, h);
    g.solid.assign(static_cast<std::size_t>(g.nx) * g.ny * g.nz, 1);
    return g;
}

Grid makeFinnedHeatSink(double width, double baseThickness, int fins, double finThickness,
                        double finHeight, double h) {
    if (fins < 2) throw std::invalid_argument("need at least two fins");
    Grid g;
    g.h = h;
    g.nx = g.ny = cellsAlong(width, h);
    const int nb = cellsAlong(baseThickness, h);
    const int nf = cellsAlong(finHeight, h);
    const int nt = cellsAlong(finThickness, h);
    g.nz = nb + nf;
    const int gapCells = (g.nx - fins * nt) / (fins - 1);
    if (gapCells < 1 || fins * nt + (fins - 1) * gapCells != g.nx)
        throw std::invalid_argument("fin layout does not fit the grid");
    g.solid.assign(static_cast<std::size_t>(g.nx) * g.ny * g.nz, 0);
    for (int k = 0; k < g.nz; ++k)
        for (int j = 0; j < g.ny; ++j)
            for (int i = 0; i < g.nx; ++i) {
                bool s = k < nb;
                if (!s) s = (i % (nt + gapCells)) < nt; // inside a fin
                g.solid[g.index(i, j, k)] = s ? 1 : 0;
            }
    return g;
}

std::size_t LinearSystem::nonZeros() const {
    std::size_t nnz = diag.size();
    for (const auto& row : nbr)
        for (int c : row) nnz += c >= 0 ? 1 : 0;
    return nnz;
}

LinearSystem assemble(const Grid& grid, const Loads& loads, const std::vector<double>& radiationTemp) {
    const double h = grid.h;
    const double k = loads.conductivity;
    const double area = h * h;
    const double gInterior = k * area / h;
    LinearSystem s;
    s.unknownOf.assign(grid.solid.size(), -1);
    for (std::size_t c = 0; c < grid.solid.size(); ++c)
        if (grid.solid[c]) {
            s.unknownOf[c] = static_cast<int>(s.cellOf.size());
            s.cellOf.push_back(c);
        }
    const std::size_t n = s.cellOf.size();
    if (!radiationTemp.empty() && radiationTemp.size() != n)
        throw std::invalid_argument("radiation temperature vector has the wrong size");
    s.diag.assign(n, 0.0);
    s.rhs.assign(n, 0.0);
    s.nbr.assign(n, {-1, -1, -1, -1, -1, -1});
    s.coef.assign(n, {0, 0, 0, 0, 0, 0});
    s.exposedFaces.assign(n, 0);

    // Heated footprint: bottom cells whose centre lies in the centred square.
    const double cx = loads.footprintX >= 0.0 ? loads.footprintX : 0.5 * grid.nx * h;
    const double cy = loads.footprintY >= 0.0 ? loads.footprintY : 0.5 * grid.ny * h;
    const double half = 0.5 * loads.footprintSide;
    auto inFootprint = [&](int i, int j) {
        const double x = (i + 0.5) * h, y = (j + 0.5) * h;
        return std::fabs(x - cx) < half && std::fabs(y - cy) < half;
    };
    int footprintCells = 0;
    for (int j = 0; j < grid.ny; ++j)
        for (int i = 0; i < grid.nx; ++i)
            if (grid.isSolid(i, j, 0) && inFootprint(i, j)) ++footprintCells;
    if (loads.fixedBottomTemperature < 0.0 && footprintCells == 0)
        throw std::invalid_argument("heated footprint covers no cell; refine the grid");
    const double fluxPerFace = footprintCells > 0 ? loads.power / footprintCells : 0.0; // [W]

    static const int di[6] = {-1, 1, 0, 0, 0, 0};
    static const int dj[6] = {0, 0, -1, 1, 0, 0};
    static const int dk[6] = {0, 0, 0, 0, -1, 1};
    for (std::size_t u = 0; u < n; ++u) {
        const std::size_t c = s.cellOf[u];
        const int i = static_cast<int>(c % grid.nx);
        const int j = static_cast<int>((c / grid.nx) % grid.ny);
        const int kk = static_cast<int>(c / (static_cast<std::size_t>(grid.nx) * grid.ny));
        double film = loads.filmCoefficient;
        if (loads.emissivity > 0.0 && !radiationTemp.empty())
            film += radiationFilm(loads.emissivity, radiationTemp[u], loads.ambient);
        else if (loads.emissivity > 0.0)
            film += radiationFilm(loads.emissivity, loads.ambient, loads.ambient);
        const double gFilm = exposedFaceConductance(k, h, film);
        for (int f = 0; f < 6; ++f) {
            const int ni = i + di[f], nj = j + dj[f], nk = kk + dk[f];
            if (grid.isSolid(ni, nj, nk)) {
                s.nbr[u][f] = s.unknownOf[grid.index(ni, nj, nk)];
                s.coef[u][f] = -gInterior;
                s.diag[u] += gInterior;
            } else if (f == 4 && nk < 0) {
                // Bottom face of the part.
                if (loads.fixedBottomTemperature >= 0.0) {
                    const double g = k * area / (0.5 * h);
                    s.diag[u] += g;
                    s.rhs[u] += g * loads.fixedBottomTemperature;
                } else if (inFootprint(i, j)) {
                    s.rhs[u] += fluxPerFace;
                } // else insulated
            } else {
                ++s.exposedFaces[u];
                s.diag[u] += gFilm;
                s.rhs[u] += gFilm * loads.ambient;
            }
        }
    }
    return s;
}

void multiply(const LinearSystem& sys, const std::vector<double>& x, std::vector<double>& y) {
    const std::size_t n = sys.size();
    y.resize(n);
    for (std::size_t r = 0; r < n; ++r) {
        double v = sys.diag[r] * x[r];
        for (int f = 0; f < 6; ++f) {
            const int c = sys.nbr[r][f];
            if (c >= 0) v += sys.coef[r][f] * x[static_cast<std::size_t>(c)];
        }
        y[r] = v;
    }
}

double relativeResidual(const LinearSystem& sys, const std::vector<double>& x) {
    std::vector<double> ax;
    multiply(sys, x, ax);
    double rr = 0.0, bb = 0.0;
    for (std::size_t r = 0; r < sys.size(); ++r) {
        const double d = sys.rhs[r] - ax[r];
        rr += d * d;
        bb += sys.rhs[r] * sys.rhs[r];
    }
    return std::sqrt(rr) / (bb > 0 ? std::sqrt(bb) : 1.0);
}

double heatOut(const Grid& grid, const Loads& loads, const LinearSystem& sys, const std::vector<double>& T) {
    const double h = grid.h;
    double q = 0.0;
    for (std::size_t u = 0; u < sys.size(); ++u) {
        if (sys.exposedFaces[u] > 0) {
            double film = loads.filmCoefficient;
            if (loads.emissivity > 0.0) film += radiationFilm(loads.emissivity, T[u], loads.ambient);
            q += sys.exposedFaces[u] * exposedFaceConductance(loads.conductivity, h, film) * (T[u] - loads.ambient);
        }
        if (loads.fixedBottomTemperature >= 0.0) {
            const std::size_t c = sys.cellOf[u];
            if (c < static_cast<std::size_t>(grid.nx) * grid.ny) // bottom layer
                q += loads.conductivity * h * h / (0.5 * h) * (T[u] - loads.fixedBottomTemperature);
        }
    }
    return q;
}

} // namespace wb::thermal3d
