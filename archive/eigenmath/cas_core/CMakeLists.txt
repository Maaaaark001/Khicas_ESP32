# Eigenmath CAS core: every .c file is compiled on its own with defs.h and
# prototypes.h force-included (the upstream sources have no #include of their own).
file(GLOB CORE_SRCS "src/*.c")

idf_component_register(
    SRCS ${CORE_SRCS}
    INCLUDE_DIRS "src" "include"
    REQUIRES cas_port
)

# -include must come before the file's own text, exactly like the upstream Makefile.
# SHELL: keeps both -include options together; CMake otherwise deduplicates the
# repeated "-include" token and the second header is treated as a source file.
#
# Warnings are off for the vendored core only: it is upstream code we do not want to
# diverge from, and the upstream build never used -Wall. Every diagnostic suppressed
# here is one the upstream Makefile also ignored.
target_compile_options(${COMPONENT_LIB} PRIVATE
    "SHELL:-include ${CMAKE_CURRENT_SOURCE_DIR}/src/defs.h -include ${CMAKE_CURRENT_SOURCE_DIR}/src/prototypes.h"
    -w
)
