# ce_ui: KhiCAS Studio launcher, apps, examples, themes, splash and overlay.
idf_component_register(
  SRCS "ce_ui.c" "ce_apps.c" "ce_examples.c" "ce_graphest.cc" "graphest_core.cc" "ce_table.cc"
  INCLUDE_DIRS "include"
  PRIV_INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../../ti-ce-main/src"
  REQUIRES ce_port)
