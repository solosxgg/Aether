# AbsentMotion / Aether Engineering Rules

## Build System & Toolchain
- **AGP**: `9.4.1`
- **Kotlin & Compose Plugin**: `2.4.21`
- **SDK**: `compileSdk = 37`, `targetSdk = 37` (`minSdk = 33` default/`foss`, `minSdk = 26` for `compat`/`compat32`)
- **NDK**: `30.0.16248370`
- **CMake**: `3.31.6`
- **STL**: `c++_static`

## C++20 Constraints (`shared/cpp/CMakeLists.txt`)
- Native code compiles with `-std=c++20 -fno-rtti -fno-exceptions -fvisibility=hidden`.
- **NEVER** use `try`/`catch`, `throw`, or `dynamic_cast` in C++ code.

## Graphics & Skia Constraints
- Keep all prebuilt static Skia libraries intact.
- When running custom raw OpenGL ES 3.00 shaders alongside Skia Ganesh GL (`Backend::kGaneshGL`):
  - Always flush `GrDirectContext` before raw GL calls.
  - Always call `GrDirectContext::resetContext()` afterward so Skia's GL state cache stays valid.

## Shader Compatibility
- Write all custom effect shaders in standard **GLSL ES 3.00** (`#version 300 es`).
- Do **not** use Android-only extensions inside effect shaders so they remain portable to WebGL 2.0.

## Safety & CI
- Never break `tools/apk_check.py` or `tools/api_floor.py`.
- Keep commits small, modular, and scoped to one feature at a time.
