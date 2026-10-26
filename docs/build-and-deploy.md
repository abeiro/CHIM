# Build and Deploy

How to build `chim.dll` and assemble a folder that installs as a Skyrim / MO2 mod.

## Tools

- Visual Studio 2022 with the "Desktop development with C++" workload (MSVC x64, Windows SDK and the bundled vcpkg).
- CMake 3.24 or newer (the copy bundled with Visual Studio works).
- Git, used by CMake to fetch the pinned dependencies.

Use the vcpkg bundled with Visual Studio. An older standalone vcpkg that is not a git clone cannot resolve the `builtin-baseline` in `vcpkg.json` and fails at configure time. Setting `VCPKG_ROOT` only for the configure command, as below, overrides any other copy configured on the machine.

## Configure (once per build folder)

Use a build folder outside the repository. The first configure downloads CommonLibSSE-NG, cpp-httplib and nlohmann/json, and has vcpkg build spdlog, fmt and rapidcsv, so it takes a few minutes.

```bat
set VCPKG_ROOT=C:\Program Files\Microsoft Visual Studio\2022\Community\VC\vcpkg
cmake -S . -B ..\build -G "Visual Studio 17 2022" -A x64 ^
  -DCMAKE_TOOLCHAIN_FILE="%VCPKG_ROOT%\scripts\buildsystems\vcpkg.cmake" ^
  -DVCPKG_TARGET_TRIPLET=x64-windows-static-md
```

## Build

```bat
cmake --build ..\build --config Release
```

Outputs `..\build\Release\chim.dll` and `..\build\Release\chim_probe.exe`. After code changes, only this command is needed; CMake re-runs the configure step by itself when `CMakeLists.txt` changes.

## Deploy

```bat
cmake --build ..\build --config Release --target deploy
```

This builds `chim.dll` if needed and fills `..\build\deploy` with the mod layout. The folder mirrors Skyrim's `Data` folder, as an MO2 mod does, so it has no `Data` folder of its own:

```
CHIM.esp                    from the repository root or its Data folder
LICENSE                     from the repository root
PrismaUI/views/CHIM4/...    UI files from the repository's Data folder
SKSE/
  Plugins/
    chim.dll                from this build
    chim.ini                from the repository's Data folder
```

- The contents of the repository's `Data` folder are copied as is to the top of the deploy folder. New game files such as ESPs or compiled Papyrus scripts only need to be placed there.
- Files kept in the repository root are listed in `CHIM_DEPLOY_ROOT_FILES` at the top of `cmake/Deploy.cmake`. Missing ones are skipped with a message, so the list can name files that do not exist yet.
- The default deploy folder is cleared before every run, so files removed from the repository do not linger.

To refresh the mod folder on every normal build instead, configure with `-DCHIM_DEPLOY_ON_BUILD=ON`. The `x64-Debug-Deploy` and `x64-RelWithDebInfo-Deploy` configurations in `CMakeSettings.json` do this for Visual Studio; their mod folder is `build-vs\<configuration>\deploy`.

To deploy somewhere else, for example straight into an MO2 mod folder, reconfigure with `-DCHIM_DEPLOY_DIR=<path>`. A folder outside the build folder is only overwritten, never cleared, so files removed from the repository must be deleted there by hand.

## Standalone probe only

`chim_probe` needs neither vcpkg nor CommonLibSSE-NG and builds on any platform:

```sh
cmake -S . -B ../build-chim-probe -DCHIM_BUILD_PLUGIN=OFF
cmake --build ../build-chim-probe --config Release
```

The `deploy` target exists only when the plugin is built.

## What a build does not prove

A successful build and deploy show that the code compiles and the files land in the right places. They do not show that the plugin loads or works in Skyrim; that needs an in-game check.
