# PS3 porting status

This branch contains an experimental PS3 platform path for Luanti. It is not yet a working PS3 game build.

## Current implementation

- The PPU cross-toolchain file is in `cmake/toolchains/ps3dev.cmake`.
- The Irrlicht SDL device has a PS3 conditional path: it initializes SDL for joystick/events without creating an SDL video window, uses a fixed 1280x720 logical display, and creates its graphics context through `CEGLManager`.
- The PS3 input path opens the first SDL joystick and translates its four analog axes and button events into Irrlicht gamepad events.
- `CEGLManager` uses EGL's default display and desktop OpenGL API for the RSXGL backend.
- `OpenGL3/DriverGL3.cpp` has a PS3-only OpenGL 3.1 core-profile version check. This is an experimental compatibility path; it does not prove that every GL operation Luanti needs is implemented by RSXGL.
- SDL2_PSL1GHT is being used for event/controller support, not as Luanti's 3D renderer.

## Recent correctness fix

The EGL surface creation path previously logged a failure but still returned success. It now returns false when EGL cannot create a surface, preventing later context setup from proceeding with an invalid surface.

## Known blockers

1. RSXGL feature coverage must be checked against the actual calls made by Irrlicht and Luanti. A successful compile does not prove the renderer can initialize or draw correctly.
2. The PS3 device path must be linked into a complete Luanti client executable.
3. Luanti's required libraries (Lua, SQLite, zlib, PNG/JPEG, FreeType, libzip, zstd, and related dependencies) need PS3-compatible builds and correct static link order.
4. The client needs PS3-specific packaging, filesystem paths, controller-focused menus, and real-console testing.
5. Network client support must be tested after local world loading works; hosting a server on the console is not part of the first milestone.

## CI status

GitHub Actions run [50313275267](https://github.com/avomoook-crypto/Luanti-PS3/actions/runs/50313275267) passed the PPU compiler check and compiled a small C++17 object for the PS3 target. It did not build Luanti, create an EBOOT, or create a PKG. The RSXGL/EGL integration and full-client build are not yet verified by that run.

## Milestones

1. **Platform bootstrap:** link a minimal PS3 executable, initialize RSX/EGL, display a 720p frame, read a DualShock 3, and exit cleanly.
2. **Local client:** link the Luanti client, show its menu, load a local world, render terrain, and save/reload it.
3. **Network client:** connect to an existing Luanti server.
4. **Polish:** tune performance and controller navigation on real PS3 hardware.

No installable PS3HEN PKG or tested EBOOT is available yet.
