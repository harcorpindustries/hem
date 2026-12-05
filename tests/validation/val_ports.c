/*
 * Validation: lumped sheet ports and S-parameters on a parallel-plate line.
 *
 * PEC plates at z = 0 and z = h, periodic in y (an infinitely wide TEM line of
 * impedance Z = eta h / W per period W), CPML at both x ends. Two sheet ports
 * (Thevenin sources with internal resistance R spanning the full cross-section)
 * are placed L apart, so each port is a shunt element on an infinite line:
 *
 *   port 1 --- line Z, length L --- port 2,   line continues (matched) beyond both ports
 *
 * With beta from the exact discrete dispersion of the Yee scheme along x,
 *   node 2 load  Y2 = 1/R + 1/Z,  G2 = (1/Y2 - Z) / (1/Y2 + Z)
 *   Zin  = Z (1 + G2 e^{-2j beta L}) / (1 - G2 e^{-2j beta L}),  Z1 = Z || Zin
 *   V1 = Vs Z1 / (Z1 + R),   V2 = V1 (1 + G2) e^{-j beta L} / (1 + G2 e^{-2j beta L})
 *   S11 = (2 V1 - Vs) / Vs,  S21 = 2 V2 / Vs
 * Tolerances: |S| within 0.02, phase of S21 within 2 degrees, 1-8 GHz.
 *
 * usage: val_ports [--gpu]
 */
#include "hem/scene.h"
#include "fdtd/sparams.h"
#include "scene_util.h"
#include "val_common.h"

#include <math.h>

#define CELL  1.0e-3
#define NY    4
#define NZ    8
#define LX    0.30
#define X1    0.10
#define X2    0.20
#define RPORT 300.0

