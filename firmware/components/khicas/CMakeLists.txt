# khicas: the KhiCAS application (console, 2D maths editor, menus) on top of
# ce_port, linked with the giac kernel.
#
# The sources live outside firmware/ because they are a patched copy of upstream
# KhiCAS: ti-ce-main/src is the shell, giac-port is the kernel. Keeping them where
# they are makes it obvious which files are ours and which come from upstream.
set(root "${CMAKE_CURRENT_LIST_DIR}/../../..")

set(srcs)
foreach(f
    console textGUI file main mathinput mathedit mathinput_edit mathinput_glue
    mathinput_eval menufr steps showsteps assistant)
  list(APPEND srcs "${root}/ti-ce-main/src/${f}.cc")
endforeach()
# The CE OS layer KhiCAS ships with: os_draw_string/os_fill_rect on top of the
# 8bpp text renderer. Both work unchanged once lcd_Ram is ordinary memory.
list(APPEND srcs
  "${root}/ti-ce-main/src/k_csdk.c"
  "${root}/ti-ce-main/src/graphic.c"
  "${root}/ti-ce-main/src/ascii_font.c")

# The giac kernel.
foreach(f
    first index input_lexer input_parser
    kalg_ext kcsturm kderive kdesolve kezgcd kgauss kgausspol kgen khelp
    kidentificateur kifactor kintg kintgab klin kmaple kmisc kmodfactor kmodpoly
    kdisplay kmoyal kpermu kplot kplot3d kprog krisch krpn kseries ksolve ksubst ksym2poly
    ksymbolic kthreaded kti89 kunary kusual kvecteur kglobal khighprec quater tinymt32
    kcephes_more klsq kp47 kp48)
  list(APPEND srcs "${root}/giac-port/${f}.cc")
endforeach()
# Trimmed Netlib Cephes: real double Airy Ai/Bi and integer-order Bessel.
foreach(f airy j0 j1 jn jv yn i0 i1 iv k0 k1 kn hyperg gamma polevl chbevl cephes_giac
    dawsn ei expn fac fresnl polylog shichi sici spence zetac
    ellie ellik ellpe ellpj ellpk cpolylog lmdif)
  list(APPEND srcs "${root}/giac-port/cephes/${f}.c")
endforeach()
file(GLOB TM_SRCS "${root}/ti-ce-main/src/tommath/*.c")
list(APPEND srcs ${TM_SRCS}
  "${CMAKE_CURRENT_LIST_DIR}/khicas_glue.cc"
  "${CMAKE_CURRENT_LIST_DIR}/khicas_stubs.cc")

idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS
    "${root}/firmware/components/ce_port/include"
    "${CMAKE_CURRENT_LIST_DIR}/shim"
    "${root}/giac-port"
    "${root}/ti-ce-main/src/tommath"
    "${root}/ti-ce-main/src"
  REQUIRES ce_port)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
  # 31-bit limbs, not the CE build's MP_16BIT. Measured on the Xtensa LX7:
  # MP_16BIT was no faster (limb count doubles; 2^100 120->127 ms, isprime
  # 359->371 ms, det 310->398 ms), so 31-bit limbs stay. kifactor.cc's
  # `b > 0xffff` guard around mp_mod_d is still correct, just not load-bearing.
  MP_31BIT TICE HAVE_CONFIG_H IN_GIAC XLIGHT COMPILE_FOR_STABILITY ESP32_PORT
  # Full 53-bit double precision. Without DOUBLEVAL the 8-byte gen layout
  # stores a double directly over the union and puts `type` at byte 5, which
  # clobbers the middle mantissa bits (pi became 3.12548, sin(1)=0.81254).
  # giac supports this on 32-bit CPUs: sizeof(gen) grows 8 -> 12.
  DOUBLEVAL
  # Do NOT define WITH_LCDMALLOC: main.cc would give each glyph cache its own
  # malloc, but deletefast() (kgen.cc:198) decides which pool an object belongs to
  # by pointer range against tab11/tab15/tab16/tab36, which assumes the four tables
  # are contiguous. Separate allocations break that test, and the object then goes
  # back to the wrong pool, so two live objects later share one slot.
  WITH_MYOSTREAM WITH_UNITS WITH_LAPLACE WITH_DESOLVE WITH_EQW WITH_PLOT
  WITH_TABVAR WITH_QUAD NO_MODFACTOR
  # ESP32 relaxations of the TI-84 CE trims (see patches/_p24.py/_p25.py):
  # RELEASE enables giac's full definite-integral/summation engine
  # (kintgab.cc), ztrans/invztrans/Kronecker and residue/singular;
  # WITH_SHEET enables the statistics commands (mean/median/stddev/variance/
  # covariance/correlation/quartiles/regressions) in kmisc.cc and the
  # spreadsheet helpers they share with kvecteur.cc.
  RELEASE WITH_SHEET)

target_compile_options(${COMPONENT_LIB} PRIVATE
  # -O3: the CAS is the payload; release build, measured with bench_khicas.py.
  # -fno-strict-aliasing is required: giac aliases gen/ref_* layouts by hand.
  # -flto=4: cross-file inlining of the many tiny gen accessors across the 40
  # giac .cc files.  The =4 parallelises the 111 LTRANS link jobs on this
  # 4-core host; plain -flto made every incremental relink take ~5 minutes.
  # Link-time flag is added below via INTERFACE with the same job count.
  -O3 -fomit-frame-pointer -fno-strict-aliasing -flto=4
  -fno-rtti -fno-exceptions -w
  "-include${CMAKE_CURRENT_LIST_DIR}/shim/ce_shell_prelude.h")
# IDF puts -fno-lto on the final link line; with GCC 15 a bare -flto=4 after
# -fno-lto does not enable the linker plugin, while plain -flto does.  Keep
# both: -flto enables the LTO plugin and -flto=4 sets the parallel job count.
target_link_options(${COMPONENT_LIB} INTERFACE -flto -flto=4)

# GCC 15.2 Xtensa ICE workaround: with -flto, the stable_sort template copy in
# kseries.cc crashes the IRA pass after IPA-SRA clamps it
# (__merge_sort_with_buffer.isra). Keep LTO but suppress IPA-SRA for this unit.
# GCC 15.2 LTO also intermittently ICEs here in tri_rlvarx (RTL IRA); keep this unit as a regular object.
set_source_files_properties("${root}/giac-port/kseries.cc"
  PROPERTIES COMPILE_OPTIONS "-fno-lto;-fno-ipa-sra")
