# Source ownership and staging packages

Follow-up: [S101 compiler and Wait qualification](s101-papyrus-wait-qualification.md) records the later successful isolated scratch compilation, required assembler and remaining alias/authoring gate. Inventory and validation statements below describe S100.

Later MCM authoring: [CHIM SkyUI settings](skyui-mcm.md) adds the first authoritative `plugin/CHIM.esp`, one authored PSC and its isolated compiled PEX. Package schema `/2` keeps the plugin-free path and admits the two exact MCM config files only together with both reviewed optional components. This does not qualify S101's separate gameplay-package or Wait ownership work.

## Authoring inventory — 24 October 2026

At the start of S100, CHIM_4 had C++ in `src/` and maintained Prisma assets plus the intentional `chim.ini` template in `Data/`, with no authored `.psc`, compiled `.pex`, ESP, compiler wrapper, or package target. The workflow below now stages the current client. No empty ESP or example gameplay script is introduced to manufacture a pipeline demonstration.

Ownership/naming is settled: `chim.dll`, future `CHIM.esp`, and `CHIM_` for new Papyrus scripts. Future sources can use `papyrus/Source/` and `plugin/` when first authored; existing paths are not moved. A reviewed authoritative `plugin/CHIM.esp` can be a source asset, unlike generated `Data/Scripts/*.pex` or build/package output. Existing AIAgent scripts/forms and save references are not renamed, imported, or claimed compatible.

Read-only local inventory found Creation Kit **1.6.1130.0** and PapyrusCompiler/PCompiler **1.0.0.0**. Observed compiler SHA256 is `F441AFA877CE0B315C6B613DB7FE700A7BBC66B71A72FC4D0D8BC94577CEB0CE`; PCompiler.dll is `DFDC5B7C5E1CE25ECB2FDEFF4413DE1C3B623D56AA1356AD16664F9F2748DD1C`. These are observed local bytes, not a qualified stock toolchain or a guarantee of compiler behavior. The installed source directory contains 14,544 PSC files, including mod sources; `Actor.psc`, `ObjectReference.psc`, `Package.psc` and `TESV_Papyrus_Flags.flg` exist. The supplied ScriptCompile.bat points to old developer paths. No xEdit executable was found in the bounded roots checked; this is not a whole-machine absence claim. No editor/compiler, installed batch file, game or mod-manager operation was executed.

The compiler folder also contains `antlr.runtime.dll`, `Antlr3.Runtime.dll`, `Antlr3.Utility.dll` and `StringTemplate.dll`; local file/hash/version inventory is retained with the task evidence. Compiler/backend metadata contains `v2.0.50727`, but managed runtime readiness has not been executed or qualified. There is no adopted isolated compiler/dependency/import bundle.