typedef struct Cx {
    double re, im;
} Cx;
static Cx cx(double r, double i) {
    Cx c;
    c.re = r;
    c.im = i;
    return c;
}
static Cx cadd(Cx a, Cx b) {
    return cx(a.re + b.re, a.im + b.im);
}
static Cx csub(Cx a, Cx b) {
    return cx(a.re - b.re, a.im - b.im);
}
static Cx cmul(Cx a, Cx b) {
    return cx(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static Cx cdiv(Cx a, Cx b) {
    double d = b.re * b.re + b.im * b.im;
    return cx((a.re * b.re + a.im * b.im) / d, (a.im * b.re - a.re * b.im) / d);
}
static Cx cexpj(double ph) {
    return cx(cos(ph), sin(ph));
}

int main(int argc, char **argv) {
    const int use_gpu = val_parse_gpu(argc, argv);
    HemScene s;
    hem_scene_init(&s);
    tu_set_domain(&s, 0, 0, 0, LX, NY * CELL, NZ * CELL, CELL);
    s.steps = 4000;
    s.courant = 0.99;
    s.boundary[HEM_FACE_XMIN] = s.boundary[HEM_FACE_XMAX] = HEM_BC_CPML;
    s.boundary[HEM_FACE_YMIN] = s.boundary[HEM_FACE_YMAX] = HEM_BC_PERIODIC;
    s.pml.cells = 12;
    for (int p = 0; p < 2; ++p) {
        HemPort port;
        memset(&port, 0, sizeof port);
        snprintf(port.name, sizeof port.name, "P%d", p + 1);
        port.axis = 2;
        port.min[0] = port.max[0] = p == 0 ? X1 : X2;
        port.min[1] = 0.0;
        port.max[1] = NY * CELL;
        port.min[2] = 0.0;
        port.max[2] = NZ * CELL;
        port.impedance = RPORT;
        port.wave.type = HEM_WAVE_GAUSSIAN;
        port.wave.f_max = 12e9;
        port.wave.amplitude = 1.0;
        hem_scene_add_port(&s, &port);
    }
    s.sparams.nfreq = 8;
    s.sparams.f_start = 1e9;
    s.sparams.f_stop = 8e9;

    char err[256];
    HemSParams sp;
    double t0 = hem_clock_seconds();
    if (hem_sparams_compute(&s, use_gpu, &sp, err, sizeof err) != 0) {
        fprintf(stderr, "sparams: %s\n", err);
        return 1;
    }
    printf("S-parameter sweep (%s): %.2f s\n", use_gpu ? "gpu" : "cpu", hem_clock_seconds() - t0);

    const double eta = HEM_MU0 * HEM_C0;
    const double Z = eta * (NZ * CELL) / (NY * CELL);
    const double dt = hem_scene_dt(&s), L = X2 - X1;
    int failures = 0;
    char md[2048];
    int len = snprintf(md, sizeof md,
                       "### Sheet ports on a parallel-plate line, Z = %.1f ohm, R = %.0f ohm "
                       "(%s)\n\n| f GHz | abs S11 / exact | abs S21 / exact | arg S21 err deg | "
                       "result |\n|---|---|---|---|---|\n",
                       Z, RPORT, use_gpu ? "GPU" : "CPU");
    for (int fi = 0; fi < sp.nfreq; ++fi) {
        const double f = sp.freq[fi];
        const double w = 2.0 * 3.14159265358979323846 * f;
        const double beta = 2.0 / CELL * asin(CELL / (HEM_C0 * dt) * sin(0.5 * w * dt));
        const double ZL2 = 1.0 / (1.0 / RPORT + 1.0 / Z);
        const Cx G2 = cx((ZL2 - Z) / (ZL2 + Z), 0.0);
        const Cx e2 = cmul(G2, cexpj(-2.0 * beta * L));
        const Cx Zin = cmul(cx(Z, 0.0), cdiv(cadd(cx(1, 0), e2), csub(cx(1, 0), e2)));
        const Cx Z1 = cdiv(cmul(cx(Z, 0), Zin), cadd(cx(Z, 0), Zin));
        const Cx V1 = cdiv(Z1, cadd(Z1, cx(RPORT, 0)));
        const Cx V2 =
            cdiv(cmul(cmul(V1, cadd(cx(1, 0), G2)), cexpj(-beta * L)), cadd(cx(1, 0), e2));
        const Cx S11x = csub(cmul(cx(2, 0), V1), cx(1, 0));
        const Cx S21x = cmul(cx(2, 0), V2);
        const double s11 = hypot(sp.s[fi][0][0][0], sp.s[fi][0][0][1]);
        const double s21 = hypot(sp.s[fi][1][0][0], sp.s[fi][1][0][1]);
        const double s11x = hypot(S11x.re, S11x.im), s21x = hypot(S21x.re, S21x.im);
        double dph = atan2(sp.s[fi][1][0][1], sp.s[fi][1][0][0]) - atan2(S21x.im, S21x.re);
        while (dph > 3.14159265358979323846) {
            dph -= 2 * 3.14159265358979323846;
        }
        while (dph < -3.14159265358979323846) {
            dph += 2 * 3.14159265358979323846;
        }
        dph *= 180.0 / 3.14159265358979323846;
        const int pass = isfinite(s11) && isfinite(s21) && fabs(s11 - s11x) < 0.02 &&
                         fabs(s21 - s21x) < 0.02 && fabs(dph) < 2.0;
        failures += !pass;
        printf("f = %.1f GHz  |S11| %.4f (%.4f)  |S21| %.4f (%.4f)  arg S21 err %+.2f deg  %s\n",
               f * 1e-9, s11, s11x, s21, s21x, dph, pass ? "PASS" : "FAIL");
        len += snprintf(md + len, sizeof md - (size_t)len,
                        "| %.1f | %.4f / %.4f | %.4f / %.4f | %+.2f | %s |\n", f * 1e-9, s11, s11x,
                        s21, s21x, dph, pass ? "PASS" : "FAIL");
    }
    /* reciprocity and symmetry of the full matrix */
    double recip = 0.0, sym = 0.0;
    for (int fi = 0; fi < sp.nfreq; ++fi) {
        recip = fmax(recip, hypot(sp.s[fi][1][0][0] - sp.s[fi][0][1][0],
                                  sp.s[fi][1][0][1] - sp.s[fi][0][1][1]));
        sym = fmax(sym, hypot(sp.s[fi][0][0][0] - sp.s[fi][1][1][0],
                              sp.s[fi][0][0][1] - sp.s[fi][1][1][1]));
    }
    const int rs_pass = recip < 1e-3 && sym < 1e-3;
    failures += !rs_pass;
    printf("reciprocity |S21 - S12| %.2e, symmetry |S11 - S22| %.2e  %s\n", recip, sym,
           rs_pass ? "PASS" : "FAIL");
    len += snprintf(md + len, sizeof md - (size_t)len,
                    "| reciprocity / symmetry | %.1e / %.1e | | | %s |\n", recip, sym,
                    rs_pass ? "PASS" : "FAIL");
    val_summary(md);
    hem_sparams_free(&sp);
    hem_scene_free(&s);
    printf("%s\n", failures ? "VALIDATION FAILED" : "VALIDATION PASSED");
    return failures ? 1 : 0;
}
