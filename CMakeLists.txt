cmake_minimum_required(VERSION 3.21)
project(Forma VERSION 0.6.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

option(FORMA_BUILD_TESTS "Build kernel unit tests" ON)

include(GNUInstallDirs)
# The kernel and the file code are shared libraries: plugins (plugins/, see
# src/plugin/FormatPlugin.h) use them too, and there must be one of each in the
# program (one mesh revision counter, one texture revision counter).
set(CMAKE_INSTALL_RPATH "$ORIGIN/../${CMAKE_INSTALL_LIBDIR}")
set(FORMA_PLUGIN_BUILD_DIR ${CMAKE_BINARY_DIR}/plugins)
set(FORMA_PLUGIN_INSTALL_DIR ${CMAKE_INSTALL_LIBDIR}/forma/plugins)

# ---- Animus: the engine Forma shares with Spatia (geometry kernel, physics; no Qt) ----
# From beside us (../Animus), or else fetched. A shared library: Forma's plugins use it too, and there must be one of
# it in the program (one mesh revision counter, one texture revision counter). Its tests run with Forma's.
set(ANIMUS_DIR "${CMAKE_SOURCE_DIR}/../Animus" CACHE PATH "Animus' source tree")
set(ANIMUS_SHARED ON CACHE BOOL "" FORCE)
set(ANIMUS_TESTS ${FORMA_BUILD_TESTS} CACHE BOOL "" FORCE)
if(FORMA_BUILD_TESTS)
  enable_testing()
endif()
if(EXISTS "${ANIMUS_DIR}/CMakeLists.txt")
  add_subdirectory("${ANIMUS_DIR}" "${CMAKE_BINARY_DIR}/animus")
else()
  include(FetchContent)
  FetchContent_Declare(Animus GIT_REPOSITORY https://github.com/Dev1lroot/Animus.git GIT_TAG main GIT_SHALLOW TRUE)
  FetchContent_MakeAvailable(Animus)
endif()

# ---- application --------------------------------------------------------------
find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets OpenGL OpenGLWidgets Svg Qml Network)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)

add_library(forma_io SHARED
  src/io/NativeFormat.h src/io/NativeFormat.cpp
  src/io/SceneCrypt.h src/io/SceneCrypt.cpp
  src/io/DrawingExport.h src/io/DrawingExport.cpp
  src/io/ObjIO.h src/io/ObjIO.cpp
  src/io/GltfExport.h src/io/GltfExport.cpp
  src/io/StlExport.h src/io/StlExport.cpp
  src/io/PrintExport.h src/io/PrintExport.cpp
  src/io/PrintImport.h src/io/PrintImport.cpp
  src/io/ImageUtil.h src/io/ImageUtil.cpp
  src/io/AssetLibrary.h src/io/AssetLibrary.cpp
  src/io/ArchMaterials.h src/io/ArchMaterials.cpp
  src/io/SurfaceLibrary.h src/io/SurfaceLibrary.cpp
  src/io/EntityScript.h src/io/EntityScript.cpp src/io/EntityPrelude.h
  src/io/Api.h src/io/Api.cpp
  src/io/Checkpoints.h src/io/Checkpoints.cpp
  src/io/Measure.h src/io/Measure.cpp
  src/io/GearTag.h src/io/GearTag.cpp
  src/io/MechanismIo.h src/io/MechanismIo.cpp
  src/io/Session.h src/io/Session.cpp
)
target_compile_definitions(forma_io PRIVATE FORMA_IO_BUILDING)   # (see Session.h)
find_package(ZLIB REQUIRED)
find_package(OpenSSL 1.1.1 REQUIRED COMPONENTS Crypto)   # (scenes protected by a password: src/io/SceneCrypt.h)
target_include_directories(forma_io PUBLIC src)
target_link_libraries(forma_io PUBLIC animus Qt6::Core Qt6::Gui Qt6::Qml Qt6::Network PRIVATE ZLIB::ZLIB OpenSSL::Crypto)
target_compile_options(forma_io PRIVATE -Wall -Wextra)

