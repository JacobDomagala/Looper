# Relay assets

A normal CMake configure installs the images under `assets/images/Relay` and two level previews under `assets/levels`. The first download is about 861 MiB. Allow about 1.7 GiB for the ZIPs and extracted images together. Each ZIP is checked against the SHA-256 digest in [the manifest](../assets/manifest.json) before extraction. The levels, animation definitions, other metadata and shaders stay in Git.

## Offline builds and repairs

For an offline checkout, copy the four ZIPs from the [asset release](https://github.com/JacobDomagala/Looper/releases/tag/assets-v1.0.0) into `.cache/looper-assets/` before running CMake. Use the tag and filenames in the manifest for your branch. You can also reuse the ZIPs from another checkout.

Reconfiguring skips installed packs. A missing image or changed pack checksum triggers extraction of that entire pack. To repair an edited or corrupt image, remove the corresponding `.zip.installed` file from the cache and reconfigure. Back up any local art changes first. To work on images without automatic installation, or to run compile-only checks, configure with `-DLOOPER_DOWNLOAD_ASSETS=OFF`. Re-enable it with `-DLOOPER_DOWNLOAD_ASSETS=ON` before running the editor, game or tests.

## Publishing an asset update

1. Start with a complete checkout and back up your original art separately. Apply the image changes. Raw frames in `Animation/Frames` and individual tiles in `Environment/Tiles` are excluded from the packs.
2. Run `python3 scripts/package_assets.py assets-v1.0.1` with an unused version. This writes four ZIPs to `build/assets-v1.0.1/` and updates the manifest. Check the image counts and the manifest diff.
3. Create a GitHub release for that tag on a clean commit, attach all four ZIPs and leave the latest application release unchanged. For example, run `gh release create assets-v1.0.1 build/assets-v1.0.1/*.zip --latest=false --title "Relay assets v1.0.1" --notes "Relay image packs"` from Bash. Keep older packs available for previous checkouts.
4. Verify a fresh configure, then commit the manifest with the related level or metadata changes. Never commit the ZIPs.

## Packaging the editor and game

Start from a clean checkout so personal levels and images are excluded. After installing the Release dependencies as described in the [build instructions](../README.md#build), use a separate build directory on each target OS.

```bash
cmake -S . -B build/portable -DCMAKE_BUILD_TYPE=Release -DLOOPER_PORTABLE=ON -DBUILD_TESTING=OFF -DCMAKE_TOOLCHAIN_FILE="$PWD/build/build/conan_toolchain.cmake"
cmake --build build/portable --config Release --target package
```

The ZIP in `build/portable/` includes the editor, game, compiled shaders and runtime assets. Extract the archive and launch the executable **from the extracted directory** so relative paths resolve. The target machine needs Vulkan drivers and the usual system runtime libraries.
