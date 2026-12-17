# lodepng: device-side PNG encoder used by the KhiCAS screenshot path.
# Only the encoder is kept; the decoder, disk helpers and the C++ wrapper are
# compiled out to keep flash usage down (the screenshot is palette-indexed).
idf_component_register(
  SRCS "${CMAKE_CURRENT_LIST_DIR}/../../../lodepng-master/lodepng.cpp"
       "kpng_wrap.cc"
  INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../../lodepng-master"
  REQUIRES heap)

target_compile_definitions(${COMPONENT_LIB} PRIVATE
  LODEPNG_NO_COMPILE_DECODER
  LODEPNG_NO_COMPILE_DISK
  LODEPNG_NO_COMPILE_ANCILLARY_CHUNKS
  LODEPNG_NO_COMPILE_CPP
  LODEPNG_NO_COMPILE_ERROR_TEXT)

target_compile_options(${COMPONENT_LIB} PRIVATE -w -fno-exceptions -fno-rtti)
