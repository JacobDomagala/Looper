[![Windows](https://github.com/JacobDomagala/Looper/actions/workflows/windows.yml/badge.svg)](https://github.com/JacobDomagala/Looper/actions/workflows/windows.yml?query=branch%3Amaster)
[![Ubuntu](https://github.com/JacobDomagala/Looper/actions/workflows/ubuntu.yml/badge.svg)](https://github.com/JacobDomagala/Looper/actions/workflows/ubuntu.yml?query=branch%3Amaster)

# Looper
Looper is a game engine with an integrated editor and a 2D type game with a level editor, all written in modern C++20. It uses Vulkan for rendering and ImGui/glfw3 for UI and window/input handling. The project is compatible with Ubuntu and Windows.

![gif](https://raw.githubusercontent.com/wiki/JacobDomagala/Looper/gizmo.gif)
****
![gif](https://raw.githubusercontent.com/wiki/JacobDomagala/Looper/animation.gif)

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

## Usage
On Linux, run `./build/Editor` from the repository root. The editor and game use the SDK's validation layers when available. If the Khronos validation layer is missing, they log a warning and continue without validation.

When CMake finds the Linux SDK validation layer, it generates launchers at `build/Editor` and `build/Looper`. These respect existing `VK_LAYER_PATH` and `VK_ADD_LAYER_PATH` settings. For native debugging, source the SDK environment and open `build/Editor.bin` or `build/Looper.bin`.

1. Run the compiled binary to launch the Looper game engine and editor.
2. Create custom levels in the level editor.
3. Save and load levels.
4. Switch to "game-mode" to play your custom levels in the 2D type game.

## Radiance cascades
Load `assets/levels/RadianceDemo.dgl` to try the 2D lighting system. Enable it for other levels under **Level → Lighting**, then edit each object's emission and light-blocking properties. See [the lighting guide](docs/radiance_cascades.md) for the API, implementation details, and tests.

## Contributing
If you would like to contribute to the project, please fork the repository and submit a pull request with your proposed changes. We welcome any improvements or new features that enhance the functionality and user experience of Looper.

## Youtube
For past and future video logs, please visit my [Youtube](https://www.youtube.com/watch?v=v3C8wLfSl2I&list=PLRLVUsGGaSH-s0A_2w_eo2LQEfTZuqi7Y) channel. <br>
[![Playlist](https://img.youtube.com/vi/FSUvkXoqPe4/0.jpg)](https://www.youtube.com/watch?v=v3C8wLfSl2I&list=PLRLVUsGGaSH-s0A_2w_eo2LQEfTZuqi7Y "YouTube Playlist")

## License
Please refer to the LICENSE file in the repository for details on the licensing of this project.
