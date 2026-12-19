#!/usr/bin/env python3
"""Host regression tests for the KhiCAS/giac port additions.

Build the probe first with tools/build_giac_host.sh, then run this script.
Each expression is evaluated in a fresh process so a crash is reported at the
offending case instead of losing the remaining output.
"""
import pathlib
import subprocess
import sys

ROOT = pathlib.Path(__file__).resolve().parent.parent
EXE = pathlib.Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "tools" / "giac-host" / "build" / "giac_host.exe"

CASES = [
    # evalf software high precision (15-120 significant digits)
    ("evalf(pi,20)", "3.1415926535897932385"),
    ("evalf(pi,50)", "3.1415926535897932384626433832795028841971693993751"),
    ("evalf(pi,120)", "3.14159265358979323846264338327950288419716939937510582097494459230781640628620899862803482534211706798214808651328230665"),
    ("evalf(sqrt(2),20)", "1.4142135623730950488"),
    ("evalf(exp(1),20)", "2.7182818284590452354"),
    ("evalf(ln(2),20)", "0.69314718055994530942"),
    ("evalf(sin(1),20)", "0.84147098480789650665"),
    ("evalf(cos(1),20)", "0.5403023058681397174"),
    ("evalf(atan(1),20)", "0.78539816339744830962"),
    ("evalf(asin(1/2),20)", "0.52359877559829887308"),
    ("evalf(2^(1/3),20)", "1.2599210498948731648"),
    ("evalf(3/1,30)", "3"),
    ("evalf(euler_gamma,20)", "0.57721566490153286061"),
    # ordinary symbolic paths that must not be affected by USER dispatch
    ("sin(pi/6)", "1/2"),
    ("ln(exp(2))", "2"),
    ("simplify((x^2-1)/(x-1))", "x+1"),
    ("integrate(1/(1+x^2),x)", "atan(x)"),
    # quaternion user object
    ("quaternion(1,2,3,4)", "quaternion(1,2,3,4)"),
    ("quaternion(1,2,3,4)+quaternion(1,1,1,1)", "quaternion(2,3,4,5)"),
    ("quaternion(1,2,3,4)*quaternion(1,1,1,1)", "quaternion(-8,2,6,4)"),
    ("quaternion(0,1,0,0)*quaternion(0,0,1,0)", "quaternion(0,0,0,1)"),
    ("conj(quaternion(1,2,3,4))", "quaternion(1,-2,-3,-4)"),
    ("re(quaternion(1,2,3,4))", "1"),
    ("abs(quaternion(3,4,0,0))", "5"),
    ("abs(quaternion(1,2,3,4))", "sqrt(30)"),
    ("quaternion(1,2,3,4)^2", "quaternion(-28,4,6,8)"),
    ("quaternion(1,2,3,4)^-1", "quaternion(1/30,-1/15,-1/10,-2/15)"),
    ("quaternion(1,2,3,4)/quaternion(1,2,3,4)", "1"),
    ("2*quaternion(1,2,3,4)", "quaternion(2,4,6,8)"),
    ("quaternion(1,2,3,4)+2", "quaternion(3,2,3,4)"),
    ("quaternion(1,2,3,4)==1", "false"),
    # restored special functions and linear algebra shortcut
    ("igamma(1,2)", "-1/exp(2)+1"),
    ("igamma(1,0)", "0"),
    ("evalf(igamma(1,2))", "0.864665"),
    ("svl([[3,0],[0,4]])", "[3.0, 4.0]"),
    ("svl([[1,2],[3,4]])", "[0.365966, 5.46499]"),
    # newly exposed/ported upstream functions (lgamma/ugamma/harmonic/is_matrix/LambertW)
    ("lgamma(5)", "ln(24)"),
    ("evalf(lgamma(5))", "3.17805"),
    ("evalf(ugamma(2,3))", "0.199148"),
    ("harmonic(3)", "11/6"),
    ("harmonic(2,3)", "49/36"),
    ("harmonic(3,2)", "9/8"),
    ("harmonic(2,inf)", "pi^2/6"),
    ("is_matrix([[1,2],[3,4]])", "true"),
    ("is_matrix([1,2])", "false"),
    ("LambertW(1.0)", "0.567143"),
    ("LambertW(-0.1,-1)", "-3.57715"),
    ("LambertW(exp(1))", "1"),
    ("diff(LambertW(x),x)", "LambertW(x)/x/(1+LambertW(x))"),
    ("taylor(LambertW(x),x,4,0)", "x-x^2+3/2*x^3-8/3*x^4"),
    ("evalf(LambertW(1),20)", "0.567143290409783873"),
    ("evalf(LambertW(1),50)", "0.56714329040978387299996866221035554975381578718651"),
    ("evalf(LambertW(-1/10),20)", "-0.11183255915896296483"),
    ("evalf(LambertW(-1/10,-1),20)", "-3.5771520639572972184"),
    ("evalf(LambertW(1/2),20)", "0.35173371124919582602"),
    # Cephes-backed real Airy and integer-order Bessel functions
    ("Airy_Ai(0)", "0.355028"),
    ("Airy_Ai(1)", "0.135292"),
    ("Airy_Ai(-1.0)", "0.535561"),
    ("Airy_Bi(1)", "1.20742"),
    ("Airy_Ai(x)", "Airy_Ai(x)"),
    ("BesselJ(0,1)", "0.765198"),
    ("BesselJ(1,1)", "0.440051"),
    ("BesselJ(3,50)", "0.0927348"),
    ("BesselJ(-1,1)", "-0.440051"),
    ("BesselY(0,1)", "0.088257"),
    ("BesselY(2,10)", "-0.00586808"),
    ("BesselI(1,1)", "0.565159"),
    ("BesselI(10,-20)", "3.5402e6"),
    ("BesselK(0,1)", "0.421024"),
    ("BesselK(1,1)", "0.601907"),
    ("BesselK(10,10)", "0.00161426"),
    ("BesselK(50,50)", "4.00601e-13"),
    ("besselJ([1,0])", "0.765198"),
    ("besselK([1,0])", "0.421024"),
    ("BesselJ(2,x)", "BesselJ(2,x)"),
    # Cephes misc: Fresnel, Si/Ci, Shi/Chi, Ei/En, Dawson, polylog (_p42)
    ("FresnelS(1)", "0.438259"),
    ("FresnelC(1)", "0.779893"),
    ("FresnelS(-1)", "-0.438259"),
    ("Si(1)", "0.946083"),
    ("Ci(1)", "0.337404"),
    ("Si(-1)", "-0.946083"),
    ("Shi(1)", "1.05725"),
    ("Chi(1)", "0.837867"),
    ("Shi(-1)", "-1.05725"),
    ("Chi(-1)", "0.837867"),
    ("Dawson(1)", "0.53808"),
    ("Dawson(-2)", "-0.30134"),
    ("Ei(1)", "1.89512"),
    ("Ei(-1)", "-0.219384"),
    ("Si(x)", "Si(x)"),
    ("Ci(0)", "Ci(0)"),
    ("Ei(0)", "Ei(0)"),
    ("Chi(0)", "Chi(0)"),
    ("expn(1,2)", "0.0489005"),
    ("expn(2,1)", "0.148496"),
    ("expn(0,1)", "0.367879"),
    ("expn(3,0)", "0.5"),
    ("polylog(2,0.5)", "0.582241"),
    ("polylog(3,0.5)", "0.537213"),
    ("polylog(4,0.5)", "0.517479"),
    ("polylog(2,-1)", "-0.822467"),
    ("polylog(3,1)", "1.20206"),
    ("polylog(2,0.9)", "1.29971"),
    ("polylog(1,0.5)", "0.693147"),
    ("polylog(0,0.5)", "1.0"),
    ("polylog(-1,0.5)", "2.0"),
    ("polylog(2,-2)", "-1.43675"),
    ("polylog(2,2)", "2.4674-2.17759*i"),
    # Cephes ellf: complete/incomplete elliptic integrals and Jacobi functions
    ("EllipticK(0)", "1.5708"),
    ("EllipticK(0.5)", "1.85407"),
    ("EllipticK(0.9)", "2.57809"),
    ("EllipticK(1)", "EllipticK(1)"),
    ("EllipticK(2)", "EllipticK(2)"),
    ("EllipticE(0)", "1.5708"),
    ("EllipticE(0.5)", "1.35064"),
    ("EllipticE(1)", "1.0"),
    ("EllipticF(pi/3,0.5)", "1.14243"),
    ("EllipticE(pi/3,0.5)", "0.964951"),
    ("EllipticF(pi/2,0.5)", "1.85407"),
    ("EllipticF(pi/2,1)", "EllipticF(pi/2,1)"),
    ("EllipticF(0.5,1)", "0.522238"),
    ("EllipticE(pi/3,1)", "0.866025"),
    ("JacobiSN(1,0.5)", "0.803002"),
    ("JacobiCN(1,0.5)", "0.595977"),
    ("JacobiDN(1,0.5)", "0.823161"),
    ("JacobiAM(1,0.5)", "0.932315"),
    ("JacobiSN(2,0.8)", "0.993275"),
    ("JacobiSN(-1,0.5)", "-0.803002"),
    ("JacobiCN(-1,0.5)", "0.595977"),
    ("JacobiSN(1,0)", "0.841471"),
    ("JacobiSN(1,1)", "0.761594"),
    ("JacobiSN(0,0.5)", "0.0"),
    ("EllipticK(x)", "EllipticK(x)"),
    ("JacobiSN(x,0.5)", "JacobiSN(x,0.5)"),
    ("EllipticE(x)", "EllipticE(x)"),
    ("EllipticE([0,0.5,1])", "[1.5708, 1.35064, 1.0]"),
    # _p44: Li logarithmic integral (upstream _Li = Ei(ln x), Cephes Ei numeric)
    ("Li(2)", "1.04516"),
    ("Li(0.5)", "-0.378671"),
    ("Li(1.5)", "0.125065"),
    ("Li([2,3])", "[1.04516, 2.16359]"),
    ("Li(x)", "Ei(ln(x))"),
    # _p44: natural polynomial spline (upstream pure-symbolic _spline)
    ("spline([0,1,2],[1,3,0],1.5)", "1.96875"),
    ("spline([0,1,2],[1,3,0],0.5)", "2.46875"),
    ("spline([0,1,2],[1,3,0],[0.5,1.5])", "[2.46875, 1.96875]"),
    ("spline([0,1,2],[1,3,0],x,3)", "[-5/4*x^3+13/4*x+1, 5/4*(x-1)^3-15/4*(x-1)^2-1/2*(x-1)+3]"),
    ("spline([0,1,2],[1,3,0],x,2)", "[2*x^2+1, -7*(x-1)^2+4*(x-1)+3]"),
    # _p44: linear upstream lsq/LSQ and nonlinear lsq via Cephes lmdif
    ("lsq([a*0+b-1,a*1+b-4,a*2+b-7],[a,b],[0,0])", "[3.0, 1.0]"),
    ("lsq([a*0+b-1,a*1+b-4,a*2+b-8],[a,b],[0,0])", "[3.5, 0.833333]"),
    ("lsq([a*exp(b*0)-2,a*exp(b*1)-2*exp(1),a*exp(b*2)-2*exp(2)],[a,b],[1,0.5])", "[2.0, 1.0]"),
    ("lsq([1-a,10*(b-a^2)],[a,b],[-3,2])", "[1.0, 1.0]"),
    ("lsq([0,1,2],[1,4,7],[1,x])", "[1, 3]"),
    ("LSQ([0,1,2],[1,4,7],[1,x])", "[1, 3]"),
    # _p44: Cephes cpolylog complex values and principal real x>1 branch
    ("evalf(polylog(2,0.5+0.5*i))", "0.453985+0.643767*i"),
    ("polylog(2,0.5+0.5*i)", "0.453985+0.643767*i"),
    ("evalf(polylog(3,0.5+0.5*i))", "0.48616+0.570077*i"),
    ("evalf(polylog(2,2.0+1.0*i))", "1.18669+2.40774*i"),
    ("evalf(polylog(2,2))", "2.4674-2.17759*i"),
    ("evalf(polylog(1,2))", "-3.14159*i"),
    ("polylog(2,i)", "-0.205617+0.915966*i"),
    ("polylog(-1,0.5+0.5*i)", "-1.0+i"),
    ("polylog(0,0.5+0.5*i)", "i"),
    ("evalf(polylog(5,-4+2*i))", "-3.69814+1.68641*i"),
    ("polylog(2,x)", "polylog(2,x)"),
    # Software high precision complex evalf (real and imaginary parts are
    # both stored as fixed-point _FRACs, printed as decimals).
    ("evalf(pi+i,20)", "3.1415926535897932385+i"),
    ("evalf(exp(i),20)", "0.5403023058681397174+0.84147098480789650665*i"),
    ("evalf(ln(-1),20)", "3.1415926535897932385*i"),
    ("evalf(sqrt(-2),20)", "1.4142135623730950488*i"),
    ("evalf(1/2+i/3,20)", "0.5+0.33333333333333333333*i"),
    ("evalf(ln(1/2+i/3),20)", "-0.50928479049728663279+0.58800260354756755125*i"),
    ("evalf(asin(1/2+i/3),20)", "0.48683705132529502949+0.36873885093217392382*i"),
    ("evalf(atan(1+i),20)", "1.0172219678978513677+0.40235947810852509365*i"),
    ("evalf(1/(3+4*i),20)", "0.12-0.16*i"),
    ("evalf((1+i)^(2+i),20)", "-0.30974350492849355638+0.85765801258873569865*i"),
    ("evalf(3-2*i,20)", "3-2*i"),
    ("evalf(LambertW(-1/2),15)", "-0.794023632344689+0.770111750510379*i"),
    ("evalf(LambertW(i),15)", "0.374699020737117+0.576412723031435*i"),
    # _p45 usability: spline endpoints/extrapolation and lsq weights/fixed/info options.
    ("spline([0,1,2],[1,3,0],0,3)", "1"),
    ("spline([0,1,2],[1,3,0],2,3)", "0"),
    ("spline([0,1,2],[1,3,0],-1,3)", "undef"),
    ("spline([0,1,2],[1,3,0],-1,3,1)", "-1"),
    ("spline([0,1,2],[1,3,0],[0,1,2,3],3,1)", "[1, 3, 0, -3]"),
    ("lsq([1-a,10*(b-a^2)],[a,b],[-3,2],fixed=[2])", "[-1.41119, 2.0]"),
    ("lsq([1-a,10*(b-a^2)],[a,b],[-3,2],fixed=[b])", "[-1.41119, 2.0]"),
    ("lsq([a*0+b-1,a*1+b-4,a*2+b-8],[a,b],[0,0],weights=[1,1,10])", "[3.58824, 0.803922]"),
    ("lsq([a*0+b-1,a*1+b-4,a*2+b-8],[a,b],[0,0],info=1)[1]", "[1, 7, 0.235702, 0.333333]"),
    # _p45 plot3d: a height-field marker payload for the native 3D renderer.
    ("type(plot3d(x^2+y^2,x=-1..1,y=-1..1))", "algebraic"),
    ("plot3d(x^2+y^2,x=-1..1,y=-1..1)[1][1]", "21"),
    ("plot3d(x^2+y^2,x=-1..1,y=-1..1)[1][2]", "21"),
    ("plot3d(x^2+y^2,x=-1..1,y=-1..1)[1][3]", "-1.0"),
    # _p46 generalized 3D scenes: parametric mesh, implicit isosurface, contour curves and plot3d overloads.
    ("plotparam3d([cos(u)*cos(v),sin(u)*cos(v),sin(v)],u=-pi..pi,v=-pi/2..pi/2,grid=9)[1][1]", "81"),
    ("plotparam3d([cos(u)*cos(v),sin(u)*cos(v),sin(v)],u=-pi..pi,v=-pi/2..pi/2,grid=9)[1][2]", "64"),
    ("plotparam3d([u,v,u^2-v^2],u=-1..1,v=-1..1,grid=9)[1][1]", "81"),
    ("implicitplot3d(x^2+y^2+z^2-1,x=-1.5..1.5,y=-1.5..1.5,z=-1.5..1.5,grid=9)[1][1]", "386"),
    ("implicitplot3d(x^2+y^2+z^2-1,x=-1.5..1.5,y=-1.5..1.5,z=-1.5..1.5,grid=9)[1][2]", "768"),
    ("implicitplot3d(x^2+y^2+z^2=1,x=-1.5..1.5,y=-1.5..1.5,z=-1.5..1.5,grid=9)[1][2]", "768"),
    ("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=6,grid=15)[1][1]", "448"),
    ("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=6,grid=15)[1][2]", "224"),
    ("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=6,grid=15)[1][3]", "6"),
    ("plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,levels=2,grid=6)[1][10]", "0.517415"),
    ("plot3d([cos(u)*cos(v),sin(u)*cos(v),sin(v)],u=-pi..pi,v=-pi/2..pi/2,grid=7)[1][1]", "49"),
    ("plot3d(x^2+y^2+z^2=1,x=-1.5..1.5,y=-1.5..1.5,z=-1.5..1.5,grid=7)[1][2]", "360"),
    ("type(plotcontour3d(sin(x)*cos(y),x=-3..3,y=-3..3,grid=9))", "algebraic"),

    # _p47: Jacobi/Gegenbauer, logistic/lognormal distributions, real-order Bessel, HP erf/erfc
    ("JacobiP(0,0,0,x)", "1"),
    ("JacobiP(1,0,0,x)", "x"),
    ("JacobiP(2,0,0,x)", "3/2*x^2-1/2"),
    ("JacobiP(3,1,2,x)", "21/2*x^3-7/2*x^2-7/2*x+1/2"),
    ("evalf(JacobiP(3,1,2,0.5))", "-0.8125"),
    ("evalf(JacobiP(4,0.5,0.5,0.3))", "0.0244125"),
    ("Gegenbauer(0,2,x)", "1"),
    ("Gegenbauer(2,1,x)", "4*x^2-1"),
    ("Gegenbauer(3,2,x)", "32*x^3-12*x"),
    ("evalf(Gegenbauer(3,2,0.5))", "-2.0"),
    ("evalf(logisticd(0))", "0.25"),
    ("evalf(logisticd(0,2,3))", "0.0747191"),
    ("evalf(logisticd_cdf(0))", "0.5"),
    ("evalf(logisticd_cdf(2,2,3))", "0.5"),
    ("evalf(logisticd_icdf(0.75))", "1.09861"),
    ("evalf(lognormald(1))", "0.398942"),
    ("evalf(lognormald(2,0.5,0.7))", "0.274315"),
    ("evalf(lognormald_cdf(1))", "0.5"),
    ("evalf(lognormald_cdf(2,0.5,0.7))", "0.608697"),
    ("evalf(lognormald_icdf(0.5))", "1.0"),
    ("evalf(lognormald_icdf(0.9))", "3.60222"),
    ("evalf(BesselJ(0.5,1))", "0.671397"),
    ("evalf(BesselJ(1.5,2))", "0.491294"),
    ("evalf(BesselJ(-0.5,1))", "0.431099"),
    ("evalf(BesselY(0.5,1))", "-0.431099"),
    ("evalf(BesselY(1.5,2))", "-0.395623"),
    ("evalf(BesselI(0.5,1))", "0.937675"),
    ("evalf(BesselI(-0.5,1))", "1.2312"),
    ("evalf(BesselK(0.5,1))", "0.461069"),
    ("evalf(BesselK(1.5,1))", "0.922137"),
    ("evalf(BesselK(2.5,2))", "0.389798"),
    ("evalf(erf(1),20)", "0.84270079294971486934"),
    ("evalf(erf(2),20)", "0.99532226501895273416"),
    ("evalf(erfc(1),20)", "0.15729920705028513066"),
    ("evalf(erfc(3),20)", "0.000022090496998585441373"),
    ("evalf(erf(-1),20)", "-0.84270079294971486934"),
    ("evalf(erfc(-1),20)", "1.8427007929497148693"),

    # _p48: function -> table sampling, table -> plot markers, 2D heatmap markers/colormaps
    ("size(sampletable(x^2,x=0..2,stepsize=0.5))", "5"),
    ("sampletable(x^2,x=0..2,stepsize=0.5)[1]", "[0.5, 0.25]"),
    ("sampletable(x^2,x=0..2,stepsize=0.5)[2][0]", "1.0"),
    ("sampletable(x^2,x=0..2,stepsize=0.5)[3][1]", "2.25"),
    ("sampletable(x^2,x=0..2,0.5)[1][1]", "0.25"),
    ("sampletable(sin(x),x=0..pi,n=4)[3][1]", "0.707107"),
    ("sampletable(x^2,x=0..2,stepsize=0.1)[1]", "[0.1, 0.01]"),
    ("sampletable(x^2,x=-1..1,stepsize=0.5)[1]", "[-0.5, 0.25]"),
    ("tableplot([[0,0],[1,1],[2,4]])", "pnt(pnt[[\"__tableplot__\", 3.0, 1.0, 0.0, 1.0, 2.0, 0.0, 1.0, 4.0], 0])"),
    ("tableplot([[0,0,1],[1,1,2],[2,4,3]])", "pnt(pnt[[\"__tableplot__\", 3.0, 2.0, 0.0, 1.0, 2.0, 0.0, 1.0, 4.0, 1.0, 2.0, 3.0], 0])"),
    ("heatmap([[1,2],[3,4]])", "pnt(pnt[[\"__heatmap__\", 2.0, 2.0, 0.0, 0.0, 1.0, 0.0, 1.0, 1.0, 4.0, 3.0, 4.0, 1.0, 2.0], 0])"),
    ("heatmap([[1,2],[3,4]],cmap=plasma)", "pnt(pnt[[\"__heatmap__\", 2.0, 2.0, 1.0, 0.0, 1.0, 0.0, 1.0, 1.0, 4.0, 3.0, 4.0, 1.0, 2.0], 0])"),
    ("heatmap([[1,2],[3,4]],cmap=turbo,zmin=0,zmax=5)", "pnt(pnt[[\"__heatmap__\", 2.0, 2.0, 6.0, 0.0, 1.0, 0.0, 1.0, 0.0, 5.0, 3.0, 4.0, 1.0, 2.0], 0])"),
    ("plotheatmap([[1,2],[3,4]],cmap=gray)", "pnt(pnt[[\"__heatmap__\", 2.0, 2.0, 7.0, 0.0, 1.0, 0.0, 1.0, 1.0, 4.0, 3.0, 4.0, 1.0, 2.0], 0])"),
    ("heatmap(x+y,x=0..2,y=0..1,nx=3,ny=2)", "pnt(pnt[[\"__heatmap__\", 3.0, 2.0, 0.0, 0.0, 2.0, 0.0, 1.0, 0.0, 3.0, 0.0, 1.0, 2.0, 1.0, 2.0, 3.0], 0])"),
    ("heatmap(x+y,x=0..2,y=0..1,nx=3,ny=2,cmap=coolwarm)", "pnt(pnt[[\"__heatmap__\", 3.0, 2.0, 5.0, 0.0, 2.0, 0.0, 1.0, 0.0, 3.0, 0.0, 1.0, 2.0, 1.0, 2.0, 3.0], 0])"),
]

