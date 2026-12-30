cmake_minimum_required(VERSION 3.20)

if(WIN32)
  project(LegoToypad LANGUAGES CXX)
else()
  project(LegoToypad LANGUAGES CXX ASM)
endif()

set(GENERATED_DIR "${CMAKE_BINARY_DIR}/generated")

find_program(PYTHON_EXECUTABLE NAMES python3 python py)
if(NOT PYTHON_EXECUTABLE)
  message(FATAL_ERROR "Python is required to regenerate the embedded asset resources (generate_assets.py).")
endif()

if(WIN32)
  # Regenerates resources.rc / GeneratedAssetTable.{h,cpp} / app.ico from the
  # "All Bin Files" + "Assets" source folders on every build. The script only
  # rewrites a file when its content actually changed, so incremental builds
  # don't churn (rc.exe only recompiles when the .rc bytes differ).
  add_custom_target(gen_assets ALL
    COMMAND "${PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/generate_assets.py"
            --root "${CMAKE_SOURCE_DIR}" --out "${GENERATED_DIR}"
    BYPRODUCTS
      "${GENERATED_DIR}/resources.rc"
      "${GENERATED_DIR}/GeneratedAssetTable.h"
      "${GENERATED_DIR}/GeneratedAssetTable.cpp"
      "${GENERATED_DIR}/app.ico"
    COMMENT "Generating embedded asset resources"
    VERBATIM
  )

  # SDL2 backs the game-controller input (Xbox / DualShock 4 / DualSense /
  # Switch Pro) via its GameController API. Fetched from the official release
  # tarball so the version and integrity are pinned, and linked STATICALLY:
  # shipping SDL2 as a separate DLL was tripping antivirus heuristics, and the
  # static build embeds everything in the exe with no companion DLL to lose.
  set(SDL_SHARED OFF CACHE BOOL "" FORCE)
  set(SDL_STATIC ON CACHE BOOL "" FORCE)
  set(SDL_TEST OFF CACHE BOOL "" FORCE)
  set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
  include(FetchContent)
  FetchContent_Declare(SDL
    URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.10/SDL2-2.30.10.tar.gz
    URL_HASH SHA256=F59ADF36A0FCF4C94198E7D3D776C1B3824211AB7AEEBEB31FE19836661196AA
  )
  FetchContent_MakeAvailable(SDL)

  add_executable(LegoToypad WIN32
    main.cpp
    "${GENERATED_DIR}/GeneratedAssetTable.cpp"
    "${GENERATED_DIR}/resources.rc"
  )

  add_dependencies(LegoToypad gen_assets)

  target_compile_features(LegoToypad PRIVATE cxx_std_20)
  # WIN32_LEAN_AND_MEAN is intentionally absent (GDI+ headers need IStream/COM);
  # NOMINMAX keeps windows.h's min/max macros from clobbering std::min/std::max.
  target_compile_definitions(LegoToypad PRIVATE UNICODE _UNICODE NOMINMAX)
  target_include_directories(LegoToypad PRIVATE "${GENERATED_DIR}")
  # SDL2 is linked statically and WITHOUT SDL2main: wWinMain stays the entry
  # point and SDL2 is used purely as a controller-input library, not taking
  # over main.
  target_link_libraries(LegoToypad PRIVATE ws2_32 shell32 gdiplus winmm SDL2::SDL2-static)
