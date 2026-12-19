# Trimmed Netlib Cephes subset

Source: <https://netlib.org/cephes/> (Cephes Math Library Release 2.8,
June 2000, Copyright 1984–2000 by Stephen L. Moshier).  The Netlib readme
permits free use without support or warranty; original copyright headers in
each file are retained.

The build includes selected kernels from `airy.tgz`, `bessel.tgz`, `misc.tgz`,
`ellf.tgz`, `c9x-complex.tgz` and `linalg.tgz`.  No third-party library is linked.

## Airy and Bessel (real, integer order)

- `airy.c`: Airy Ai and Bi
- `j0.c`, `j1.c`, `jn.c`, `jv.c`, `yn.c`: integer/real-order Bessel J/Y
- `i0.c`, `i1.c`, `iv.c`: modified Bessel I
- `k0.c`, `k1.c`, `kn.c`: modified Bessel K
- `hyperg.c`, `gamma.c`: dependencies of `jv.c`
- `polevl.c`, `chbevl.c`: polynomial/Chebyshev helpers

Local accuracy fixes in the wrappers: integer-order J uses Cephes `jv()`
(the stock `jn()` is documented as unsuitable for large x); negative
orders/arguments use the usual parity relations; K orders above Cephes's
`MAXFAC` (31) use the stable upward recurrence from K0/K1.  Results were
validated against SciPy 1.18 on a host grid (Airy/J/Y/I around 1e-14
relative error, K up to about 2e-10 near Cephes's x=10 crossover).

## Misc special functions (`misc.tgz`)

- `fresnl.c`: Fresnel integrals → `FresnelS(x)`, `FresnelC(x)`
- `sici.c`: sine/cosine integrals → `Si(x)`, `Ci(x)`
- `shichi.c`: hyperbolic sine/cosine integrals → `Shi(x)`, `Chi(x)`
- `dawsn.c`: Dawson integral → `Dawson(x)`
- `ei.c`, `expn.c`: exponential integral → `Ei(x)`, `expn(n,x)`
- `polylog.c` + `spence.c`, `zetac.c`, `fac.c`: real polylogarithm
  → `polylog(n,x)` (integer order `n` in [-1,170], real `x <= 1`)
- `powi()` (Cephes's small integer-power helper, normally in `cmath.tgz`) is
  implemented in `cephes_giac.c` for `polylog.c`.

`Ei(x)` is evaluated for x>0 by `ei.c`; for x<0 the wrapper uses the identity
`Ei(x) = -E1(-x) = -expn(1,-x)`.  `Ci(0)`, `Chi(0)`, `Ei(0)` and other
singular/out-of-domain arguments stay symbolic rather than returning Cephes's
`MAXNUM` sentinel.  The `misc.tgz` files `beta.c`, `psi.c`, `zeta.c`,
`planck.c`, `simpsn.c` and `revers.c` are not included (existing giac
functions cover the first group, the rest are filter/utility routines).

## Elliptic integrals and Jacobi functions (`ellf.tgz`)

- `ellpk.c`, `ellpe.c`: complete K(m), E(m) → `EllipticK(m)`, `EllipticE(m)`
- `ellik.c`, `ellie.c`: incomplete F(phi,m), E(phi,m) →
  `EllipticF(phi,m)`, `EllipticE(phi,m)`
- `ellpj.c`: Jacobi elliptic functions → `JacobiSN(u,m)`, `JacobiCN(u,m)`,
  `JacobiDN(u,m)`, `JacobiAM(u,m)` (amplitude)

All public functions use the standard **parameter** convention `m = k^2`
(not the modulus k).  Cephes's `ellpk(x)`/`ellpe(x)` take the complementary
argument `x = 1-m`; the wrappers perform that conversion, while `ellik`,
`ellie` and `ellpj` already take m.  The real domains are: K/F with
0 <= m < 1 (F also accepts m=1 for |phi| < pi/2), E with 0 <= m <= 1,
and Jacobi functions with real u and 0 <= m <= 1.  Complex/out-of-domain
arguments remain symbolic.  `ellf.c`, the elliptic-filter design demo,
`cmplx.c` and the archive's duplicate `mtherr.c`/`polevl.c`/`const.c` are not
built; the shared helpers/constants come from the existing files above.

## Complex polylogarithm and nonlinear least squares (`c9x-complex.tgz`, `linalg.tgz`)

- `cpolylog.c`: self-contained adaptation of the Cephes complex polylogarithm
  kernel.  It uses local `cpz` helpers instead of C99 complex libm and exposes
  `cephes_giac_cpolylog(n,xr,xi,&yr,&yi)`.  `polylog(n,x)` uses it for complex
  `x` and for real `x>1` (the principal/lower-cut branch), for integer orders
  `n` in [-1,170]; real `x<=1` still uses the real `polylog.c` path.  It
  depends on the existing `powi`, `fac`, `zetac` and `gamma` helpers.
- `lmdif.c`: trimmed from the Cephes C translation of MINPACK `lmdif`
  (Levenberg-Marquardt nonlinear least squares); demo/main and printing code
  removed, modern ANSI prototypes.  Public entry point
  `cephes_giac_lmdif(...)`; residual callback `cephes_giac_lmdif_fcn` is
  supplied by `giac-port/klsq.cc` for the 3-argument nonlinear form
  `lsq(residuals,[variables],[initial])`.  Upstream linear/constrained `lsq`
  and `LSQ` remain in `giac-port/krpn.cc`.

## Glue and build

- `cephes_giac.c`: local constants, silent `mtherr`, `isfinite` glue, the
  `cephes_giac_*` wrappers, and `powi`
- `mconf.h`: include guard plus symbol-renaming macros so Cephes symbols
  do not collide with libc/libm (`cephes_j0`, `cephes_gamma`, ...)
- `giac-port/kcephes_more.cc`: giac argument parsing, domain validation,
  symbolic fallbacks, and registrations for the misc/ellf commands
- `giac-port/kmoyal.cc`: Airy/Bessel registrations

The ESP32 build compiles these as separate C translation units; the host
build script `tools/build_giac_host.sh` compiles them with `gcc`.