SEQUENCES = [
    # _p45 deterministic TinyMT32 stream: same seed => same draws, without replacement sample, weighted sample.
    (["srand(12345)", "randstate()", "rand(100)", "rand(100)", "rand(100)", "randperm(6)",
      "sample([1,2,3,4,5],3,false)", "sample([1,2,3],6,[1,2,3],true)", "rand()"],
     ["12345", "[12345, 1195025823, 95432512, 2087333467, -719576929, -1888480786, -59179233, 932445695]",
      "80", "84", "36", "[1, 4, 3, 5, 0, 2]", "[3, 1, 2]", "[3, 2, 3, 3, 3, 1]", "0.304905"]),
    # randstate() saved and srand(state) restores the exact subsequent stream.
    (["srand(12345)", "st:=randstate()", "rand(100)", "rand(100)", "srand(st)", "rand(100)", "rand(100)"],
     ["12345", "[12345, 1195025823, 95432512, 2087333467, -719576929, -1888480786, -59179233, 932445695]",
      "80", "84", "[12345, 1195025823, 95432512, 2087333467, -719576929, -1888480786, -59179233, 932445695]", "80", "84"]),
]
def main():
    if not EXE.exists():
        print("missing %s; run bash tools/build_giac_host.sh first" % EXE, file=sys.stderr)
        return 2
    total = len(CASES) + sum(len(exprs) for exprs, expected in SEQUENCES)
    failed = 0
    for expr, expected in CASES:
        try:
            p = subprocess.run([str(EXE), expr], stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=120)
        except subprocess.TimeoutExpired:
            print("TIMEOUT", expr)
            failed += 1
            continue
        out = p.stdout.decode("utf-8", "replace").strip()
        got = out.split("\t=>\t", 1)[1].strip() if "\t=>\t" in out else out
        if p.returncode != 0 or got != expected:
            print("FAIL", expr, "=>", repr(got), "expected", repr(expected),
                  "rc=%d" % p.returncode)
            if p.stderr:
                print(p.stderr.decode("utf-8", "replace").strip()[:500])
            failed += 1
        else:
            print("PASS", expr, "=>", got)
    for exprs, expected in SEQUENCES:
        try:
            p = subprocess.run([str(EXE)] + exprs, stdout=subprocess.PIPE,
                               stderr=subprocess.PIPE, timeout=120)
        except subprocess.TimeoutExpired:
            print("TIMEOUT", exprs)
            failed += len(exprs)
            continue
        lines = p.stdout.decode("utf-8", "replace").strip().splitlines()
        got = [ln.split("\t=>\t", 1)[1].strip() if "\t=>\t" in ln else ln for ln in lines]
        if p.returncode != 0 or got != expected:
            print("FAIL sequence", exprs, "rc=%d" % p.returncode)
            for i in range(max(len(got), len(expected))):
                g = got[i] if i < len(got) else "<missing>"
                e = expected[i] if i < len(expected) else "<none>"
                if g != e:
                    print("  [%d] got %r expected %r" % (i, g, e))
            if p.stderr:
                print(p.stderr.decode("utf-8", "replace").strip()[:500])
            failed += max(1, sum(1 for i in range(max(len(got), len(expected))) if (got[i] if i < len(got) else None) != (expected[i] if i < len(expected) else None)))
        else:
            for e, g in zip(exprs, got):
                print("PASS", e, "=>", g)
    print("%d/%d passed" % (total - failed, total))
    return 1 if failed else 0

if __name__ == "__main__":
    raise SystemExit(main())
