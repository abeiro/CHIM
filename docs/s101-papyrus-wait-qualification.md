# S101: isolated Papyrus qualification and Wait Here gate

The installed compiler successfully compiled two external scratch scripts in a new same-computer sandbox. This qualifies the observed compiler/import combination for those probes only. Wait Here remains disabled: no gameplay script, ESP, native bridge or installed asset was created.

## Actual compiler evidence

Evidence: `D:/build/chim4-campaign/s101/r2/compiler-receipt.json`, raw stdout/stderr and external probe source alongside it. Sandbox: `D:/build/chim4-papyrus-s101-r2`. The first sandbox and its failed receipt are preserved. Its precise failure was `Assembly failed - could not find the assembler`; adding the existing installed assembler to a new sandbox fixed both probes. No runtime installation or compiler substitution was necessary.

The applicable [installed Creation Kit EULA](https://store.steampowered.com/eula/1946180_eula_0) was read before staging. This task used the human-authorized existing installation for local mod development on the same computer. No new agreement was accepted, entitlement independently attested, vendor files redistributed, or editor/installer launched. Do not treat this local receipt as redistribution permission or copy the bundle to another computer under this procedure.

Observed runtime: installed .NET 2.0.50727 SP2 and 3.5 SP1 registry entries; x86/x64 CLR v2 files present. Compiler and PCompiler report 1.0.0.0. Seven exact files were copied from the installed Papyrus Compiler directory:

| File | SHA256 |
| --- | --- |
| PapyrusCompiler.exe | f441afa877ce0b315c6b613db7fe700a7bbc66b71a72fc4d0d8bc94577ceb0ce |
| PCompiler.dll | dfdc5b7c5e1ce25ecb2fdeff4413de1c3b623d56aa1356ad16664f9f2748dd1c |
| antlr.runtime.dll | 3bee4bf609a23d1e8a865d1dcb99d9b3c854dd02ee58352425355fd55c118edb |
| Antlr3.Runtime.dll | ffebf362bfcbab0c00c211d57b3b5ebff92a1baee58acb66925e7b156ee4411b |
| Antlr3.Utility.dll | f67403682472ce9052f657e1cbf219b22217df4ab2d31ef9bb45571e8a5bb0d7 |
| StringTemplate.dll | 89916e1052eb4ab45d6533822433e854c82e30f3f4eaa0d4402f0492bdd72c19 |
| PapyrusAssembler.exe | 936a3ff039e5632056d28631ef712ecc9ebfa9f236c51af86c34a82582280050 |

Imports/flags came byte-for-byte from the separate installed `Data/Scripts.zip`, SHA256 `e62e7b91bd39a7a7388c201da187371133837ba90b762cc2a3c02358eb882b48`. This is observed installed-archive provenance, not a Steam depot authenticity attestation. No mixed loose mod imports were copied. The archive contains 14,300 PSC entries; a conservative identifier closure seeded by ReferenceAlias/Actor/Quest/Package selected 41 files, each recorded by archive entry/hash/size in the receipt. This is a bounded sufficient closure for the probes, not a proven mathematically minimal set or a general compiler SDK.

Import precedence is `scratch;imports/vanilla`, with the archive's `TESV_Papyrus_Flags.flg` supplied explicitly. Commands used absolute sandbox paths, sandbox cwd/TEMP/TMP, stdin closed, no console window and a 20-second per-process timeout. Help and both compile operations exited zero without timeout. Existing installed tool/archive hashes matched afterward.

| External probe | What was checked | PEX bytes / SHA256 |
| --- | --- | --- |
| S101_CompilerSmoke | Hidden script/global integer return | 645 / ab46966e38597a4432df2e3993eb4f0baac132cd71d16f26cbc720d5b3154230 |
| S101_AliasSmoke | ReferenceAlias inheritance and ForceRefTo/GetReference/Clear signatures | 682 / a394305782ece622c5493e0a180d6c7f9618b2c1b8a4bd3f87e17d83f5ad14ff |

Neither script was loaded into a game VM. These PSC/PEX files, compiler binaries and imports stay outside Git and packages. No production compile/admission path is qualified by these scratch results. S100 optional receipts still require actual authored sources and verified outputs.

## One selected design direction, conditional on the remaining gate

Use one dedicated CHIM quest with one optional reference alias and one CHIM-owned ordinary package. The alias contributes the package to its current reference; no global package-override library or actor-base edits. A new `CHIM_WaitController` attached to that quest would be the sole writer. This is a proposed new class, not an existing engine API. First slice supports one target, an explicit Apply and Release, no blind toggle. Shortcut stays unbound and unavailable until qualification; Halt remains a distinct CHIM-action cancellation concept.

Proposed authored identity: `CHIM_WaitQuest`, optional `WaitTarget` alias, `CHIM_WaitPackage`. No form IDs are assigned in this investigation. Do not invent a template ID. The package must be authored as a normal noncombat wait behavior around its start location, with no player target, combat override, AI disable, persistent actor flag, inventory/faction/spell/name changes or other alias side effects. Exact procedure/template inputs and quest priority must be recorded from editor review before implementation is selected. The CK [HoldPosition template](https://ck.uesp.net/wiki/HoldPosition_%28Package_Template%29) is a combat movement mechanism and does not satisfy ordinary noncombat waiting.

Source-backed building blocks:

- Pinned archive `ReferenceAlias.psc` declares native `ForceRefTo(ObjectReference)`, `GetReference()` and `Clear()`. Its Clear comment requires an optional alias. `ForceRefIfEmpty` is a read/check/fill wrapper, not atomic compare-and-swap.
- The CK [custom courier example](https://ck.uesp.net/wiki/Creating_Custom_Couriers) attaches ordered packages to a quest alias. Its player-target behavior is not adopted here.
- Pinned archive `Package.psc` exposes GetOwningQuest/GetTemplate, not arbitrary safe package-stack mutation. No nonexistent package ownership-token function is required or proposed.
- CommonLibSSE-NG `b93280e832f263dbef44e44cbe2936622a02f91a`, `include/RE/I/IVirtualMachine.h`, exposes FindBoundObject, DispatchMethodCall overloads, GetObjectHandlePolicy and callback arguments. Its BGSRefAlias GetReference wrapper resolves by owning quest/alias ID. The inspected wrapper does not supply a direct ForceRefTo/Clear implementation.

Scoped-release reasoning: clearing the uniquely CHIM-owned alias should remove CHIM's alias contribution while leaving an external package/quest untouched. This follows the alias-based design; it is not proof of synchronous engine completion. An external current package need not equal CHIM's package to release CHIM's own alias. Never restore an old current package or use ClearPackageOverride, ResetAI, EndInterruptPackage, combat toggles or actor-base writes.

## Required ownership sequence

1. Native admission freezes current load/world/session, exact target handle and a fresh opaque lease. Actor eligibility must be checked on the game thread; reject invalid/unloaded/player/combat targets and unavailable controller/records. Crosshair acquisition and actual actor attention are still game acceptance checks.
2. A single serialized controller lane owns slot generation and lease. Idle requires observed empty alias and no outstanding mutation. A Papyrus Int is 32-bit; do not truncate a native 64-bit epoch. Proposed typed calls carry an opaque epoch/lease string and bounded slot generation.
3. Apply validates the current lease immediately before mutation, fills only the CHIM alias, then waits for exact-reference readback. Dispatch accepted, method returned and alias filled are separate observations. Never report physical waiting from dispatch success.
4. Release invalidates admission first, then clears only that alias if its reference still matches the owned target. Read back empty before acknowledging release or reusing the slot. Timeout means unavailable/quarantined, not success. Unexpected alias reassignment quarantines the slot; do not clear a foreign reference merely because a stale lease requested it.
5. If a higher-priority external behavior supersedes Wait, stop reasserting and release CHIM's own contribution. Current-package observation is diagnostic, not an ownership token. No attempt to undo the external behavior.
6. Load/new game/unload/disconnect invalidates leases and cancels queued work. Resolve quest/alias in the new world, reconcile only CHIM resources and require empty readback plus drained prior mutation before reuse. Cleanup may block this feature while uncertain; it must not impose a global manual Resume requirement or automatically reapply a saved Wait. Reconnect cannot reuse old callbacks/targets.

The conditional bridge would use supported VM dispatch to the bound controller and a typed acknowledgement/callback checked against the same world/lease/generation. Any new Papyrus-native acknowledgement functions must be explicitly registered and reviewed; none exist in current CHIM_4. Do not hold native locks while invoking the VM or assume a returned dispatch bool proves method execution. This batch does not implement that bridge.

## Exact remaining blocker and authoring route

**Not yet qualified: asynchronous alias release and old-stack fencing through load/reuse, plus the actual noncombat package records.** The compiled native declarations do not establish when queued fill/clear completes, whether a suspended old Papyrus stack can mutate a reused slot, or the final package behavior. A generation check outside a queued engine operation alone is insufficient. The serialized lane must demonstrate drain/reconciliation across those boundaries before an enabled bridge is acceptable. This is a concrete engine-lifecycle qualification gap, not a missing vendor compiler or demand for an engine token API.

Legitimate authoring candidate is the existing Creation Kit 1.6.1130.0, SHA256 `ec1131b80d8660c9fa8b2b299977e85bb1d03f4586148343691e0d2f0f6ec3b3`. Future work must establish a task-owned authoring profile/output with legally available masters, then manually author the dedicated records and inspect their properties, alias flags/package links, VMAD controller/property bindings, conditions, masters, overrides and unrelated edits. Track the intentionally authored authoritative `plugin/CHIM.esp` only after review, plus real `papyrus/Source/CHIM_*.psc`; compile generated PEX outside source and use S100's declared artifact receipts. No editor was launched and no isolated CK authoring profile was qualified here. Installed-master writes, guessed binary ESP construction and assuming headless CK support are excluded. No xEdit executable was found in the earlier bounded inventory; source format documentation does not qualify an executable review route.

Before gameplay implementation: produce the actual editor record-review receipt and a bounded engine test plan for fill/release/takeover, repeated same-target lease, deferred clear, unload, save/load, old callback/VM stack and reconnect. Actual runtime checks require separately selected game access. Do not call fixture/model success engine ownership proof. S101 supplies the compiler receipt and this exact remaining gate, not a claim that Wait is ready to implement or deploy.

## Scope and review

Documentation only in CHIM_4. CMake/src/Data/package rules and server remain unchanged. No new test files, provider/device/laptop/game activity, deployment, version, PR or release. Standards review checked precise API naming, ownership/thread/error boundaries and fact-versus-inference labels; historical formatting gaps are unchanged. Validation is actual bounded compiler probes, output/hash readback, installed-source preservation, scoped Git diff/whitespace and publication checks. Native build/browser/backend tests are unnecessary for this documentation-only change.
