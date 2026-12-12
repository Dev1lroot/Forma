# SketchUp (.skp) plugin: opens, imports and exports .skp files with OpenSKP.
#
# OpenSKP (https://github.com/iamahsanmehmood/openskp, MIT, by Ahsan Mehmood and its contributors) is a
# third-party library. Its authors made it by reverse engineering SketchUp's file format; Forma does not.
# None of its code is in Forma's source tree: it is used as an installed package, or fetched from its own
# repository at a pinned release and built on its own (an external project), then linked into this
# plugin only. Forma and every other plugin build and run without it.
#
#   -DFORMA_SKP_PLUGIN=OFF        leaves the plugin out (and fetches nothing)
#   -DOpenSkp_DIR=<prefix>/lib/cmake/OpenSkp   uses an installed OpenSKP instead of fetching it

set(FORMA_OPENSKP_REPOSITORY "https://github.com/iamahsanmehmood/openskp.git" CACHE STRING "Where OpenSKP is fetched from")
set(FORMA_OPENSKP_TAG "cpp-v1.8.0" CACHE STRING "The OpenSKP release used (a tag of its repository)")

find_package(OpenSkp CONFIG QUIET)
if(OpenSkp_FOUND)
  message(STATUS "SketchUp plugin: OpenSKP ${OpenSkp_VERSION} found at ${OpenSkp_DIR}")
  set(FORMA_OPENSKP_TARGET OpenSkp::OpenSkp)
else()
  message(STATUS "SketchUp plugin: OpenSKP ${FORMA_OPENSKP_TAG} is fetched from ${FORMA_OPENSKP_REPOSITORY}")
  include(ExternalProject)
  set(_prefix ${CMAKE_CURRENT_BINARY_DIR}/openskp)
  set(_lib ${_prefix}/lib/${CMAKE_STATIC_LIBRARY_PREFIX}OpenSkp${CMAKE_STATIC_LIBRARY_SUFFIX})
  # (Forma is C++ only; OpenSKP also compiles C: its own configure finds a C compiler unless one is known here)
  set(_compilers -DCMAKE_CXX_COMPILER=${CMAKE_CXX_COMPILER})
  if(CMAKE_C_COMPILER)
    list(APPEND _compilers -DCMAKE_C_COMPILER=${CMAKE_C_COMPILER})
  endif()
  ExternalProject_Add(openskp_external
    GIT_REPOSITORY ${FORMA_OPENSKP_REPOSITORY}
    GIT_TAG ${FORMA_OPENSKP_TAG}
    GIT_SHALLOW TRUE
    SOURCE_SUBDIR packages/cpp
    PREFIX ${CMAKE_CURRENT_BINARY_DIR}/openskp-build
    INSTALL_DIR ${_prefix}
    CMAKE_ARGS
      -DCMAKE_INSTALL_PREFIX=<INSTALL_DIR>
      -DCMAKE_INSTALL_LIBDIR=lib
      -DCMAKE_BUILD_TYPE=Release
      ${_compilers}
      -DCMAKE_POSITION_INDEPENDENT_CODE=ON
      -DBUILD_SHARED_LIBS=OFF
      -DOPENSKP_BUILD_TESTS=OFF
      -DOPENSKP_BUILD_EXAMPLES=OFF
      -DOPENSKP_ENABLE_GLTF=OFF
      -DOPENSKP_ENABLE_FRAGMENTS=OFF
    BUILD_BYPRODUCTS ${_lib}
    UPDATE_DISCONNECTED TRUE)
  file(MAKE_DIRECTORY ${_prefix}/include)
  add_library(forma_openskp STATIC IMPORTED GLOBAL)
  set_target_properties(forma_openskp PROPERTIES
    IMPORTED_LOCATION ${_lib}
    INTERFACE_INCLUDE_DIRECTORIES ${_prefix}/include
    INTERFACE_COMPILE_DEFINITIONS OPENSKP_STATIC_DEFINE)
  add_dependencies(forma_openskp openskp_external)
  set(FORMA_OPENSKP_TARGET forma_openskp)
endif()

# the conversion (also linked into the tests)
add_library(forma_skp_format STATIC SkpFormat.h SkpFormat.cpp)
set_target_properties(forma_skp_format PROPERTIES POSITION_INDEPENDENT_CODE ON)
target_include_directories(forma_skp_format PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(forma_skp_format PUBLIC forma_io PRIVATE ${FORMA_OPENSKP_TARGET})
target_compile_options(forma_skp_format PRIVATE -Wall -Wextra)

find_package(Qt6 REQUIRED COMPONENTS Core)
add_library(forma_skp MODULE SkpPlugin.cpp skp.json)
target_link_libraries(forma_skp PRIVATE forma_skp_format forma_io Qt6::Core)
set_target_properties(forma_skp PROPERTIES
  PREFIX ""
  LIBRARY_OUTPUT_DIRECTORY ${FORMA_PLUGIN_BUILD_DIR}
  INSTALL_RPATH "$ORIGIN/../..")
target_compile_options(forma_skp PRIVATE -Wall -Wextra)
install(TARGETS forma_skp LIBRARY DESTINATION ${FORMA_PLUGIN_INSTALL_DIR})
