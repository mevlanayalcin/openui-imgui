cmake_minimum_required(VERSION 3.20)
project(openui_imgui VERSION 0.1.0 LANGUAGES CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_C_STANDARD 99)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
  set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

# Build the Dear ImGui app as well as the core library (OFF builds core + tests only).
option(OPENUI_BUILD_APP "Build the Dear ImGui application" ON)
# The native Dear ImGui + ImPlot renderer library and its coverage test.
option(OPENUI_BUILD_RENDERER "Build the Dear ImGui + ImPlot renderer (openui_imgui)" ON)
# The spec/fixtures/1.0 directory the conformance runner reads.
set(OPENUI_FIXTURES_DIR
    "${CMAKE_CURRENT_SOURCE_DIR}/../_openui_ref/spec/fixtures/1.0"
    CACHE PATH "OpenUI 1.0 conformance fixture directory")
option(OPENUI_BUILD_TESTS "Build the conformance test runner" ON)

# ─── openui_lang: zero external dependencies ─────────────────────────────────
add_library(openui_lang STATIC
  src/core/ast.cpp
  src/core/source.cpp
  src/core/lexer.cpp
  src/core/expressions.cpp
  src/core/validation.cpp
  src/core/materialize.cpp
  src/core/parser.cpp
  src/core/schema.cpp
  src/core/evaluator.cpp
  src/core/runtime.cpp
  src/core/regex.cpp
  src/core/serialize.cpp
  src/core/value.cpp
  src/core/c_api.cpp
  src/core/internal.hpp
  src/core/regex.hpp
  include/openui_lang/value.hpp
  include/openui_lang/lexer.hpp
  include/openui_lang/schema.hpp
  include/openui_lang/parser.hpp
  include/openui_lang/evaluator.hpp
  include/openui_lang/serialize.hpp
  include/openui_lang/c_api.h
)

