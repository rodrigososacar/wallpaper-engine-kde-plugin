set(CMAKE_POLICY_DEFAULT_CMP0077 NEW)

add_subdirectory(glad)

add_library (eigen INTERFACE)
add_library (Eigen3::Eigen ALIAS eigen)
target_include_directories(eigen SYSTEM INTERFACE Eigen)

add_subdirectory(nlohmann EXCLUDE_FROM_ALL)

set(SPIRV_REFLECT_STATIC_LIB ON)
set(SPIRV_REFLECT_EXECUTABLE OFF)
set(SPIRV_REFLECT_BUILD_TESTS OFF)
set(SPIRV_REFLECT_INSTALL OFF)
add_subdirectory(SPIRV-Reflect EXCLUDE_FROM_ALL)

set(GLSLANG_ENABLE_INSTALL OFF)
set(GLSLANG_TESTS OFF)
set(BUILD_EXTERNAL OFF)
set(ENABLE_GLSLANG_BINARIES OFF)
set(ENABLE_HLSL OFF)
set(ENABLE_OPT OFF)
add_subdirectory(glslang EXCLUDE_FROM_ALL)

# QuickJS-ng (SceneScript support)
add_library(qjs STATIC
  quickjs/cutils.c
  quickjs/libregexp.c
  quickjs/libunicode.c
  quickjs/quickjs.c
  quickjs/xsum.c)
target_compile_definitions(qjs PRIVATE _GNU_SOURCE)
target_include_directories(qjs PUBLIC quickjs)
target_compile_options(qjs PRIVATE -w)
set_property(TARGET qjs PROPERTY POSITION_INDEPENDENT_CODE ON)
target_link_libraries(qjs PRIVATE m)
