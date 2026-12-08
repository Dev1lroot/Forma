# Draw > Nature: the Tree, Rock and Crystal generators (generator plugins: plugin/GeneratorPlugin.h), each a plugin of
# its own, sharing NatureKit (noise, building, the rock shape, the settings dialogs).
find_package(Qt6 REQUIRED COMPONENTS Widgets)

add_library(forma_nature_kit STATIC NatureKit.h NatureKit.cpp)
set_target_properties(forma_nature_kit PROPERTIES POSITION_INDEPENDENT_CODE ON AUTOMOC OFF)
target_include_directories(forma_nature_kit PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(forma_nature_kit PUBLIC forma_io Qt6::Widgets)
target_compile_options(forma_nature_kit PRIVATE -Wall -Wextra)

foreach(gen tree rock crystal)
  if(gen STREQUAL "tree")
    set(src TreeGenerator.cpp)
  elseif(gen STREQUAL "rock")
    set(src RockGenerator.cpp)
  else()
    set(src CrystalGenerator.cpp)
  endif()
  add_library(forma_${gen}_generator MODULE ${src} ${gen}.json)
  target_link_libraries(forma_${gen}_generator PRIVATE forma_nature_kit forma_io Qt6::Widgets)
  set_target_properties(forma_${gen}_generator PROPERTIES
    PREFIX ""
    AUTOMOC ON
    LIBRARY_OUTPUT_DIRECTORY ${FORMA_PLUGIN_BUILD_DIR}
    INSTALL_RPATH "$ORIGIN/../..")
  target_compile_options(forma_${gen}_generator PRIVATE -Wall -Wextra)
  install(TARGETS forma_${gen}_generator LIBRARY DESTINATION ${FORMA_PLUGIN_INSTALL_DIR})
endforeach()