The official [Creation Kit listing](https://store.steampowered.com/app/1946180/Skyrim_Special_Edition_Creation_Kit/) links a separate [vendor EULA](https://store.steampowered.com/eula/1946180_eula_0). This work does not establish account entitlement or redistribute any compiler/editor/import bundle. Future authoring must identify the authorized toolchain and reviewed dependency sources; installed mixed imports are not automatically adopted. No downloads, installations or licensing assumptions are needed for the current DLL/Data staging path.

## Next Wait Here authoring dependency

S86's native ownership gate remains open. `Package.psc` exposes owning-quest/template reads; this does not prove a safe scoped wait override. The current client has no Papyrus registration in its entry point and ActionExecutor has no gameplay action handler. A future bounded design must author and review the dedicated CHIM package/quest/alias/script records, their exact identity and masters, the native-to-controller call boundary, and conditional apply/release, external takeover and load cleanup. Pin the actual compiler implementation/dependencies, flags and ordered import files in an isolated build tree before compiling. Installed CK presence does not qualify a reproducible headless ESP-authoring command; no CK/xEdit export/build route is adopted. An ESP filename or successful PEX compilation does not prove records, ownership safety or gameplay behavior. No Wait implementation is selected here.

## Staging direction

Package the real current DLL and explicitly listed canonical Git Data assets into an isolated build-owned `package/Data` tree. Reuse the S92 sorted SHA256/size manifest and raw Git-blob approach; do not use Windows git archive/worktree conversion to define shipped source bytes. Record exact source and actual CMake DLL/toolchain provenance, intentional template identity, and truthful absence of Papyrus/plugin assets. Future optional artifacts require declared authored source and reviewed provenance; missing dependencies must refuse the requested optional component without blocking the plugin-free path.

## Implemented current-assets workflow

`tools/stage_package.py` uses Python 3.10+ standard library, Git, and the existing CMake build. It adds no new native/backend dependency or alternative compiler. Configure the Windows x64 build as in README, with `x64-windows-static-md`, input diagnostics OFF and the pinned dependencies. Use a dedicated build directory outside the repository and all installed game/mod-manager trees. No network fetch or compiler/editor installation is part of the package tool.

From the source checkout, with Python and CMake on PATH:

```text
python tools/stage_package.py build --build-root D:/build/chim4
python tools/stage_package.py stage --build-root D:/build/chim4 --dry-run
python tools/stage_package.py stage --build-root D:/build/chim4
```

Use `--cmake <absolute-cmake-executable>` on `build` if needed. The build command requires a clean source/dependency state, invokes the actual Release `chim` CMake target, rechecks source state, checks an x64 PE DLL, and records `chim-build-receipt.json` in the build root. This includes exact source commit/tree, DLL SHA256/size, compiler identity/version/executable hash, CMake/generator/triplet, immutable dependency pins, vcpkg manifest/status hashes, cache hash, and raw working build-input hash. It is a trusted local build receipt, not a signed supply-chain attestation or proof the plugin loads in Skyrim. Refresh it after any source commit, including documentation-only changes; up-to-date native inputs can be reused by CMake.

Stage writes a new `D:/build/chim4/package/Data/` tree and a completion `manifest.json` only after payload readback. An explicit `--output` must be a package-prefixed directory within the same dedicated build root. Existing outputs always refuse: use a new output name for another run. There is no delete, cleanup, merge, overwrite-existing-stage, archive, install or deploy command. A write failure retains its partial directory without a completion manifest; it is not a completed package. Dry-run computes the same manifest without creating the output.

`packaging/assets.json` lists the intentional 16 current Data assets. The DLL makes 17 payload files. Canonical raw Git blobs define every listed asset, including the deliberate template `Data/SKSE/Plugins/chim.ini`; working/private INIs, unlisted tracked files, untracked files, logs, caches, compiler tools, imports, source files and unrelated runtime data are never swept into Data. A dirty working copy may be staged from its declared committed bytes and matching existing DLL receipt; it cannot be used to build a new receipt. Exact filename case, Windows aliases/alternate streams, traversal, links/reparse points and case-insensitive collisions are checked. The sorted path/SHA256/size manifest identifies the paired DLL and Data source, toolchain and absent optional components. Identical inputs produce identical manifest bytes; this does not promise bit-identical DLL rebuilds across machines/toolchains. The server and external SKSE/PrismaUI runtimes are not included or qualified by this client staging operation.

## Optional authored inputs

Current `scripts: []` and `plugin: null` honestly record absence. Source folders are created only when real content is authored; `.pex` stays generated/ignored. To request future optional payloads, deliberately declare exact source paths in the package spec and supply `--with-scripts` and/or `--with-plugin` plus `--optional-receipt <build-relative-json>`.

The receipt schema is `chim.optional_artifacts/1` with the same `source_commit`. Papyrus requires a `papyrus.compiler` file/hash/version, nonempty `compiler_dependencies`, `flags`, ordered `imports`, and exact `outputs` mapping each declared source/hash to a build-relative PEX file/hash. All tool/import/output files must already exist in the isolated build tree and match hashes; the package tool never executes or redistributes compiler/import files. PSC paths and declared Scriptname must match `papyrus/Source/CHIM_*.psc`; PEX names retain exact case under `Data/Scripts/`. Missing compiler version, compiler file, dependencies, flags or imports refuse clearly.

A future plugin requires authoritative tracked `plugin/CHIM.esp`, matching receipt source/hash, pinned authoring `tool` file/hash/version, hashed `record_review` evidence and explicit `review_scope: authored_records_and_masters`. It is copied as `Data/CHIM.esp` only when requested. All file/hash rows use `file` and `sha256`; versions use dotted numeric values. These checks validate bytes and declared review provenance; they do not parse/authenticate ESP records, prove PEX compilation or establish gameplay/ownership safety. The review must substantiate the tool/output independently. Current negative admission checks do not qualify a positive compiler/plugin pipeline; no such authored asset exists yet.

## Validation and remaining gates

The current Release DLL and plugin-free package were actually built/staged. External probes cover canonical templates against modified/private working files, repeatable manifests, SHA/size readbacks, source preservation, safe path/casing/collision handling, stale/malformed DLL provenance and optional dependency refusal. Evidence and final exact-source receipts live under `D:/build/chim4-campaign/s100`; no product test files were added. Installed tools were inventoried only, not executed/copied. Source package contents, compiler output, editor record review, installation, native visibility/heard/gameplay and release remain separate gates. S86 Wait Here ownership is still unqualified, and no old script/form/save reference was changed.
