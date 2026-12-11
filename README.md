# openui-imgui

A native GPU renderer for [OpenUI Lang 1.0](https://github.com/thesysdev/openui) built on Dear
ImGui, ImPlot and OpenGL — plus the same renderer compiled to WebGL2/WebAssembly with
Emscripten. A language runtime parses streamed OpenUI Lang, evaluates `$state`, bindings,
actions and functions, and hands the resulting tree to a renderer that paints all 86
components of the standard library.

- **Live WebGL2/WASM Studio:** https://mevlanayalcin.github.io/openui-imgui/
- **Demo Video (52s real capture):** [demo/openui_imgui_demo.mp4](demo/openui_imgui_demo.mp4)

![SaaS analytics with ImPlot charts](demo/02_saas_charts_dark.jpg)
![Tokyo weekend planner with live Inspector](demo/01_tokyo_dark.jpg)
![Pricing configurator in Light theme](demo/04_pricing_light.jpg)

## Architecture

```
OpenUI Lang text (streamed in chunks)
        │
        ▼
┌───────────────────────────────────────────────┐
│ openui_lang  (static lib, C++20, no deps)     │
│ lexer → parser → evaluator → validation       │
│ materialize · state store · patch merge       │
│ C99 ABI: include/openui_lang/c_api.h          │
└───────────────────────────────────────────────┘
        │  evaluated tree (typed Value)
        ▼
┌───────────────────────────────────────────────┐
│ openui_imgui  (static lib)                    │
│ Dear ImGui v1.91.5 + ImPlot v0.16             │
│ 86 component widgets · theme · icon set       │
└───────────────────────────────────────────────┘
        │  ImDrawData
        ▼
┌───────────────────────┬───────────────────────┐
│ native                │ web                   │
│ GLFW 3 + OpenGL 3.2   │ GLFW port + WebGL2    │
│ core, libcurl SSE     │ (GL ES 3.0), EM_JS    │
│ worker thread         │ streaming hook        │
└───────────────────────┴───────────────────────┘
```

| Target | What it is |
| --- | --- |
| `openui_lang` | The language runtime. C++20, zero external dependencies, C99 ABI in `include/openui_lang/c_api.h`. |
| `openui_imgui` | The renderer: 86 component widgets, design tokens, Lucide-style icons, ImPlot charts. Links Dear ImGui and ImPlot, both fetched by CMake. |
| `openui_imgui_app` | The Interactive Studio executable: six demo programs, a source editor, inspector, live SSE streaming, headless `--screenshot` mode. Native and WASM from one source tree. |
| tests | `openui_conformance_test`, `openui_component_coverage_test`, `openui_preset_coverage_test`. |

Sources: `src/core/` (language), `src/renderer/` (widgets), `src/app/` (studio), `include/`,
`tests/`, `spec/standard_library_86.json`, `web/shell.html`.

## Verified results

Measured on Ubuntu 24.04 x86-64, GCC, Release build, at the time of writing:

| Check | Result | Wall time |
| --- | --- | --- |
| `openui_conformance` — official OpenUI 1.0 fixtures | **71 passed, 0 failed** (58 program, 12 interaction, 1 validation) | 0.01 s |
| `openui_component_coverage` — component registry | **86/86 components**, `openuiLibrary` 82 + `openuiChatLibrary` 4, **56 checks, 0 failures** | 0.03 s |
| `openui_presets` — interactive studio programs | **6/6 presets, 0 parse errors**, **65 checks, 0 failures** | 0.03 s |
| `ctest` | **3/3 suites, 100% passed** | 0.07 s total |

Supporting numbers from the same runs:

- One program that instantiates all 86 components: `rendered 140 elements, 72 component
  types, 22350 draw vertices`.
- Component gallery preset: `tree instantiates 82 of 82 standard components`.
- Headless frames are checked for content, not just written: each 1440×900 capture asserts
  non-zero luma standard deviation, `parse_errors=0` and `unresolved=0`. Five presets were
  captured and inspected; `streaming-stress` is exercised by the preset test only.

## Build and run (native)

Dependencies: CMake ≥ 3.20, a C++20 compiler, OpenGL, and GLFW 3 + libcurl (the system
packages are used when present, GLFW is otherwise fetched and built from source).

```bash
# Debian/Ubuntu dependencies
sudo apt install build-essential cmake libglfw3-dev libcurl4-openssl-dev libgl1-mesa-dev

# Configure, build, test, run — one line
cmake -B build -DCMAKE_BUILD_TYPE=Release \
  && cmake --build build -j"$(nproc)" \
  && ctest --test-dir build --output-on-failure \
  && ./build/openui_imgui_app
```

Runtime options:

```bash
./build/openui_imgui_app --preset 1 --theme dark      # SaaS dashboard
./build/openui_imgui_app --theme light                # light tokens
./build/openui_imgui_app --screenshot 2 shot.png      # headless 1440x900 PNG, prints frame stats
./build/openui_imgui_app --help
```

The conformance runner reads `OPENUI_FIXTURES_DIR` (default
`../_openui_ref/spec/fixtures/1.0`). Build the core and tests without the renderer using
`-DOPENUI_BUILD_RENDERER=OFF -DOPENUI_BUILD_APP=OFF`.

`--screenshot` still opens a GLFW window (hidden), so on a headless machine run it under
`xvfb-run -a -s "-screen 0 1440x900x24" ./build/openui_imgui_app --screenshot 0 shot.png`.
A successful capture prints the frame metrics and exits 0, for example
`SCREENSHOT OK preset=0 id=tokyo-weekend verts=5336 parse_errors=0 unresolved=0
size=1440x900 ... stddev=17.70 non_black=1296000`.

### Live streaming (Nebius Token Factory)

The app streams an OpenAI-compatible `/chat/completions` endpoint over SSE with libcurl on a
worker thread; the UI thread drains the chunks once per frame.

```bash
export NEBIUS_API_KEY="your-token"
./build/openui_imgui_app
```

- Default endpoint `https://api.tokenfactory.nebius.com/v1`, default model
  `deepseek-ai/DeepSeek-V4.1-Flash-1017`.
- `OPENUI_API_KEY` is accepted as a fallback; either variable can be overridden by the key
  field in *API Settings* (nothing is compiled in).
- Without a key the studio still runs: presets, editor and renderer work offline, and the
  panel reports `No API key. Set NEBIUS_API_KEY or OPENUI_API_KEY...`.

## Build (Emscripten / WebGL2)

No system libraries are needed inside the container: GLFW and the GL ES 3 headers come with
the toolchain (`-sUSE_GLFW=3`), and Dear ImGui is compiled for ES3 with
`IMGUI_IMPL_OPENGL_ES3`.

```bash
docker run --rm -v "$PWD":/src -w /src emscripten/emsdk:latest bash -c '
  set -e
  emcmake cmake -B build-wasm -DCMAKE_BUILD_TYPE=Release \
    -DOPENUI_BUILD_TESTS=OFF -DOPENUI_BUILD_RENDERER=ON -DOPENUI_BUILD_APP=ON \
    -DFETCHCONTENT_SOURCE_DIR_IMGUI=/src/build/_deps/imgui-src \
    -DFETCHCONTENT_SOURCE_DIR_IMPLOT=/src/build/_deps/implot-src
  cmake --build build-wasm -j"$(nproc)"'

mkdir -p web-dist
cp build-wasm/openui_imgui_app.html web-dist/index.html
cp build-wasm/openui_imgui_app.js   web-dist/openui_imgui_app.js
cp build-wasm/openui_imgui_app.wasm web-dist/openui_imgui_app.wasm

python3 -m http.server 8080 --directory web-dist
# open http://127.0.0.1:8080/
```

Output (Release, emsdk):

| File | Size |
| --- | --- |
| `openui_imgui_app.wasm` | 1 554 466 bytes |
| `openui_imgui_app.js` | 134 249 bytes |
| `index.html` (shell `web/shell.html`) | 3 162 bytes |

The WASM build links no `-pthread`: the generated JS contains no `pthread` or
`SharedArrayBuffer` references, so the page runs from any static file server without COOP or
COEP headers. The web build has no libcurl; streaming is delegated to a host hook. Define
`window.openuiStreamRequest(url, key, model, body)` before the module starts (the commented
bridge in `web/shell.html` shows the fetch + SSE loop) and text arrives through
`Module.ccall('openuiLlmChunk', ...)`. Without the hook the studio renders presets and the
editor normally and reports that web streaming needs the hook.

## Integration

### CMake (FetchContent)

```cmake
include(FetchContent)

set(OPENUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)   # library consumers do not need the suites
set(OPENUI_BUILD_APP   OFF CACHE BOOL "" FORCE)   # skip the executable, keep the renderer

set(OPENUI_IMGUI_REPOSITORY "https://github.com/your-org/openui-imgui.git")  # your clone/remote
set(OPENUI_IMGUI_TAG        "v0.1.0")

FetchContent_Declare(openui_imgui
  GIT_REPOSITORY ${OPENUI_IMGUI_REPOSITORY}
  GIT_TAG        ${OPENUI_IMGUI_TAG}
  GIT_SHALLOW    TRUE)
FetchContent_MakeAvailable(openui_imgui)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE openui_imgui openui_lang)
```

`openui_imgui` links `openui_lang` and the Dear ImGui/ImPlot targets it creates, so one link
line is enough. For a vendored copy, `add_subdirectory(third_party/openui-imgui)` is
equivalent.

### C99 ABI (`include/openui_lang/c_api.h`)

```c
#include <stdio.h>
#include "openui_lang/c_api.h"

int main(void) {
  const char* library =
      "{\"root\":\"Stack\",\"components\":{\"Stack\":{\"props\":[\"children\"]},"
      "\"Text\":{\"props\":[\"value\"]}}}";

  openui_parser* parser = openui_parser_create(library, NULL);   /* NULL: use library root */
  openui_parser_push(parser, "root = Stack([title])\n", 0);       /* 0 = stream continues */
  openui_parser_push(parser, "title = Text(\"hello from C\")\n", 1); /* 1 = last chunk */

  char* result = openui_parser_finish(parser);   /* canonical result JSON */
  printf("%s\n", result);

  openui_free_string(result);
  openui_parser_destroy(parser);
  return 0;
}
```

Compiled with `gcc -std=c99 -Wall -Wextra -Iinclude smoke.c build/libopenui_lang.a -lstdc++
-lm`, that program prints:

```json
{
  "root": {
    "type": "Stack",
    "props": {
      "children": [
        {
          "type": "Text",
          "props": {
            "value": "hello from C"
          }
        }
      ]
    }
  },
  "errors": [],
  "unresolved": [],
  "orphans": [],
  "incomplete": false,
  "state": {}
}
```

Every returned `char*` is caller-owned UTF-8; failures return `NULL` with the message in
`openui_last_error()`. Also exported: `openui_parser_result_json`, `openui_parser_eval_json`,
`openui_state_set_json`, `openui_state_get_json`, `openui_parser_merge_patch`.

## Component support: 86/86

Grouped as the library reports them (`openuiLibrary` = 82, the four chat-only components are
`FollowUpBlock`, `FollowUpItem`, `SectionBlock`, `SectionItem`).

| Group | # | Components |
| --- | --- | --- |
| Layout | 12 | Accordion, AccordionItem, Carousel, Modal, SectionBlock, SectionItem, Separator, Stack, Steps, StepsItem, TabItem, Tabs |
| Content | 11 | Callout, Card, CardHeader, CodeBlock, Image, ImageBlock, ImageGallery, InlineHeader, MarkDownRenderer, TextCallout, TextContent |
| Forms (bindings) | 19 | CheckBoxGroup, CheckBoxItem, ChipItem, Chips, DatePicker, Form, FormControl, Input, Label, OptionCard, OptionCards, RadioGroup, RadioItem, Select, SelectItem, Slider, SwitchGroup, SwitchItem, TextArea |
| Tables | 3 | Col, EditableTable, Table |
| Cards | 17 | BoldText, CompositeCardBlock, CompositeCardItem, ContextCardBlock, ContextCardItem, IconText, ImageText, ImageTextLarge, MetricIndicatorInline, MetricIndicatorWithStrikethrough, OverviewCardBlock, OverviewCardItem, SnippetCardBlock, SnippetCardItem, Text, VisualCardBlock, VisualCardItem |
| Data display | 6 | EntityList, Icon, ListBlock, ListItem, Tag, TagBlock |
| Charts (2D, ImPlot) | 6 | AreaChart, BarChart, HorizontalBarChart, LineChart, RadarChart, Series |
| Charts (1D, ImPlot) | 4 | PieChart, RadialChart, SingleStackedBarChart, Slice |
| Charts (scatter, ImPlot) | 3 | Point, ScatterChart, ScatterSeries |
| Buttons | 3 | Button, Buttons, IconButton |
| Chat blocks | 2 | FollowUpBlock, FollowUpItem |

Charts render through ImPlot (`PlotLine`, `PlotShaded`, `PlotStairs`, `PlotBarGroups`,
`PlotPieChart`, `PlotScatter`) and draw onto the same ImGui draw list as the rest of the UI,
so they need no second GPU context, texture or framebuffer.

## Notes and limits

- The WASM artifacts were verified here by build (zero errors), served MIME type
  (`application/wasm`), `\0asm` magic bytes and matching SHA-256 over HTTP; rendering inside
  a browser was not exercised in this headless build environment.
- `--screenshot` is native-only; the web build renders interactively through
  `emscripten_set_main_loop_arg`.
- Fonts: the renderer loads a TTF ladder from well-known system paths, overridable with
  `OPENUI_FONT_REGULAR`, `OPENUI_FONT_BOLD`, `OPENUI_FONT_ITALIC` and `OPENUI_FONT_MONO`, and
  otherwise falls back to ImGui's built-in font. The WASM bundle ships no font files, so the
  web build uses the built-in font unless you embed one.
- The external calls are limited to what the app itself needs: glfw/libcurl on native, the
  `window.openuiStreamRequest` hook on web.
- Dear ImGui v1.91.5 and ImPlot v0.16 are fetched at configure time (fixed tags, shallow
  clones); nlohmann/json v3.11.3 is used only by the tests.

## License

MIT — see `LICENSE`. Copyright (c) 2026 Mevlana Yalcin / BedirAI.
