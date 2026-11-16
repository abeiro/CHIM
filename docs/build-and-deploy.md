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

Outputs `..\build\Release\chim.dll`. After code changes, only this command is needed; CMake re-runs the configure step by itself when `CMakeLists.txt` changes.

## Deploy

```bat
cmake --build ..\build --config Release --target deploy
```

This builds `chim.dll` if needed and fills `..\build\deploy` with the mod layout. The folder mirrors Skyrim's `Data` folder, as an MO2 mod does, so it has no `Data` folder of its own:

```
CHIM.esp                    generated with the companion order records from the base CHIM.esp
                            (Data/, then the root, then plugin/); without Python 3 or Skyrim.esm
                            the base copy, with a warning, and refused over a CHIM.esp that
                            already has the order records (docs/design/companion-orders.md)
LICENSE                     from the repository root
...                         anything in the repository's Data folder
SKSE/
  Plugins/
    chim.dll                from this build
Scripts/
  *.pex                     Papyrus scripts compiled by this build
Source/
  Scripts/
    *.psc                   Papyrus sources from papyrus/Source
```

- The contents of the repository's `Data` folder, when it exists, are copied as is to the top of the deploy folder. New game files such as ESPs, Prisma UI views, `SKSE/Plugins/chim.ini` or compiled Papyrus scripts only need to be placed there.
- Files kept in the repository root are listed in `CHIM_DEPLOY_ROOT_FILES` at the top of `cmake/Deploy.cmake`. Missing ones are skipped with a message, so the list can name files that do not exist yet.
- The default deploy folder is cleared before every run, so files removed from the repository do not linger.
- The deploy checks its inputs before it clears, creates or copies anything. A missing generated `CHIM.esp`, one without the companion order records, or a fallback that would replace a destination `CHIM.esp` that already has them stops the deploy and leaves the destination exactly as it was (see `docs/design/companion-orders.md`).

To refresh the mod folder on every normal build instead, configure with `-DCHIM_DEPLOY_ON_BUILD=ON`. The `x64-Debug-Deploy` and `x64-RelWithDebInfo-Deploy` configurations in `CMakeSettings.json` do this for Visual Studio; their mod folder is `build-vs\<configuration>\deploy`.

To deploy somewhere else, for example straight into an MO2 mod folder, reconfigure with `-DCHIM_DEPLOY_DIR=<path>`. A folder outside the build folder is only overwritten, never cleared, so files removed from the repository must be deleted there by hand.

## Papyrus scripts

Every `.psc` in `papyrus/Source` is compiled by the `papyrus` target, which `deploy` depends on, into `..\build\papyrus`. The deploy step copies the `.pex` files to `Scripts` and the sources to `Source/Scripts`. The compiler comes from the Creation Kit; these cache variables point at it and default to a Steam install:

| Variable | Default |
| --- | --- |
| `CHIM_SKYRIM_DIR` | `C:/Program Files (x86)/Steam/steamapps/common/Skyrim Special Edition` |
| `CHIM_PAPYRUS_COMPILER` | `<CHIM_SKYRIM_DIR>/Papyrus Compiler/PapyrusCompiler.exe` |
| `CHIM_PAPYRUS_IMPORT_DIRS` | `<CHIM_SKYRIM_DIR>/Data/Scripts/Source;<CHIM_SKYRIM_DIR>/Data/Source/Scripts` |
| `CHIM_PAPYRUS_FLAGS` | `TESV_Papyrus_Flags.flg` (looked up in the import folders) |

`papyrus/Source` is always searched first. The import folders must also hold the sources the scripts extend, such as SkyUI's `SKI_ConfigBase.psc` for `CHIM_MCMConfig`; when SkyUI is installed through MO2, add its source folder to `CHIM_PAPYRUS_IMPORT_DIRS`. A compile error fails the build. When the compiler is not found, configure says so and only the sources are deployed.

## What a build does not prove

A successful build and deploy show that the code compiles and the files land in the right places. They do not show that the plugin loads or works in Skyrim; that needs an in-game check.
