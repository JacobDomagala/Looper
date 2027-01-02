[![Windows](https://github.com/JacobDomagala/Looper/actions/workflows/windows.yml/badge.svg)](https://github.com/JacobDomagala/Looper/actions/workflows/windows.yml?query=branch%3Amaster)
[![Ubuntu](https://github.com/JacobDomagala/Looper/actions/workflows/ubuntu.yml/badge.svg)](https://github.com/JacobDomagala/Looper/actions/workflows/ubuntu.yml?query=branch%3Amaster)
[![macOS](https://github.com/JacobDomagala/Looper/actions/workflows/macos.yml/badge.svg)](https://github.com/JacobDomagala/Looper/actions/workflows/macos.yml?query=branch%3Amaster)

# Looper
Looper is a top-down 2D game engine and integrated level editor written in modern C++20, using Vulkan for rendering and Dear ImGui / GLFW for UI and input. Compatible with Ubuntu, Windows, and macOS.

![2D Radiance Cascades lighting in the editor](https://raw.githubusercontent.com/wiki/JacobDomagala/Looper/lighting.webp)
****
![Path and sprite-sheet animation in the editor](https://raw.githubusercontent.com/wiki/JacobDomagala/Looper/editor_animation.webp)

## Features
- **2D Radiance Cascades lighting** — emissive sprites, shadows, height & normal maps, animated/rotating lights, optional bounce GI, and configurable lighting resolution up to 4K.
- **Integrated level editor** — transform gizmos, named groups, multi-object bulk editing, 100-step undo/redo, simultaneous path & sprite-sheet animation previews, and a built-in CPU/GPU profiler (`F3`).
- **Collision & pathfinding** — pixel-accurate alpha masks on a 32 px grid with 8-way A* that prevents corner clipping.
- **4K & multi-monitor ready** — JSON configuration for `Windowed`, `Borderless`, and `Fullscreen` modes, native/custom resolutions, live resizing, and automatic HiDPI UI scaling.
- **Modern Vulkan renderer** — Vulkan 1.3/1.4 dynamic rendering and Synchronization2 with parallel texture loading and VMA.

## Included levels
Open any `.dgl` level from `assets/levels/` in the editor (keep companion `.editor.dgl` files alongside them to preserve editor groups):

| Level | Description |
| --- | --- |
| [RelayMarket.dgl](assets/levels/RelayMarket.md) | Night market plaza with environment art, normal/height maps, and animated characters. |
| [RelayLastMile.dgl](assets/levels/RelayLastMile.md) | Outdoor fountain plaza, night market, repair sheds, and freight yards leading to bay 03. |
| [RelayColdStorage.dgl](assets/levels/RelayColdStorage.md) | Multi-route indoor facility beyond bay 03 (receiving annex, sorting hall, cold chain, and clean room). |

## Requirements
- C++20 compatible compiler (e.g. GCC, Clang, MSVC)
- CMake version 3.22 or higher
- Vulkan SDK
- Conan 2

## Build
Run the following command from the repository root in Bash. If the Vulkan SDK is already configured or `glslc` is on your system path with the Vulkan development libraries installed, no extra setup is needed.

```bash
./scripts/build.sh
```

The script creates or reuses `build/` and runs Conan and CMake there. It builds Looper, the editor, and the tests in Release mode by default. For a debug build, run `BUILD_TYPE=Debug ./scripts/build.sh`.

On Linux, if you extracted the Vulkan SDK manually, you can link the directory containing `setup-env.sh` once per checkout. Replace the example path with your SDK directory.

```bash
ln -s /path/to/VulkanSDK/1.4.370.0 .vulkan-sdk
```

When `VULKAN_SDK` is unset, the script sources `.vulkan-sdk/setup-env.sh` for the build. The link is ignored by Git. To set up the SDK for the current shell instead, run `source /path/to/VulkanSDK/1.4.370.0/setup-env.sh`.

For a manual build with Ninja, use the following commands from the repository root.

```bash
mkdir -p build
cd build
conan profile detect --exist-ok
conan install .. --output-folder=build --build=missing --settings=build_type=Release --settings=compiler.cppstd=20
cmake -G Ninja -S .. -B . -DCMAKE_TOOLCHAIN_FILE=build/conan_toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build .
```

## Relay assets
The first CMake configure downloads about 861 MiB of Relay images from GitHub Releases and verifies their SHA-256 checksums. See [Relay assets](docs/relay_assets.md) for offline builds, asset updates and packaging the editor and game.

## Configuration
Display, lighting, and simulation settings live in `assets/config.json` (override the file path with `--config <path>`):

- **`Display`** (shared defaults, overridden per app under **`Editor.Display`** and **`Game.Display`**):
  - `Mode` — `"Windowed"`, `"Borderless"`, or `"Fullscreen"`
  - `Resolution` — `"Native"`, `"3840x2160"`, `[3840, 2160]`, or `{"Width": 3840, "Height": 2160}`
  - `Monitor` / `RefreshRate` — target display index (`0` = primary) and `"Native"` or Hz for exclusive fullscreen
  - `Resizable` — enable live window resizing in windowed mode
  - `UIScale` — `"Auto"` (scales cleanly for 1080p / 1440p / 4K and HiDPI) or an explicit scale factor
  - `ViewHeight` — vertical world units visible at default zoom (`1080` keeps identical framing at 4K; `0` maps 1:1 to pixels)
- **`Lighting.MaxResolution`** — longest-axis cap for Radiance Cascades (default `2560` for crisp 2560×1440 lighting at 4K; 1080p still runs at 1280×720).
- **`Simulation`** — `TargetFPS`, `RewindSeconds` (default `3.0` seconds), and `RewindRechargeRate` (default `0.35`).
- **`Game.Level`** — level loaded when launching `Looper` standalone.

## Usage
Run the editor or standalone game from the repository root:

- **Linux / macOS:** `./build/Editor` or `./build/Looper` (add `--config path/to/config.json` to override settings)
- **Windows:** `build\Editor.exe` or `build\Looper.exe`

On Linux, when CMake finds the Vulkan SDK validation layer, it generates launchers at `build/Editor` and `build/Looper` that respect existing `VK_LAYER_PATH` and `VK_ADD_LAYER_PATH` settings. If the Khronos validation layer is missing, they log a warning and continue without validation. For native debugging, source the SDK environment and open `build/Editor.bin` or `build/Looper.bin`.

### Controls
- **Editor:** `Right-click drag` pan · `Scroll` zoom · `T` / `R` / `S` translate / rotate / scale gizmo · `Ctrl+C` / `Ctrl+V` / `Delete` copy / paste / delete · `Ctrl+Z` / `Ctrl+Y` (`Ctrl+Shift+Z`) undo / redo · `F3` CPU/GPU profiler
- **Game mode:** `W A S D` move · `Left Shift` sprint · `Left Click` shoot · `R` reload · `1` / `2` / `Q` switch weapon (Kestrel / Mastiff) · `Scroll` / `+` / `-` / `0` zoom · `E` interact / pickup · hold `Left Ctrl` rewind time · `Enter` respawn when down · `Esc` exit

## Contributing
If you would like to contribute to the project, please fork the repository and submit a pull request with your proposed changes. We welcome any improvements or new features that enhance the functionality and user experience of Looper.

## YouTube
For past and future video logs, please visit my [YouTube](https://www.youtube.com/watch?v=LHaXvpxgjWc&list=PLRLVUsGGaSH-s0A_2w_eo2LQEfTZuqi7Y) channel. <br>
[![Real-Time 2D Global Illumination in C++ & Vulkan - Looper v0.1.0](https://img.youtube.com/vi/LHaXvpxgjWc/maxresdefault.jpg)](https://www.youtube.com/watch?v=LHaXvpxgjWc&list=PLRLVUsGGaSH-s0A_2w_eo2LQEfTZuqi7Y "YouTube Playlist")

## License
Please refer to the [LICENSE](LICENSE) file in the repository for details on the licensing of this project.