else()
  # Linux native build: Qt6 (rendering, Wayland/X11 frameless translucent overlay,
  # system tray, XDG GlobalShortcuts portal via DBus) + SDL2 (controllers + WAV SFX)
  # + optional LayerShellQt (true Wayland overlay & click-through Sneak Peek HUD)
  # + optional X11/XShape (X11 global hotkeys, focus return, click-through HUD).
  set(CMAKE_AUTOMOC ON)

  add_custom_target(gen_assets ALL
    COMMAND "${PYTHON_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/generate_assets.py"
            --root "${CMAKE_SOURCE_DIR}" --out "${GENERATED_DIR}" --linux-resources
    BYPRODUCTS
      "${GENERATED_DIR}/GeneratedAssetTable.h"
      "${GENERATED_DIR}/GeneratedAssetTable.cpp"
      "${GENERATED_DIR}/GeneratedResources.cpp"
      "${GENERATED_DIR}/resources_linux.S"
    COMMENT "Generating embedded Linux asset resources"
    VERBATIM
  )

  find_package(Qt6 REQUIRED COMPONENTS Core Gui Widgets DBus)
  find_package(Threads REQUIRED)
  find_package(PkgConfig REQUIRED)

  # Prefer system SDL2 (supports both native SDL2 and sdl2-compat); fall back to FetchContent if absent.
  find_package(SDL2 QUIET)
  if(NOT SDL2_FOUND)
    pkg_check_modules(SDL2_PKG IMPORTED_TARGET sdl2)
  endif()
  if(NOT SDL2_FOUND AND NOT SDL2_PKG_FOUND)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    include(FetchContent)
    FetchContent_Declare(SDL
      URL https://github.com/libsdl-org/SDL/releases/download/release-2.30.10/SDL2-2.30.10.tar.gz
      URL_HASH SHA256=F59ADF36A0FCF4C94198E7D3D776C1B3824211AB7AEEBEB31FE19836661196AA
    )
    FetchContent_MakeAvailable(SDL)
  endif()

  # Optional Wayland layer-shell integration (KDE Plasma, Hyprland, Sway, etc.)
  find_package(LayerShellQt QUIET)

  # Optional X11/XShape integration (for X11 sessions / XWayland)
  find_package(X11 QUIET)
  if(X11_FOUND AND X11_Xshape_FOUND)
    set(LEGOTOYPAD_HAVE_X11 ON)
  endif()

  add_executable(LegoToypad
    main.cpp
    platform/linux/win_compat.cpp
    platform/linux/gdiplus_qt.cpp
    platform/linux/linux_platform.cpp
    platform/linux/linux_platform.h
    "${GENERATED_DIR}/GeneratedAssetTable.cpp"
    "${GENERATED_DIR}/GeneratedResources.cpp"
    "${GENERATED_DIR}/resources_linux.S"
  )

  add_dependencies(LegoToypad gen_assets)

  target_compile_features(LegoToypad PRIVATE cxx_std_20)
  target_include_directories(LegoToypad PRIVATE "${CMAKE_SOURCE_DIR}" "${GENERATED_DIR}")
  target_link_libraries(LegoToypad PRIVATE
    Qt6::Core
    Qt6::Gui
    Qt6::Widgets
    Qt6::DBus
    Threads::Threads
  )

  if(TARGET SDL2::SDL2)
    target_link_libraries(LegoToypad PRIVATE SDL2::SDL2)
  elseif(TARGET SDL2::SDL2-static)
    target_link_libraries(LegoToypad PRIVATE SDL2::SDL2-static)
  elseif(TARGET PkgConfig::SDL2_PKG)
    target_link_libraries(LegoToypad PRIVATE PkgConfig::SDL2_PKG)
  endif()

  if(LayerShellQt_FOUND)
    message(STATUS "LegoToypad: LayerShellQt found - enabling Wayland overlay & click-through HUD support")
    target_compile_definitions(LegoToypad PRIVATE HAVE_LAYERSHELLQT=1)
    target_link_libraries(LegoToypad PRIVATE LayerShellQt::Interface)
  else()
    message(STATUS "LegoToypad: LayerShellQt not found - Wayland windows will use standard xdg_toplevel fallback")
  endif()

  if(LEGOTOYPAD_HAVE_X11)
    message(STATUS "LegoToypad: X11 + XShape found - enabling X11 global hotkeys, focus return & click-through HUD")
    target_compile_definitions(LegoToypad PRIVATE HAVE_X11=1)
    target_link_libraries(LegoToypad PRIVATE ${X11_LIBRARIES} ${X11_Xext_LIB})
    target_include_directories(LegoToypad PRIVATE ${X11_INCLUDE_DIR})
  endif()

  install(TARGETS LegoToypad RUNTIME DESTINATION bin)
  install(FILES platform/linux/legotoypad.desktop DESTINATION share/applications)
  install(FILES Assets/Branding/Legotoypad_Logo.png DESTINATION share/icons/hicolor/256x256/apps RENAME legotoypad.png)
endif()

add_custom_command(TARGET LegoToypad POST_BUILD
  COMMAND "${CMAKE_COMMAND}" -E copy_if_different
          "${CMAKE_SOURCE_DIR}/README.md"
          "$<TARGET_FILE_DIR:LegoToypad>/README.md"
  COMMENT "Copying runtime README"
  VERBATIM
)