target_include_directories(openui_lang PUBLIC
  ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if(MSVC)
  target_compile_options(openui_lang PRIVATE /W4)
else()
  target_compile_options(openui_lang PRIVATE -Wall -Wextra)
endif()

if(OPENUI_BUILD_TESTS)
  enable_testing()
endif()

# ─── Third-party: Dear ImGui, ImPlot (via FetchContent) ─────────────────────
if(OPENUI_BUILD_RENDERER)
  include(FetchContent)

  # Dear ImGui v1.91.5 (docking branch is API-compatible with the standard one; the
  # standard tag keeps the renderer free of docking-only symbols).
  FetchContent_Declare(
    imgui
    GIT_REPOSITORY https://github.com/ocornut/imgui.git
    GIT_TAG v1.91.5
    GIT_SHALLOW TRUE
  )
  # ImPlot v0.16 is the release built against the ImGui 1.91 API.
  FetchContent_Declare(
    implot
    GIT_REPOSITORY https://github.com/epezent/implot.git
    GIT_TAG v0.16
    GIT_SHALLOW TRUE
  )
  FetchContent_GetProperties(imgui)
  if(NOT imgui_POPULATED)
    FetchContent_Populate(imgui)
  endif()
  FetchContent_GetProperties(implot)
  if(NOT implot_POPULATED)
    FetchContent_Populate(implot)
  endif()

  add_library(imgui_lib STATIC
    ${imgui_SOURCE_DIR}/imgui.cpp
    ${imgui_SOURCE_DIR}/imgui_draw.cpp
    ${imgui_SOURCE_DIR}/imgui_tables.cpp
    ${imgui_SOURCE_DIR}/imgui_widgets.cpp
    ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
  )
  target_include_directories(imgui_lib PUBLIC
    ${imgui_SOURCE_DIR}
    ${imgui_SOURCE_DIR}/misc/cpp
  )

  add_library(implot_lib STATIC
    ${implot_SOURCE_DIR}/implot.cpp
    ${implot_SOURCE_DIR}/implot_items.cpp
  )
  target_include_directories(implot_lib PUBLIC ${implot_SOURCE_DIR})
  target_link_libraries(implot_lib PUBLIC imgui_lib)

  # ─── openui_imgui: the native renderer ────────────────────────────────────
  add_library(openui_imgui STATIC
    src/renderer/theme.cpp
    src/renderer/icons.cpp
    src/renderer/standard_library.cpp
    src/renderer/renderer_core.cpp
    src/renderer/widgets_layout.cpp
    src/renderer/widgets_content.cpp
    src/renderer/widgets_forms.cpp
    src/renderer/widgets_data.cpp
    src/renderer/widgets_charts.cpp
    include/openui_imgui/theme.hpp
    include/openui_imgui/icons.hpp
    include/openui_imgui/renderer.hpp
    src/renderer/widget_helpers.hpp
  )
  target_include_directories(openui_imgui PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
  target_link_libraries(openui_imgui PUBLIC openui_lang imgui_lib implot_lib)
  if(MSVC)
    target_compile_options(openui_imgui PRIVATE /W4)
  else()
    target_compile_options(openui_imgui PRIVATE -Wall -Wextra)
  endif()

  # ─── Component coverage test (headless ImGui + ImPlot) ────────────────────
  if(OPENUI_BUILD_TESTS)
    FetchContent_Declare(
      nlohmann_json
      GIT_REPOSITORY https://github.com/nlohmann/json.git
      GIT_TAG v3.11.3
      GIT_SHALLOW TRUE
    )
    set(JSON_BuildTests OFF CACHE INTERNAL "")
    set(JSON_Install OFF CACHE INTERNAL "")
    FetchContent_MakeAvailable(nlohmann_json)

    add_executable(openui_component_coverage_test tests/component_coverage_test.cpp)
    target_link_libraries(openui_component_coverage_test PRIVATE
      openui_imgui nlohmann_json::nlohmann_json)
    target_compile_definitions(openui_component_coverage_test PRIVATE
      OPENUI_STANDARD_LIBRARY_JSON="${CMAKE_CURRENT_SOURCE_DIR}/spec/standard_library_86.json"
      OPENUI_FIXTURES_DIR_DEFAULT="${OPENUI_FIXTURES_DIR}")
    if(MSVC)
      target_compile_options(openui_component_coverage_test PRIVATE /W4)
    else()
      target_compile_options(openui_component_coverage_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME openui_component_coverage COMMAND openui_component_coverage_test)
  endif()
endif()

# ─── Conformance test runner (nlohmann/json is test-only) ────────────────────
if(OPENUI_BUILD_TESTS)
  enable_testing()
  if(NOT TARGET nlohmann_json::nlohmann_json)
    include(FetchContent)
    FetchContent_Declare(
      nlohmann_json
      GIT_REPOSITORY https://github.com/nlohmann/json.git
      GIT_TAG v3.11.3
      GIT_SHALLOW TRUE
    )
    set(JSON_BuildTests OFF CACHE INTERNAL "")
    set(JSON_Install OFF CACHE INTERNAL "")
    FetchContent_MakeAvailable(nlohmann_json)
  endif()

  add_executable(openui_conformance_test tests/conformance_runner.cpp)
  target_link_libraries(openui_conformance_test PRIVATE openui_lang nlohmann_json::nlohmann_json)
  target_compile_definitions(openui_conformance_test PRIVATE
    OPENUI_FIXTURES_DIR_DEFAULT="${OPENUI_FIXTURES_DIR}")
  add_test(NAME openui_conformance
           COMMAND openui_conformance_test ${OPENUI_FIXTURES_DIR})
endif()

# ─── App (Dear ImGui) ────────────────────────────────────────────────────────
if(OPENUI_BUILD_APP AND NOT OPENUI_BUILD_RENDERER)
  message(WARNING "openui: OPENUI_BUILD_APP=ON needs OPENUI_BUILD_RENDERER=ON; skipping the app")
endif()

if(OPENUI_BUILD_APP AND OPENUI_BUILD_RENDERER)
  if(EMSCRIPTEN)
    # Emscripten ships the GLFW headers and emits the JS implementation behind the
    # -sUSE_GLFW=3 port, so there is no system package to find and no source to fetch.
    add_library(openui_glfw INTERFACE)
    target_compile_options(openui_glfw INTERFACE "-sUSE_GLFW=3")
    target_link_options(openui_glfw INTERFACE "-sUSE_GLFW=3")
    message(STATUS "openui: using the Emscripten GLFW/WebGL2 port (-sUSE_GLFW=3)")
  else()
    # Native windowing: prefer the system glfw3 (libglfw3-dev), fall back to source.
    find_package(glfw3 3.3 QUIET)
    if(glfw3_FOUND)
      add_library(openui_glfw INTERFACE)
      target_link_libraries(openui_glfw INTERFACE glfw)
      message(STATUS "openui: using system GLFW ${glfw3_VERSION}")
    else()
      include(FetchContent)
      set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
      set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
      set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
      set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
      FetchContent_Declare(
        glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG 3.4
        GIT_SHALLOW TRUE
      )
      FetchContent_MakeAvailable(glfw)
      add_library(openui_glfw INTERFACE)
      target_link_libraries(openui_glfw INTERFACE glfw)
      message(STATUS "openui: fetching GLFW from source")
    endif()

    # Threads::Threads would put -pthread on the link line of a WASM build, which forces
    # SharedArrayBuffer and therefore COOP/COEP headers. Nothing in the web app spawns a
    # std::thread (llm_client.cpp streams through an EM_JS hook), so it is native-only.
    find_package(Threads REQUIRED)
  endif()

  # Dear ImGui GLFW + OpenGL3 backends, shared by the native and WebGL2 builds.
  add_library(openui_imgui_backends STATIC
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
    ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.h
    ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.h
  )
  target_include_directories(openui_imgui_backends PUBLIC ${imgui_SOURCE_DIR}/backends)
  target_link_libraries(openui_imgui_backends PUBLIC imgui_lib openui_glfw)
  if(EMSCRIPTEN)
    # Dear ImGui defaults to "IMGUI_IMPL_OPENGL_ES2" (WebGL1) on Emscripten; the app asks
    # for a 3.0 context and "#version 300 es" shaders, so select the ES3/WebGL2 path.
    target_compile_definitions(openui_imgui_backends PUBLIC IMGUI_IMPL_OPENGL_ES3)
  endif()

  # ─── openui_imgui_app: the Interactive Studio ────────────────────────────
  add_executable(openui_imgui_app
    src/app/main.cpp
    src/app/studio.cpp
    src/app/studio.hpp
    src/app/demos.cpp
    src/app/demos.hpp
    src/app/llm_client.cpp
    src/app/llm_client.hpp
    src/app/png_writer.hpp
  )
  target_include_directories(openui_imgui_app PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
  target_link_libraries(openui_imgui_app PRIVATE
    openui_imgui openui_imgui_backends openui_glfw)
  if(MSVC)
    target_compile_options(openui_imgui_app PRIVATE /W4)
  else()
    target_compile_options(openui_imgui_app PRIVATE -Wall -Wextra)
  endif()

  if(EMSCRIPTEN)
    set_target_properties(openui_imgui_app PROPERTIES SUFFIX ".html")
    # No Threads::Threads and no -pthread: the result runs from any static file server
    # without SharedArrayBuffer, COOP or COEP headers.
    target_link_options(openui_imgui_app PRIVATE
      "-sUSE_GLFW=3"
      "-sUSE_WEBGL2=1"
      "-sFULL_ES3=1"
      "-sALLOW_MEMORY_GROWTH=1"
      "-sWASM=1"
      "-sEXPORTED_RUNTIME_METHODS=['ccall']"
      "--shell-file=${CMAKE_CURRENT_SOURCE_DIR}/web/shell.html")
    message(STATUS "openui: building openui_imgui_app for Emscripten (WebGL2, shell web/shell.html)")
  else()
    find_package(OpenGL REQUIRED)
    find_package(CURL REQUIRED)
    target_link_libraries(openui_imgui_app PRIVATE
      OpenGL::GL CURL::libcurl Threads::Threads)
    message(STATUS "openui: building openui_imgui_app (GLFW ${glfw3_VERSION}, OpenGL, libcurl)")
  endif()

  # ─── Preset coverage: the six showcase programs stay zero-error ───────────
  if(OPENUI_BUILD_TESTS)
    add_executable(openui_preset_coverage_test
      tests/preset_coverage_test.cpp
      src/app/demos.cpp)
    target_include_directories(openui_preset_coverage_test PRIVATE
      ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(openui_preset_coverage_test PRIVATE openui_imgui)
    if(MSVC)
      target_compile_options(openui_preset_coverage_test PRIVATE /W4)
    else()
      target_compile_options(openui_preset_coverage_test PRIVATE -Wall -Wextra)
    endif()
    add_test(NAME openui_presets COMMAND openui_preset_coverage_test)
  endif()
endif()
