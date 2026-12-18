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

- `sergiou87/SDL2_PSL1GHT` contains SDL 2.0.13 and a configure script enabling its PSL1GHT video backend. This is close enough to Luanti's SDL2 minimum version (2.0.10) to justify a compatibility experiment. Its README does not establish that it supplies the OpenGL context behavior Irrlicht expects, so that must be tested before adopting it.
- `HACKERCHANNEL/PSL1GHT` documents DualShock 3 support, filesystem access, and Berkeley sockets. Its README notes incomplete hostname lookup support, which may affect connecting to servers by hostname.
- `gzorin/RSXGL` advertises an OpenGL 3.1 implementation, but its STATUS file lists missing GLSL 1.40 support and other incomplete GL features. Luanti prefers its OpenGL 3+ driver but can fall back to legacy OpenGL or GLES2. Do not assume RSXGL is compatible until Luanti's shader and texture paths are checked against its actual implementation.

The lowest-risk experiment is to build a tiny SDL2_PSL1GHT + graphics-context smoke test with the PS3 toolchain first. If that cannot create a context usable by Irrlicht, the project will need a dedicated device/context path instead.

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

`cmake/toolchains/ps3dev.cmake` now selects the PPU compiler tools from a PS3DEV installation and restricts CMake's target-library/header search to the PPU SDK and PPU portlibs. It is only a cross-compiler configuration scaffold; it has not yet been exercised against a local PS3DEV installation and does not solve the engine's dependency or graphics requirements.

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

Only source inspection and this plan are complete. No PS3 device backend, toolchain, dependency port, EBOOT, or PKG has been created or tested yet.