add_executable(forma
  packaging/forma.qrc
  i18n/i18n.qrc
  src/main.cpp
  src/render/Renderer.h src/render/Renderer.cpp
  src/render/OffscreenRenderer.h src/render/OffscreenRenderer.cpp
  src/render/MaterialBake.h src/render/MaterialBake.cpp
  src/render/FileThumbnail.h src/render/FileThumbnail.cpp
  src/app/Inference.h src/app/Inference.cpp
  src/app/Tool.h src/app/Tool.cpp
  src/app/Theme.h src/app/Theme.cpp
  src/app/Properties.h src/app/Properties.cpp
  src/app/Animator.h src/app/Animator.cpp
  src/app/Screenshots.cpp
  src/app/DrawTools.h src/app/DrawTools.cpp
  src/app/ModifyTools.h src/app/ModifyTools.cpp
  src/app/TerrainTools.h src/app/TerrainTools.cpp
  src/app/SurfacePlanting.h src/app/SurfacePlanting.cpp
  src/app/SurfaceEditor.h src/app/SurfaceEditor.cpp
  src/app/SolidTools.h src/app/SolidTools.cpp
  src/app/GameMode.h src/app/GameMode.cpp
  src/app/GpuWidget.h src/app/GpuWidget.cpp
  src/app/BendTool.h src/app/BendTool.cpp
  src/app/TextureTool.h src/app/TextureTool.cpp
  src/app/EffectsUi.h src/app/EffectsUi.cpp
  src/app/PartDialogs.h src/app/PartDialogs.cpp
  src/app/SceneTools.h src/app/SceneTools.cpp
  src/app/Hierarchy.h src/app/Hierarchy.cpp
  src/app/BonesPanel.h src/app/BonesPanel.cpp
  src/app/BoneTool.h src/app/BoneTool.cpp
  src/app/WeightTool.h src/app/WeightTool.cpp
  src/app/EntityProperties.h src/app/EntityProperties.cpp
  src/app/MaterialEditor.h src/app/MaterialEditor.cpp
  src/app/Browsers.h src/app/Browsers.cpp
  src/app/CameraTools.h src/app/CameraTools.cpp
  src/app/Viewport.h src/app/Viewport.cpp
  src/app/Icons.h src/app/Icons.cpp
  src/app/Panels.h src/app/Panels.cpp
  src/app/MainWindow.h src/app/MainWindow.cpp src/app/BusyWindow.h src/app/BusyWindow.cpp src/app/ShapePreview.h src/app/ShapePreview.cpp src/app/GearUpDialog.h src/app/GearUpDialog.cpp src/app/MechanismDialog.h src/app/MechanismDialog.cpp src/app/StairsDialog.h src/app/StairsDialog.cpp src/app/I18n.h src/app/I18n.cpp src/app/DockTitle.h src/app/DockTitle.cpp src/app/BakeDialog.h src/app/BakeDialog.cpp src/app/BakeMaterialsDialog.h src/app/BakeMaterialsDialog.cpp
  src/app/Plugins.h src/app/Plugins.cpp
  src/app/Collab.cpp
  src/app/RenderMenu.cpp
  src/app/HistoryPanel.h src/app/HistoryPanel.cpp
  src/app/PluginBrowser.h src/app/PluginBrowser.cpp
  src/plugin/FormatPlugin.h
  src/plugin/ToolPlugin.h
  src/app/SelfTest.h src/app/SelfTest.cpp
  src/app/Log.h src/app/Log.cpp
)
if(WIN32)
  # The program's icon in Explorer and the task bar; no console window.
  target_sources(forma PRIVATE packaging/forma.rc)
  set_target_properties(forma PROPERTIES WIN32_EXECUTABLE ON)
endif()
target_link_libraries(forma PRIVATE forma_io Qt6::Widgets Qt6::OpenGL Qt6::OpenGLWidgets Qt6::Svg Qt6::Network)
target_compile_definitions(forma PRIVATE FORMA_SOURCE_DIR="${CMAKE_SOURCE_DIR}" FORMA_VERSION="${PROJECT_VERSION}")
target_compile_options(forma PRIVATE -Wall -Wextra)

if(NOT WIN32)
  # a crash's backtrace (in the log) names the program's own functions too
  set_target_properties(forma PROPERTIES ENABLE_EXPORTS ON)
endif()

