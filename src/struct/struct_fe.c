/*
 * Statics and modal analysis by voxel finite elements (docs/physics/structures.md): every solid
 * cell of the region is an 8-node brick (trilinear displacements) enriched with the three
 * incompatible bubble modes of Wilson, Taylor, Doherty and Ghaboussi (1973) per component,
 * condensed out at the element level, so bending is exact in each brick and thin parts need no
 * fine meshing through their thickness. Bricks are all the same size, so the 24 x 24 stiffness
 * is computed once per material (2 x 2 x 2 Gauss points, double precision) and the global
 * matrix is never formed: K x is a sum over elements (CPU) or a gather over each node's eight
 * elements (GPU), and conjugate gradients (numerics/krylov.h, gpu_num.h) solve K u = f.
 *
 * Unknowns: the displacement of every node of the padded grid, component-major (u_x of all
 * nodes, then u_y, then u_z). Fixed components and nodes that touch no solid are identity rows
 * with zero right-hand side.
 */
#include "struct/struct.h"

#include "numerics/krylov.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#define NDOF 24
#define NINC 9

/* Shape-function derivatives (in x, y, z) of node a and of the bubbles at a point (xi, eta,
 * zeta) of a brick of size h. Node a = i + 2 j + 4 k sits at (2i - 1, 2j - 1, 2k - 1). */
static void derivs(const double h[3], double xi, double eta, double zeta, double dn[8][3],
                   double db[3][3]) {
    const double p[3] = {xi, eta, zeta};
    for (int a = 0; a < 8; ++a) {
        const double s[3] = {(a & 1) ? 1.0 : -1.0, (a & 2) ? 1.0 : -1.0, (a & 4) ? 1.0 : -1.0};
        for (int d = 0; d < 3; ++d) {
            double v = 0.125 * s[d];
            for (int e = 0; e < 3; ++e) {
                if (e != d) {
                    v *= 1.0 + s[e] * p[e];
                }
            }
            dn[a][d] = v * 2.0 / h[d];
        }
    }
    /* bubbles 1 - xi^2, 1 - eta^2, 1 - zeta^2 */
    for (int q = 0; q < 3; ++q) {
        for (int d = 0; d < 3; ++d) {
            db[q][d] = q == d ? -2.0 * p[d] * 2.0 / h[d] : 0.0;
        }
    }
}

/* The strain (xx yy zz yz xz xy, engineering shear) of a unit displacement of component c with
 * shape-function gradient g. */
static void strain_col(int c, const double g[3], double e[6]) {
    memset(e, 0, 6 * sizeof(double));
    e[c] = g[c];
    if (c == 0) {
        e[4] = g[2];
        e[5] = g[1];
    } else if (c == 1) {
        e[3] = g[2];
        e[5] = g[0];
    } else {
        e[3] = g[1];
        e[4] = g[0];
    }
}

static void stress_of(double lam, double mu, const double e[6], double s[6]) {
    const double th = e[0] + e[1] + e[2];
    for (int i = 0; i < 3; ++i) {
        s[i] = lam * th + 2.0 * mu * e[i];
        s[3 + i] = mu * e[3 + i];
    }
}

/* Invert a small SPD matrix in place (Gauss-Jordan); 0 or -1. */
static int invert(int n, double *a) {
    double *inv = (double *)calloc((size_t)n * n, sizeof(double));
    if (!inv) {
        return -1;
    }
    for (int i = 0; i < n; ++i) {
        inv[i * n + i] = 1.0;
    }
    for (int c = 0; c < n; ++c) {
        int piv = c;
        for (int r = c + 1; r < n; ++r) {
            piv = fabs(a[r * n + c]) > fabs(a[piv * n + c]) ? r : piv;
        }
        if (fabs(a[piv * n + c]) < 1e-300) {
            free(inv);
            return -1;
        }
        for (int k = 0; k < n; ++k) {
            double t = a[c * n + k];
            a[c * n + k] = a[piv * n + k];
            a[piv * n + k] = t;
            t = inv[c * n + k];
            inv[c * n + k] = inv[piv * n + k];
            inv[piv * n + k] = t;
        }
        const double d = a[c * n + c];
        for (int k = 0; k < n; ++k) {
            a[c * n + k] /= d;
            inv[c * n + k] /= d;
        }
        for (int r = 0; r < n; ++r) {
            if (r != c) {
                const double f = a[r * n + c];
                for (int k = 0; k < n; ++k) {
                    a[r * n + k] -= f * a[c * n + k];
                    inv[r * n + k] -= f * inv[c * n + k];
                }
            }
        }
    }
    memcpy(a, inv, (size_t)n * n * sizeof(double));
    free(inv);
    return 0;
}

