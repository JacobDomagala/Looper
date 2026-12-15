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
With the Vulkan SDK environment set up, run this from the repository root in Bash.

```bash
./scripts/build.sh
```

The script creates or reuses `build/` and runs Conan and CMake there. It builds Looper, the editor, and the tests in Release mode by default. For a debug build, run `BUILD_TYPE=Debug ./scripts/build.sh`.

For a manual build with Ninja, use the following commands from the repository root.

```bash
mkdir -p build
cd build
conan profile detect --exist-ok
conan install .. --output-folder=build --build=missing --settings=build_type=Release --settings=compiler.cppstd=20
cmake -G Ninja -S .. -B . -DCMAKE_TOOLCHAIN_FILE=build/conan_toolchain.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build .
```

## Usage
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