# ---- Game Creator Companion -----------------------------------------------------
# A program of its own (companion/), started from Forma's Build menu: levels and a HUD packed into a game, one .exe or
# .AppImage. The players it puts them in (player/) are built apart, for each system: tools/build-players.sh.
add_executable(forma-game-creator
  packaging/forma.qrc i18n/i18n.qrc companion/companion.qrc
  companion/main.cpp
  companion/GameProject.h companion/GameProject.cpp
  companion/Packager.h companion/Packager.cpp
  companion/CompanionWindow.h companion/CompanionWindow.cpp
  src/app/Theme.h src/app/Theme.cpp src/app/I18n.h src/app/I18n.cpp src/app/Icons.h src/app/Icons.cpp
)
target_include_directories(forma-game-creator PRIVATE companion)
target_link_libraries(forma-game-creator PRIVATE forma_io Qt6::Widgets Qt6::Svg)
target_compile_options(forma-game-creator PRIVATE -Wall -Wextra)
if(WIN32)
  target_sources(forma-game-creator PRIVATE packaging/forma.rc)
  set_target_properties(forma-game-creator PROPERTIES WIN32_EXECUTABLE ON)
endif()
install(FILES packaging/forma-game-creator.desktop DESTINATION share/applications)
install(DIRECTORY "${CMAKE_BINARY_DIR}/share/Forma/players" DESTINATION share/Forma USE_SOURCE_PERMISSIONS OPTIONAL)
if(NOT EXISTS "${CMAKE_BINARY_DIR}/share/Forma/players")
  message(STATUS "Game Creator Companion: no game players yet (tools/build-players.sh makes them); it cannot build games without")
endif()

# Installing over a Forma that is running: the old files are removed first, never written over. A program keeps
# running from what it loaded (the old file lives on until it closes), where overwriting a library it has loaded
# crashes it; and a copy that failed halfway cannot be left looking "up to date".
install(CODE [[
  file(GLOB _old "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin/forma" "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/bin/forma-game-creator" "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/lib*/libforma_*"
                 "$ENV{DESTDIR}${CMAKE_INSTALL_PREFIX}/lib*/forma/plugins/*")
  if(_old)
    file(REMOVE ${_old})
  endif()
]])
install(TARGETS forma forma-game-creator RUNTIME DESTINATION bin)
# Windows' Explorer: previews of .scena, .forma and .materia (src/shell; the installer registers it). No Qt, and the
# compiler's runtime linked in: Explorer loads it into a process of its own, far from the program's folder.
if(WIN32)
  add_library(forma_thumbs SHARED src/shell/WindowsThumbnails.cpp src/shell/forma_thumbs.def)
  set_target_properties(forma_thumbs PROPERTIES PREFIX "")
  target_link_libraries(forma_thumbs PRIVATE ole32 shlwapi shell32 windowscodecs gdi32 uuid)
  if(MINGW)
    target_link_options(forma_thumbs PRIVATE -static -static-libgcc -static-libstdc++)
  endif()
  install(TARGETS forma_thumbs RUNTIME DESTINATION bin)
endif()
install(PROGRAMS tools/forma_api.py DESTINATION bin RENAME forma-api)
# The libraries find each other beside themselves (the program finds them in ../lib).
set_target_properties(animus forma_io PROPERTIES INSTALL_RPATH "$ORIGIN")
install(TARGETS animus forma_io LIBRARY DESTINATION ${CMAKE_INSTALL_LIBDIR} RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES src/plugin/FormatPlugin.h src/plugin/ToolPlugin.h src/plugin/GeneratorPlugin.h DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}/forma/plugin)

# ---- plugins ----------------------------------------------------------------------
add_subdirectory(plugins/obm)
add_subdirectory(plugins/valve)
add_subdirectory(plugins/nature)   # Draw > Nature: the Tree, Rock and Crystal generators
# SketchUp (.skp) through OpenSKP, a third-party library fetched from its own repository (see plugins/skp)
option(FORMA_SKP_PLUGIN "Build the SketchUp (.skp) plugin, which uses the third-party OpenSKP library" ON)
if(FORMA_SKP_PLUGIN)
  add_subdirectory(plugins/skp)
