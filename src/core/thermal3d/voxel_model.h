#pragma once
// Steady 3-D heat conduction on a voxel (structured hexahedral) model.
//
//   div( k grad T ) = 0 inside the solid
//   -k dT/dn = q''                        on the heated footprint (chip)
//   -k dT/dn = h_c (T - T_inf)            on every exposed face (convection)
//            + eps*sigma (T^4 - T_inf^4)  (optional, radiation -> nonlinear)
//   T = T_fixed                           on faces marked as fixed (optional)
//
// Discretisation: cell-centred finite volumes on a uniform grid of cubic cells
// of edge h. Every solid cell is one unknown. Interior faces carry the
// conductance k*h (k*A/h with A = h^2). A boundary face carries the series
// conductance of the half cell and the film:  1 / ( h/(2kA) + 1/(h_c A) ).
// The resulting matrix is symmetric positive definite with at most seven
// non-zeros per row (7-point stencil).
//
// Units: SI throughout (m, W, K); temperatures in degrees C.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace wb::thermal3d {

struct Grid {
    int nx = 0, ny = 0, nz = 0;
    double h = 0.0; // cell edge [m]
    std::vector<std::uint8_t> solid; // nx*ny*nz, 1 = material
    std::size_t index(int i, int j, int k) const {
        return (static_cast<std::size_t>(k) * static_cast<std::size_t>(ny) + static_cast<std::size_t>(j)) *
                   static_cast<std::size_t>(nx) + static_cast<std::size_t>(i);
    }
    bool isSolid(int i, int j, int k) const {
        if (i < 0 || j < 0 || k < 0 || i >= nx || j >= ny || k >= nz) return false;
        return solid[index(i, j, k)] != 0;
    }
};

struct Loads {
    double conductivity = 200.0;    // k [W/(m K)], aluminium 6063
    double filmCoefficient = 50.0;  // h_c [W/(m^2 K)]
    double ambient = 25.0;          // T_inf [C]
    double emissivity = 0.0;        // eps [-]; > 0 switches radiation on
    double power = 15.0;            // total heat input through the footprint [W]
    // Heated footprint on the bottom face z = 0 (centred square, side [m]).
    double footprintSide = 0.012;
    // Footprint centre [m]; negative means the centre of the bottom face.
    double footprintX = -1.0, footprintY = -1.0;
    // If >= 0 the bottom face is held at this temperature instead of heated.
    double fixedBottomTemperature = -1.0;
};

// Geometry builders (dimensions in metres).
Grid makeCube(double side, double h);
// Plate-fin heat sink: base W x W x baseT, nFins fins of thickness t and
// height H running along y, equally spaced in x with fins on both edges.
Grid makeFinnedHeatSink(double width, double baseThickness, int fins, double finThickness,
                        double finHeight, double h);

struct LinearSystem {
    // Unknown numbering: solid cells in grid order. cellOf[n] -> grid index.
    std::vector<std::size_t> cellOf;
    std::vector<int> unknownOf; // grid index -> unknown or -1
    // Symmetric 7-point matrix: diag plus up to 6 neighbour links per row.
    std::vector<double> diag;
    std::vector<std::array<int, 6>> nbr;      // -1 if no solid neighbour
    std::vector<std::array<double, 6>> coef;  // off-diagonal value (negative)
    std::vector<double> rhs;
    // Number of faces of each unknown that are exposed to air (convection /
    // radiation). Bottom faces are never exposed: they are either heated,
    // insulated (mounted on the board) or held at a fixed temperature.
    std::vector<std::uint8_t> exposedFaces;
    std::size_t size() const { return diag.size(); }
    std::size_t nonZeros() const;
};

// Builds the linear(ised) system. 'radiationTemp' (one entry per unknown, or
// empty) supplies the temperature used to linearise radiation (Picard):
// h_rad = eps*sigma*(T^2 + Tinf^2)(T + Tinf) with T in kelvin.
LinearSystem assemble(const Grid& grid, const Loads& loads, const std::vector<double>& radiationTemp = {});

// y = A x
void multiply(const LinearSystem& sys, const std::vector<double>& x, std::vector<double>& y);
// ||b - A x||_2 / ||b||_2
double relativeResidual(const LinearSystem& sys, const std::vector<double>& x);

// Heat leaving through all exposed faces for a given solution [W]
// (convection + radiation evaluated with the actual temperatures).
double heatOut(const Grid& grid, const Loads& loads, const LinearSystem& sys, const std::vector<double>& T);

} // namespace wb::thermal3d
