idf_component_register(
    SRCS "cas_runtime.c" "cas_port_esp.c" "cas_render.c" "cas_face.c"
    INCLUDE_DIRS "include"
    REQUIRES esp_timer
)

# cas_render.c walks the expression graph, so it needs defs.h/prototypes.h from the
# core. It includes them itself: the core -include trick cannot be reused here
# (defs.h has no include guard, so including it twice is a redefinition).
target_include_directories(${COMPONENT_LIB} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/../cas_core/src")
target_compile_options(${COMPONENT_LIB} PRIVATE -w)