endif()
# Packing Solver (a tool plugin): built once it is complete.
set(FORMA_HAVE_PACKING OFF)
if(EXISTS ${CMAKE_SOURCE_DIR}/plugins/packing/CMakeLists.txt)
  set(FORMA_HAVE_PACKING ON)
  add_subdirectory(plugins/packing)
endif()
# Jolt Physics, under Animus: its MIT licence goes with every copy
install(FILES "${ANIMUS_LICENSES}" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/forma RENAME JoltPhysics-LICENSE.txt)
install(FILES "${ANIMUS_MANIFOLD_LICENSE}" DESTINATION ${CMAKE_INSTALL_DATADIR}/licenses/forma RENAME Manifold-LICENSE.txt)
# The standard materials (ambientCG's, CC0: assets/materials, made by tools/make-materials.sh): in the Materials
# library, from share/Forma/materials beside the program (AssetLibrary's assetDirs), installed and in the build folder
file(GLOB FORMA_MATERIALS CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/materials/*.materia")
install(FILES ${FORMA_MATERIALS} assets/materials/README.md DESTINATION share/Forma/materials)
file(COPY ${FORMA_MATERIALS} DESTINATION "${CMAKE_BINARY_DIR}/share/Forma/materials")
install(FILES packaging/forma.desktop DESTINATION share/applications)
install(FILES packaging/forma.png DESTINATION share/icons/hicolor/512x512/apps)
# The files' types, and their previews in file managers (Dolphin, Nautilus ...: `forma --thumbnail`)
install(FILES packaging/forma-mime.xml DESTINATION share/mime/packages RENAME forma.xml)
# (the program by its full path: a file manager started without ~/.local/bin, or another prefix, on its PATH still
# finds it; KDE names the previews "forma" after this file, and Forma turns them on in Dolphin: main.cpp)
set(FORMA_BIN "${CMAKE_INSTALL_PREFIX}/bin/forma")
configure_file(packaging/forma.thumbnailer.in "${CMAKE_BINARY_DIR}/forma.thumbnailer" @ONLY)
install(FILES "${CMAKE_BINARY_DIR}/forma.thumbnailer" DESTINATION share/thumbnailers)
# refresh the desktop's caches so the app and its icon show up right away (skipped when packaging with DESTDIR)
install(CODE [[
  if("$ENV{DESTDIR}" STREQUAL "")
    set(share "${CMAKE_INSTALL_PREFIX}/share")
    # an icon left by an earlier version would be preferred to the new one (an SVG wins over a PNG)
    file(REMOVE "${share}/icons/hicolor/scalable/apps/forma.svg")
    find_program(UDD update-desktop-database)
    find_program(GUIC gtk-update-icon-cache)
    find_program(KSYCOCA kbuildsycoca6)
    find_program(UMD update-mime-database)
    if(UMD)
      execute_process(COMMAND ${UMD} "${share}/mime" OUTPUT_QUIET ERROR_QUIET)
    endif()
    if(UDD)
      execute_process(COMMAND ${UDD} -q "${share}/applications")
    endif()
    # GTK's cache: rebuilt even where the folder has no index.theme (as ~/.local's), else a stale one hides the icon
    if(GUIC AND EXISTS "${share}/icons/hicolor")
      execute_process(COMMAND ${GUIC} -q -t -f "${share}/icons/hicolor")
    endif()
    # KDE remembers the icons it looked up: let it look again
    file(TOUCH_NOCREATE "${share}/icons/hicolor")
    if(DEFINED ENV{HOME} AND EXISTS "$ENV{HOME}/.cache/icon-cache.kcache")
      file(REMOVE "$ENV{HOME}/.cache/icon-cache.kcache")
    endif()
    if(KSYCOCA)
      execute_process(COMMAND ${KSYCOCA} OUTPUT_QUIET ERROR_QUIET)
    endif()
  endif()
]])

# `cmake --build build --target appimage`: packages this build as
# build/Forma-<version>-x86_64.AppImage and checks it starts with OpenGL on
# X11 and Wayland (off-screen). The same script makes the released AppImage.
if(UNIX AND NOT APPLE)
  set(FORMA_APPIMAGE_PLUGINS forma_obm forma_valve_vmf forma_valve_smd)
  if(FORMA_HAVE_PACKING)
    list(APPEND FORMA_APPIMAGE_PLUGINS forma_packing)
  endif()
  if(FORMA_SKP_PLUGIN)
    list(APPEND FORMA_APPIMAGE_PLUGINS forma_skp)
  endif()
  add_custom_target(appimage
    COMMAND ${CMAKE_SOURCE_DIR}/tools/build-appimage.sh ${CMAKE_BINARY_DIR} ${PROJECT_VERSION}
    DEPENDS forma ${FORMA_APPIMAGE_PLUGINS}
    USES_TERMINAL VERBATIM)
endif()

# Writes the models of examples/ (tools/make-examples.cpp): build/forma-make-examples examples
add_executable(forma-make-examples tools/make-examples.cpp)
target_link_libraries(forma-make-examples PRIVATE forma_io)

if(FORMA_BUILD_TESTS)
  enable_testing()
  add_executable(forma_io_tests tests/test_io.cpp)
  target_link_libraries(forma_io_tests PRIVATE forma_io)
  target_compile_definitions(forma_io_tests PRIVATE FORMA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  add_test(NAME io COMMAND forma_io_tests)

  add_executable(forma_api_tests tests/test_api.cpp)
  target_link_libraries(forma_api_tests PRIVATE forma_io)
  add_test(NAME api COMMAND forma_api_tests)

  add_executable(forma_game_level tests/make_game_level.cpp)
  target_link_libraries(forma_game_level PRIVATE forma_io)
  add_executable(forma_companion_tests tests/test_companion.cpp packaging/forma.qrc i18n/i18n.qrc companion/companion.qrc
    companion/GameProject.h companion/GameProject.cpp companion/Packager.h companion/Packager.cpp companion/CompanionWindow.h companion/CompanionWindow.cpp
    src/app/Theme.h src/app/Theme.cpp src/app/I18n.h src/app/I18n.cpp src/app/Icons.h src/app/Icons.cpp)
  target_include_directories(forma_companion_tests PRIVATE companion)
  target_compile_definitions(forma_companion_tests PRIVATE FORMA_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
  target_link_libraries(forma_companion_tests PRIVATE forma_io Qt6::Widgets Qt6::Svg)
  add_test(NAME companion COMMAND forma_companion_tests)
  set_tests_properties(companion PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")
  # A game made and played, start to end (skipped, 77, without the players or a virtual screen)
  if(UNIX)
    add_test(NAME game COMMAND ${CMAKE_SOURCE_DIR}/player/tests/play.sh $<TARGET_FILE:forma-game-creator> $<TARGET_FILE:forma_game_level>)
    set_tests_properties(game PROPERTIES SKIP_RETURN_CODE 77 TIMEOUT 300)
  endif()

  add_executable(forma_valve_tests tests/test_valve.cpp)
  target_link_libraries(forma_valve_tests PRIVATE forma_valve_format forma_io)
  add_test(NAME valve COMMAND forma_valve_tests)

  add_executable(forma_obm_tests tests/test_obm.cpp)
  target_link_libraries(forma_obm_tests PRIVATE forma_obm_format forma_io)
  add_test(NAME obm COMMAND forma_obm_tests)

  if(FORMA_SKP_PLUGIN)
    add_executable(forma_skp_tests tests/test_skp.cpp)
    target_link_libraries(forma_skp_tests PRIVATE forma_skp_format forma_io Qt6::Gui)
    add_test(NAME skp COMMAND forma_skp_tests)
  endif()

  if(FORMA_HAVE_PACKING AND EXISTS ${CMAKE_SOURCE_DIR}/tests/test_packing.cpp)
    add_executable(forma_packing_tests tests/test_packing.cpp)
    target_link_libraries(forma_packing_tests PRIVATE forma_packing_solver animus)
    add_test(NAME packing COMMAND forma_packing_tests)
  endif()
  # Windows has no rpath: the tests here find Animus' and forma_io's DLLs on their PATH.
  if(WIN32)
    foreach(t io api companion valve obm skp packing)
      if(TEST ${t})
        set_tests_properties(${t} PROPERTIES ENVIRONMENT_MODIFICATION "PATH=path_list_prepend:$<TARGET_FILE_DIR:animus>;PATH=path_list_prepend:$<TARGET_FILE_DIR:forma_io>")
      endif()
    endforeach()
  endif()
endif()
