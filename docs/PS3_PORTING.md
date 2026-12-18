# PS3 porting plan

This document records the first source audit for a native PlayStation 3 port of Luanti.
It is a work plan, not a claim that the engine currently builds or runs on PS3.

## Current source baseline

The fork is based on Luanti 5.19.0-dev and its bundled Irrlicht-derived renderer.

The current Irrlicht device path is SDL-only:

- `irr/src/CMakeLists.txt` unconditionally defines `_IRR_COMPILE_WITH_SDL_DEVICE_`.
- The same CMake file requires SDL2 (or SDL3 when selected).
- `irr/src/Irrlicht.cpp` creates `CIrrDeviceSDL` for `EIDT_SDL` and `EIDT_BEST`.
- `CIrrDeviceSDL` owns the SDL window, graphics context, event pump, keyboard/mouse input, and gamepad events.
- The renderer is compiled separately from the device, with OpenGL/OpenGL3 selected by CMake.

Consequently, disabling SDL alone cannot produce a usable client: there would be no device to create a display/context or deliver input events.

## External PS3 graphics/input candidates audited

Two existing projects are relevant, but neither is yet proven to run this Luanti client unchanged:

- `sergiou87/SDL2_PSL1GHT` and the maintained fork `humbertodias/SDL2_PSL1GHT` provide an SDL2 video backend for PSL1GHT. The latter's `src/video/psl1ght/SDL_PSL1GHTvideo.c` initializes RSX directly, but its matching `src/render/psl1ght/SDL_PSL1GHTrender.c` is a software-surface/SDL_Renderer implementation. The PS3 video backend does not provide SDL's OpenGL context API (`SDL_GL_CreateContext` / `SDL_GL_SwapWindow`) that Irrlicht's current `CIrrDeviceSDL` path requires. Therefore this SDL port is useful for input/window experiments but is not a drop-in graphics solution for Luanti.
- `HACKERCHANNEL/PSL1GHT` documents DualShock 3 support, filesystem access, and Berkeley sockets. Its README notes incomplete hostname lookup support, which may affect connecting to servers by hostname.
- `gzorin/RSXGL` advertises an OpenGL 3.1 implementation, but its STATUS file lists missing GLSL 1.40 support and other incomplete GL features. Luanti prefers its OpenGL 3+ driver but can fall back to legacy OpenGL or GLES2. Do not assume RSXGL is compatible until Luanti's shader and texture paths are checked against its actual implementation.

The SDL2_PSL1GHT source audit has now confirmed the graphics-context gap: it can initialize the RSX and present through its own 2D renderer, but does not supply the OpenGL context path Luanti currently expects. Do not wire this SDL port into the current Irrlicht device and claim a 3D client. The next graphics investigation is whether RSXGL can provide a sufficiently compatible OpenGL implementation, or whether Irrlicht needs a dedicated RSX renderer/device.

## Port architecture

The PS3 target needs a native Irrlicht device implementation, selected explicitly by the device factory. It should initially derive from `CIrrDeviceStub` and provide:

1. A fixed 1280x720 display/swap path suitable for the PS3 video output.
2. A graphics context/device integration compatible with a renderer actually available on PS3.
3. A frame/event pump and clean shutdown behavior.
4. DualShock 3 button and analog-axis events translated into Irrlicht's existing event types.
5. A no-mouse UI path, with controller navigation usable in menus and in-world.
6. Timer, filesystem, logging, and error-reporting behavior that does not depend on SDL.

The renderer choice is a gating decision. Before enabling an OpenGL driver, verify that the chosen PS3 graphics layer implements the exact GL profile and entry points used by this Irrlicht fork. If it does not, a renderer adaptation is required; a successful compile of the device alone is not enough.

## Initial build scaffold

`cmake/toolchains/ps3dev.cmake` now selects the PPU compiler tools from a PS3DEV installation and restricts CMake's target-library/header search to the PPU SDK and PPU portlibs. GitHub Actions has successfully verified the PPU compiler, compiled the C++17 smoke object, and configured/built a CMake object target with this toolchain (run: https://github.com/avomoook-crypto/Luanti-PS3/actions/runs/50314189503). This validates the compiler/toolchain discovery only; it does not build Luanti or solve its dependency and graphics requirements.

The current PS3DEV setup guide recommends using its prebuilt environment or building it under Linux/Ubuntu WSL on Windows, then exporting `PS3DEV` and `PSL1GHT`. See https://github.com/ps3dev/ps3dev for the maintained environment instructions.

## Build and dependency work

- Add a PS3 CMake platform/toolchain configuration and disable host-only targets (tests, docs, server executable where appropriate).
- Remove the unconditional SDL requirement only when the PS3 device implementation is included in the target.
- Audit each third-party dependency for a PS3-compatible library/build: Lua, SQLite, zlib, PNG/JPEG, FreeType, libzip, OpenSSL/cURL as needed.
- Keep client networking enabled. The initial milestone is connecting to existing Luanti servers, not hosting a server on the console.
- Disable optional sound initially if no compatible audio backend is available; this must not disable networking or world loading.

## Milestones and acceptance checks

### 1. Platform bootstrap
A PS3-targeted executable links against the selected PS3 SDK/toolchain, starts on PS3HEN, presents a 720p frame, reads the controller, and exits cleanly.

### 2. Local client
The client opens the main menu, loads a local world, renders terrain, and saves/reloads the world without corruption.

### 3. Network client
The client resolves/connects to an existing Luanti server, exchanges protocol traffic, and can join and play. Keep this separate from hosting.

### 4. Performance and polish
Profile frame time and memory on real PS3 hardware; then tune view distance, texture sizes, mesh generation, and controller mappings.

## Current status

The PS3 compiler/CMake smoke test passes in GitHub Actions. The source audit has also ruled out treating SDL2_PSL1GHT's 2D renderer as a drop-in OpenGL backend. No Luanti client, PS3 device/3D renderer, dependency set, EBOOT, or installable PKG has been created or tested yet.
