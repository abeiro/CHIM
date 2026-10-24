# Source ownership and staging packages

## Authoring inventory — 24 October 2026

CHIM_4 currently has C++ in `src/` and maintained Prisma assets plus the intentional `chim.ini` template in `Data/`. It has no authored `.psc`, compiled `.pex`, ESP, compiler wrapper, or package target. No empty ESP or example gameplay script is introduced to manufacture a pipeline demonstration.

Ownership/naming is settled: `chim.dll`, future `CHIM.esp`, and `CHIM_` for new Papyrus scripts. Future sources can use `papyrus/Source/` and `plugin/` when first authored; existing paths are not moved. A reviewed authoritative `plugin/CHIM.esp` can be a source asset, unlike generated `Data/Scripts/*.pex` or build/package output. Existing AIAgent scripts/forms and save references are not renamed, imported, or claimed compatible.

Read-only local inventory found Creation Kit **1.6.1130.0** and PapyrusCompiler/PCompiler **1.0.0.0**. Observed compiler SHA256 is `F441AFA877CE0B315C6B613DB7FE700A7BBC66B71A72FC4D0D8BC94577CEB0CE`; PCompiler.dll is `DFDC5B7C5E1CE25ECB2FDEFF4413DE1C3B623D56AA1356AD16664F9F2748DD1C`. These are observed local bytes, not a qualified stock toolchain or a guarantee of compiler behavior. The installed source directory contains 14,544 PSC files, including mod sources; `Actor.psc`, `ObjectReference.psc`, `Package.psc` and `TESV_Papyrus_Flags.flg` exist. The supplied ScriptCompile.bat points to old developer paths. No xEdit executable was found in the bounded roots checked; this is not a whole-machine absence claim. No editor/compiler, installed batch file, game or mod-manager operation was executed.

The official [Creation Kit listing](https://store.steampowered.com/app/1946180/Skyrim_Special_Edition_Creation_Kit/) links a separate [vendor EULA](https://store.steampowered.com/eula/1946180_eula_0). This work does not establish account entitlement or redistribute any compiler/editor/import bundle. Future authoring must identify the authorized toolchain and reviewed dependency sources; installed mixed imports are not automatically adopted. No downloads, installations or licensing assumptions are needed for the current DLL/Data staging path.

## Next Wait Here authoring dependency

S86's native ownership gate remains open. `Package.psc` exposes owning-quest/template reads; this does not prove a safe scoped wait override. A future bounded design must author and review the dedicated CHIM package/quest/alias/script records, their exact identity and masters, and conditional apply/release, external takeover and load cleanup. Pin the actual compiler implementation/dependencies, flags and ordered import files in an isolated build tree before compiling. An ESP filename or successful PEX compilation does not prove records, ownership safety or gameplay behavior. No Wait implementation is selected here.

## Staging direction

Package the real current DLL and explicitly listed canonical Git Data assets into an isolated build-owned `package/Data` tree. Reuse the S92 sorted SHA256/size manifest and raw Git-blob approach; do not use Windows git archive/worktree conversion to define shipped source bytes. Record exact source and actual CMake DLL/toolchain provenance, intentional template identity, and truthful absence of Papyrus/plugin assets. Future optional artifacts require declared authored source and reviewed provenance; missing dependencies must refuse the requested optional component without blocking the plugin-free path.

Implementation and validation are recorded below when completed. This inventory does not claim a package, compiler qualification, native authoring, installation or deployment.