int sm_fe_element(const double h[3], double lam, double mu, double alpha, int incompatible,
                  double *ke, double *ge, double *ce) {
    enum { NT = NDOF + NINC };
    double K[NT * NT];
    memset(K, 0, sizeof K);
    const double gp = 1.0 / sqrt(3.0);
    const double detj = h[0] * h[1] * h[2] / 8.0;
    for (int g = 0; g < 8; ++g) {
        double dn[8][3], db[3][3];
        derivs(h, (g & 1) ? gp : -gp, (g & 2) ? gp : -gp, (g & 4) ? gp : -gp, dn, db);
        double B[NT][6], DB[NT][6];
        for (int a = 0; a < 8; ++a) {
            for (int c = 0; c < 3; ++c) {
                strain_col(c, dn[a], B[3 * a + c]);
            }
        }
        for (int q = 0; q < 3; ++q) {
            for (int c = 0; c < 3; ++c) {
                strain_col(c, db[q], B[NDOF + 3 * q + c]);
            }
        }
        for (int i = 0; i < NT; ++i) {
            stress_of(lam, mu, B[i], DB[i]);
        }
        for (int i = 0; i < NT; ++i) {
            for (int j = 0; j < NT; ++j) {
                double s = 0.0;
                for (int k = 0; k < 6; ++k) {
                    s += B[i][k] * DB[j][k];
                }
                K[i * NT + j] += s * detj;
            }
        }
    }
    /* condense the bubbles: K_uu - K_ua K_aa^-1 K_au */
    double Kaa[NINC * NINC];
    for (int i = 0; i < NINC; ++i) {
        for (int j = 0; j < NINC; ++j) {
            Kaa[i * NINC + j] = K[(NDOF + i) * NT + NDOF + j];
        }
    }
    if (incompatible && invert(NINC, Kaa) != 0) {
        return -1;
    }
    for (int i = 0; i < NDOF; ++i) {
        for (int j = 0; j < NDOF; ++j) {
            double s = K[i * NT + j];
            for (int p = 0; incompatible && p < NINC; ++p) {
                for (int q = 0; q < NINC; ++q) {
                    s -= K[i * NT + NDOF + p] * Kaa[p * NINC + q] * K[(NDOF + q) * NT + j];
                }
            }
            ke[i * NDOF + j] = s;
        }
    }
    /* thermal load of a unit temperature rise: (3 lambda + 2 mu) alpha int B^T m dV (the
     * bubbles' share integrates to zero); its energy constant 1/2 int eps_th D eps_th dV */
    const double kb = (3.0 * lam + 2.0 * mu) * alpha;
    for (int a = 0; a < 8; ++a) {
        /* int dN_a/dx_c dV over the brick: the face average of N_a times the face area */
        for (int c = 0; c < 3; ++c) {
            const double s = (a >> c) & 1 ? 1.0 : -1.0;
            const double area = h[0] * h[1] * h[2] / h[c];
            ge[3 * a + c] = kb * s * 0.25 * area;
        }
    }
    *ce = 0.5 * 3.0 * (3.0 * lam + 2.0 * mu) * alpha * alpha * h[0] * h[1] * h[2];
    return 0;
}

void sm_fe_centre_strain(const double h[3], const double *ue, double e[6]) {
    double dn[8][3], db[3][3];
    derivs(h, 0.0, 0.0, 0.0, dn, db);
    memset(e, 0, 6 * sizeof(double));
    for (int a = 0; a < 8; ++a) {
        for (int c = 0; c < 3; ++c) {
            double col[6];
            strain_col(c, dn[a], col);
            for (int k = 0; k < 6; ++k) {
                e[k] += col[k] * ue[3 * a + c];
            }
        }
    }
}
