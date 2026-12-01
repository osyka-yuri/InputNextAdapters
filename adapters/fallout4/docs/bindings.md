# Fallout 4 native bindings

The native layer supports both **Fallout 4 1.11.240.0** (AE, x64, **F4SE 0.7.9+**, `0.7.x` contract) and **Fallout 4 1.10.163.0** (OG, x64, **F4SE 0.6.22+**, `0.6.x` contract) from a single plugin binary (`F4SEPlugin_Version` for AE and `F4SEPlugin_Query` for OG, rejecting unsupported hosts and Next-Gen `1.10.980`/`1.10.984` before `F4SE::Init`). Startup validates PE64 image headers/section permissions and relied-on machine instructions per capability rather than full-file hashing; incompatible images disable the plugin or affected optional feature.

| Reference identification metadata | 1.11.240.0 (AE) | 1.10.163.0 (OG) |
| --- | --- | --- |
| Reference `Fallout4.exe` SHA-256 | `FDCEF37AC1230AF6D0B0050EB2142B139EF3A867B37B9211FB6EDFCC646072F8` | `5B2A58004F1856E51235132AB304B20C1434017067703E4282E8B0D5BC539623` |
| PE `TimeDateStamp` / `SizeOfImage` | `0x6A727FCC` / `0x0425A000` | `0x5DDC40FA` / `0x06CB9000` |
| Reference PDB (`GUID`, age) | `90F7C238-FC83-4CE6-B480-28951CF1D740`, `1` | `EE416AC2-2E44-4488-8C8F-FCFEFFE820BE`, `1` |
| Supported F4SE contract | `0.7.9+` (`0.7.x`) | `0.6.22+` (`0.6.x`) |
| Synthetic package ABI probe | `0.7.9` (`Query` + `Load` log) | `0.6.22`, `0.6.23` (`Query` + OS guard-paged 8-field `Load` log) |
| Live-game verified host | `1.11.240.0` + F4SE `0.7.9` | `1.10.163.0` + F4SE `0.6.23` (`0.6.22` covered via ABI probe and `F4SE::API::Init` `>= 0.7.1` save-folder guard) |
| Address Library database | `version-1-11-240-0.bin` (`Format::V0`, `652,306` records; pinned `IDDB` selects `Format::V0` for `Loader::F4SE` and exposes records via `Offset2ID::load_v2`) | `version-1-10-163-0.bin` (`Format::V0`, `1,582,975` records; `Offset2ID::load_v2`) |
| Reference Address Library SHA-256 | `65985CC2259384A13CFFB538D74776E422E62B0CD3766485A000620242B72B06` | `D849AE8989C54A2CEEBBC587C2A77F62A44F74D0C42A42E0BED30D65118D3395` |
| CommonLibF4 pin | `Dear-Modding-FO4/commonlibf4` @ `9c1af98bf5df2c27005e52efbff39d9f60d6bb93` (`commonlib-shared` @ `5408d22adf937cc00e0ccd4bdeef66021172884d`) | same universal build |

These executable and Address Library digests are **reference qualification identities**, not whole-file runtime startup barriers: runtime qualification checks F4SE version contracts, PE64 section geometry/protections, instruction/RIP-target invariants, and `REL::Offset2ID` lookups.

## Observation dispatch

The worker publishes at most one immutable request. A wrapper replaces the regular loop-head `CALL` in `Main::Run` (`0xc3151e` -> `0xc336b0` on AE; `0xd36d6e` -> `0xd38b40` on OG). The call passes `RE::Main*` in RCX and has no consumed return value. The wrapper forwards that pointer to the original exactly once, then invokes the enabled observation callback. The pump dispatches pending Windows messages before the callback; it is nonblocking, and the callback runs only when `Main::Run` reaches this loop head. No cadence is guaranteed while the main thread is stalled or loading.

The call precedes Main's conditional idle/sleep branch. Both the `OnIdle` path and the 50 ms sleep path re-enter the loop head. A completed UI pass is not guaranteed: native observation still requires checked static UI state zero and all private-gate and generation fences to pass.

`WaitForThreads` at `0xbd51c0` joins worker state 1. State 2 handles UI messages and menus independently. Observation eligibility therefore uses checked static state and explicit fences. No owner `AddTask` path is used.

Busy UI state defers the request; stale generation, lifecycle, focus, or closed capture cancels it. Events, observations, cache entries, and worker admission carry the same UI generation.

## Bounded UI transition acquisition

Startup requires messaging interface 1 and trampoline interface 1. A pinned 128-byte F4SE branch pool supports hooks at the UI helper, public `ControlMap::RemapButton`, and Main's message-pump call.

The helper preserves incoming CL, full-width entry RAX, and return value. It counts both transition directions, including no-op and trailing false calls, until the original returns. Public remapping is fenced for its complete synchronous call; nested and concurrent calls remain counted.

Before writing branches, the installer validates all original sites, prepares gateways and pointers, and pins the module. It commits once in helper → remap → Main message-pump order, activating observation only after all sites are ready. Each write is verified with its untouched guard tail, pool, and instruction-cache flush.

An intact original or exact owned branch after a failed write/check/flush leaves capture permanently disabled and resources pinned. Unexpected post-attempt control-flow bytes fail fast. There is no rollback, chaining, or retry.

### Capture fences

The scalar reader makes one nonblocking acquisition attempt at each fence, in order:

1. `UI::processMessagesLock`: single count CAS from zero to one, followed by owner publication and a memory barrier.
2. Private transition SRW lock: try-exclusive with zero in-flight count.
3. Menu-stack `BSReadWriteLock` (`0x3DBD368` on AE; `0x65774B0` on OG): single count CAS from zero to one.
4. Input-context `BSReadWriteLock` (`0x339FB98` on AE; `0x5B5BE70` on OG): the same read subset.

In both Fallout 4 1.11.240.0 (`0x1659400`–`0x16596F9`) and 1.10.163.0 (`0x1B10B30`–`0x1B10BF5`), `BSReadWriteLock` places the count word at offset four, using bit 31 (`0x80000000`) for write ownership (`lock_write`/`try_lock_write` CAS `0` to `0x80000001`; `unlock_write` resets `0x80000001` to `0`) and bits 0–27 (`0x0FFFFFFF`) for lock counts (`lock_read`/`try_lock_read` mask with `0x0FFFFFFF` and yield only on bit 31; `unlock_read` decrements). Bits 28–30 are unused, not writer-wait flags.

Fences are released in reverse order. Acquisition contention skips the snapshot without retrying. Read-lock release uses a CAS retry loop over valid counts in `[1..0x0FFFFFFF]` to preserve concurrent reader updates; process-lock release verifies `count == 1` and a nonzero matching owner thread ID before clearing ownership and performing one `1`-to-`0` count CAS. Invalid lock counts or mismatched process-lock ownership close capture without modifying the rejected lock state.

Eligibility requires the manager slot (`0x32a12f0` on AE; `0x5a6bd88` on OG) to match static storage (`0x32a1320` on AE; `0x5a6bdc0` on OG), UI state zero (`+0x68`: `0x32a1388` AE / `0x5a6be28` OG), shutdown zero (`+0x6c`: `0x32a138c` AE / `0x5a6be2c` OG), running one (`+0x6e`: `0x32a138e` AE / `0x5a6be2e` OG), matching nonzero generation, and no transition in flight.

Keyboard-with-gamepad bypass patches the `ja` (`0x77` -> `0x75`) branches bypassing `ControlMap::ignoreKeyboardMouse` (`+0x141`) in both inlined `1.11.240.0` sites (`0x166f670` and `0x1670b33`) or the single uninlined `1.10.163.0` site (`0x1b29b2c`).

Capture copies at most 64 context IDs, 64 menu facts, VATS mode, and the first matching attack mappings from at most 256 entries. Interns and addresses are prepared beforehand. No engine callback, allocation, queue operation, resource/weapon read, classification, or output occurs under the complete tuple. Invalid or stale data produces neutral state.

Owner admission uses entry checks and later generation checks, not a reservation covering all owner work. Transitions may begin between checks; scalar capture remains protected by the complete tuple. Private, deferred, or third-party mapping mutations are outside the public-remap interception scope.

### Native limits

The binding assumes valid mapped engine locks and successful ambient engine event operations. It borrows no native event handles. Narrow asynchronous unwind windows in relocated helper/remap prologues do not have a general frame-reconstruction guarantee.

Relied-on instructions, guards, offsets, and pool layout are defined in `src/native/bindings.cpp`, `src/native/runtime_profile.hpp`, `src/native/runtime_signatures.hpp`, `src/native/dispatch.cpp`, `src/native/ui_capture.cpp`, `src/native/radiation_factory.hpp`, `src/native/radiation_factory.cpp`, `src/native/optional_id_map.hpp`, and `src/native/led_bindings.cpp`.

Startup core validation in `src/native/runtime_signatures.hpp` checks `20` instruction signatures on `1.11.240.0` (`ae_signatures::checks`) and `21` on `1.10.163.0` (`og_signatures::checks`), scoped strictly to non-optional core invariants actually relied on by the adapter: `WeaponFiredEvent` registration and payload sites (`3` AE / `4` OG, required by `owner_pipeline` startup) plus `17` dispatch/UI-capture invariants (`Main::Run` helper guard, `ControlMap` push context lock, `UI` static storage/state/shutdown/running fields and lifecycle, `UI::processMessagesLock` layout/release protocol, `UI::menuStack` read lock, and `BSReadWriteLock` bit layout). Redundant duplicate lock call sites and unrelated `UI::ProcessMessages`/`WaitForSingleObject` interior code checks were audited and excluded to minimize conflicts with third-party hooks, while optional subsystems (`keyboard_bypass`, `animation_subscription`, stealth detection, and radiation source bindings) verify their own signatures and page permissions independently.

## Actual shots

The adapter uses the existing weapon-fired source:

| RVA | Function |
| --- | --- |
| `0x476000` / `0x476020` | Register / unregister weapon-fired sink |
| `0x4799b0` | Weapon fire |
| `0x481880` | Weapon-fired notify |
| `0xe5d350` | VATS weapon-fired callback |

Fire notifies once after its projectile loop, separately from later impacts. The event prefix has weapon instance at offset `0`, shooter at `8`, and projectile collection at `0x10`; the collection has data at `8` and count at `0x18`.

A positive count alone does not establish a launch. Admission requires a nonnull projectile pointer within the first 64 entries. The adapter emits one cue and neither retains nor dereferences projectile pointers.

Notify is synchronous with live borrowed payloads; callback threading is not established. The callback copies bounded player attribution and identity only. Ammo changes, held input, AP expenditure, and firing animation state are not substitutes for an actual shot.

### Magazine state

`Actor::UseAmmo` calls `Actor::OnMagazineEmpty` (RVA `0xcd2700`) on the engine's zero-round
path. The adapter observes `EquippedWeaponData::ammoCount`, the field read by
`Actor::GetCurrentAmmoCount`, during the existing locked equipment observation. It requires a
firearm with an ammo form, a nonzero capacity, and `equipped.data->GetObjectType() == 0x6241C761`
(`BSCRC32("EquippedWeaponData")`). Missing or mismatched item data leaves the magazine state
unknown.

A confirmed shot and a fresh loaded-to-empty transition for the same weapon can arrive on
different worker ticks. The ordinary fire path notifies at `0x47a22d` before calling
`UseAmmo` at `0x47a491`. The tracker allows a shot up to 40 ms before the last loaded sample
when the observed round count stayed the same, and up to 40 ms after the first empty sample.
A new positive count sets a fresh lower bound. Each transition consumes the latest eligible shot
and retains its original timestamp. Mode, equipment, and session resets clear pending evidence.

## Hits and weapon families

Extended hit flags are read only with `usesHitData`; prediction flags are rejected. Only `kExplosion` (`0x100000`) selects explosive damage. `kExplodeLimb` (`0x80`), dismemberment, and crippling select limb damage.

The projectile contact path at RVA `0xe501da` passes the material's name to the
nonextended `TESHitEvent` sender at `0x52cf80`. The sender at `0x52d0b0`
copies extended damage data and clears the outer target, cause, and material.
The adapter attributes those hits using the embedded actor handles and the
admitted player's cached handle. For nonextended player projectile contacts,
it classifies exact `MATT` names from `Fallout4.esm`. The numeric
`HitData::material` remains uninterpreted.

On the inspected projectile path, an actor contact without a projectile spell bypasses
the material sender. The two event layouts expose no shared per-impact identifier, so the
adapter does not merge notifications by frame, actor pair, or projectile form.

The equipped instance's keyword form replaces base keywords when present, including an empty instance form. Combining sets would restore keywords removed by modifications. Base keywords are fallback only when instance data is absent.

## Health and AP

Normalized ratios use current Actor Values divided by `current - GetModifier(kDamage, info)`, with modifier `kDamage = 2`. Nonfinite values and nonpositive denominators are unavailable; valid ratios are clamped to 0–1.

The health HUD also processes active effects and overlays. The adapter's Actor Value ratio is not a complete model of every displayed health-bar frame.

## LED health, stealth, and radiation

`native/led_bindings.*` owns optional LED address resolution and source access, using `native/optional_id_map.hpp` for generic inverse ID lookup and `native/radiation_factory.*` for `CurrentRadiationSourceCount` factory validation. It uses `bindings.*` only for validated executable metadata (base, size, and sections); weapon events and mandatory host checks remain there. `radiation_source.*` owns the event sink and lifecycle cache, while `observation.cpp` copies source values into the shared policy input.

`checked_image_base()` validates the loader-mapped PE32+ image, including the DOS and NT headers, x64 machine type, header bounds, section alignment, and non-overlapping non-empty section ranges within `SizeOfImage` (using `VirtualSize` with `SizeOfRawData` fallback and skipping zero-sized sections). The DOS, NT, and optional headers plus the section table must fit within the initial 4 KiB probe.

Required native bindings must reside in non-discardable PE sections matching their kind (readable executable for code; readable non-executable for data, plus writable for writable data), pass live `VirtualQuery` page-access checks (`readable_executable`, `readable`, or `readable_writable`, intentionally allowing OS execute bits on data pages) before reading target instruction, pointer, or RTTI bytes, and satisfy the verified runtime's instruction signatures where applicable.

The LED health sample copies the absolute current health and gameplay maximum on the admitted main observation path. Health is read once; both haptics and enabled LED health use that same sample. Its maximum uses the existing Actor Value relation `current - GetModifier(kDamage, info)` and does not change haptic normalization. A maximum change is a new color basis, not evidence of damage or healing. Native LED reads follow the immutable startup settings; disabled stealth skips detection queries.

Combat comes from the actor's `IsInCombat` virtual helper. Sneaking and detection use optional Address Library bindings for `Actor::IsSneaking`, `ProcessLists::Singleton`, and `ProcessLists::RequestHighestDetectionLevelAgainstActor`. Detection remains the returned signed 16-bit raw score. Under pinned `commonlib-shared`, `REL::IDDB` selects `Format::V0` for `Loader::F4SE` by `version-*.bin` filename (and initial `IDDB` construction terminates via `REX::FAIL` if the database file is missing, unreadable, or blacklisted). Startup resolves all seven optional LED/radiation IDs in one temporary `REL::Offset2ID::load_v2()` inverse pass rather than calling fatal `IDDB::offset()` on individual IDs, enforcing compatible PE section permissions and mandatory `PeMemoryAccess` OS page-protection checks (`PeAddressKind::code` for functions, `PeAddressKind::data` for singleton pointers, `PeAddressKind::writable_data` for `radiation_source_slot`) before marking any optional ID available or publishing verified pointers; additionally, `Actor::IsSneaking` (`+0x0F`, `+0x1B`) and `ProcessLists::RequestHighestDetectionLevelAgainstActor` (`+0x1E`/`+0x33`/`+0x47` OG, `+0x23`/`+0x26`/`+0x48` AE) undergo entry-relative post-prologue semantic body checks (leaving function prologues open for third-party detour hooks up to 14/30 bytes while rejecting shifted or wrong Address Library RVAs). Once `IDDB` is loaded, missing IDs, section mismatches, inaccessible pages, or semantic body mismatches cleanly disable only the affected optional LED source without failing startup or guessing relocations.

Radiation uses the engine-owned `CurrentRadiationSourceCount` event source. Sink registration runs on the admitted main-thread path.

The native bindings are verified against both supported executables:

| Binding | 1.11.240.0 ID / RVA | 1.10.163.0 ID / RVA |
|---|---:|---:|
| Radiation source slot | 4803487 (`0x3279570`) | 696410 (`0x5a66008`) |
| `BSTGlobalEvent::Singleton` | 4796078 (`0x30E6EC0`) | 1424022 (`0x58cec18`) |
| Radiation source factory | 2248914 (`0x1055230`) | 1059021 (`0xaac850`) |
| `KillSDMEvent::RegisterSink` | 2188842 (`0x233940`) | 769277 (`0x2f4c0`) |

If the source slot is null, registration requires a non-null global event singleton and a validated factory. On `1.11.240.0`, the factory occupies `0xC7` bytes and accepts `BSTGlobalEvent::KillSDMEventSource* const*`; on `1.10.163.0`, it occupies `0x29` bytes and accepts `BSTGlobalEvent::KillSDMEventSource*` directly, invoking its `0xAA`-byte constructor (`0xAAD3F0`). Before dereferencing any address, validation enforces PE section constraints (non-executable data sections for RTTI `.rdata` and writable non-executable `.data` for storage/slots) together with `PeMemoryAccess` `VirtualQuery` OS page checks (`readable_executable` for code, `readable` for RTTI `.rdata`, and `readable_writable` for `.data`, without rejecting OS execute bits on data pages). It verifies the factory (and OG constructor) ABI and RIP-relative operands against `source_slot_rva` and disjoint writable `storage_rva`, validates `.?AV?$EventSource@UCurrentRadiationSourceCount@@@BSTGlobalEvent@@` MSVC RTTI (`CompleteObjectLocator` -> `TypeDescriptor`) on the final vtable written to static storage, and confirms that the factory/constructor `CALL` targets the exact Address Library `KillSDMEvent::RegisterSink` RVA (`2188842` AE / `769277` OG) with `>= 5` readable executable bytes rather than hardcoding internal RVAs or matching nested spinlock instructions so third-party detour hooks remain compatible. Note the intentional compatibility boundary on `EventSource` vtables: checked vtable slots in `.rdata` must still point inside executable sections of `Fallout4.exe` (external mod DLL vtable replacements are intentionally rejected rather than trusting arbitrary external code pointers), disabling only lazy creation while keeping a valid pre-initialized `radiation_source_slot` active. Failed factory or `RegisterSink` validation likewise disables only lazy creation.

The factory checks and writes the pointer to engine-owned static storage (`0x3279580` AE / `0x5a66080` OG) into the source slot without synchronization before finishing array initialization and registering `KillSDMEvent` teardown. Creation must therefore remain on the main thread. The engine manages teardown through `KillSDMEvent`, invoking the non-deleting virtual destructor (`edx = 0`) and clearing the source slot.

The callback runs under the engine source lock. It captures the lifecycle generation, copies only the optional `uint32_t` count, and publishes the count with a single lock-free CAS (withdrawing cached knowledge when absent and dropping racing or stale events without retrying). It performs no engine reads, logging, waiting, or output operations.

The adapter's sink and scalar cache remain valid for the module lifetime; the engine owns the event source until subsystem shutdown.

The library exposes this change-event source but no supported request source for the current value; registration does not replay existing state. Therefore radiation remains unknown after startup/load until a real count event is received. Load/new-game/inert transitions invalidate the generation; the first admitted gameplay observation enables the new generation. Focus, UI, audio, or controller rebinding does not erase the cached game-lifecycle count. Generation exhaustion disables this optional source without wrapping.

Radiation reflects only whether a known current source count is positive. The event does not provide an ambient intensity or current RAD/s value, and stored rads are not substituted.

## Animation contacts

Only `FootLeft` and `FootRight` are accepted from the current player's selected active graph. Foot contacts carry the fresh power-armor and sprint state; they are accepted both in and outside power armor. The policy selects the corresponding [step profile](effects.md#reload-and-power-armor).

Landings instead copy `currentProcess->middleHigh->charController->context.m_currentState`, player position and player/cell form IDs during the existing observation callback. Only on-ground, jumping and in-air physics states are admitted, and swimming is excluded. No controller or cell pointer is retained. `PowerArmorHardLanding` does not emit an animation cue, preventing duplication with the measured landing.

Graph selection uses the manager's update lock, array at `0x40`, and active index at `0xd8`. The source is at graph offset `0x68`; intrusive references use offset `0x08`. Startup checks the corresponding layout and lifetime instructions.

The adapter acquires a graph reference under the manager lock, then registers outside it. It closes callback admission before unregistering and releases the reference only after successful unregister. Failure retains one inactive graph for retry. Callbacks copy known tags without the manager lock; `holderID` is not used for attribution.

See [effect policy](effects.md) for permitted cues and unsupported signals.

## Verified ABI surface (AE `1.11.240.0` and OG `1.10.163.0`)

Beyond instruction addresses, multi-runtime ABI parity between `1.11.240.0` and `1.10.163.0` was audited directly across both binaries against pinned `CommonLibF4`:

- **Runtime-conditional `GetRuntimeData()` scope:** In pinned `CommonLibF4` `RE/*.h`, `GetRuntimeData()` is required only for `UI` (booleans following `uiTimer` at `0x208`; `UI::menuStack` at `0x190` and `UI::processMessagesLock` at `0x1D8` precede it identically), `BSTimer`, `TESDataHandler`, and shader headers.
- **`PlayerCharacter` subobjects and virtual slots:** Primary vtable at `0x0` (`IsDead` `[0xC0]`, `IsInCombat` `[0xFE]`), `IAnimationGraphManagerHolder` at `+0x48` (`GetAnimationGraphManagerImpl` `[0x04]`), `ActorValueOwner` at `+0x58` (`GetActorValue` `[0x01]`, `GetModifier` `[0x07]`), `ActorState` / `IMovementState` at `+0x128` (`DoGetSprinting` `[0x1F]` reading `[rcx + 8] >> 8 & 1`), `BSTEventSink<TESHitEvent>` at `+0x4B0` (`usesHitData` `+0x100`, `HitData::flags` `+0xC4`), and `PlayerCharacter::GetPlayerHandle` (`0x32DD36C` AE / `0x5AA4390` OG). `ActorValueInfo` internal field offsets differ (`+0x1AC` AE vs `+0x16C` OG), which the adapter never dereferences directly; it passes only `ActorValueInfo*` form pointers to `ActorValueOwner`.
- **Equipment, physics, animation, and event payloads:** `EquippedWeaponData::GetObjectType` (`[0x04]` -> `0x6241C761`) and `ammoCount` (`+0x18`), `BShkbAnimationGraph` scalar deleting destructor (`[0x00]`), `AIProcess::middleHigh` (`+0x08`) -> `MiddleHighProcessData::charController` (`+0x3E0`) -> `hknpCharacterContext::m_currentState` (`+0x2A0` + `+0x20`), `WeaponFiredEvent` prefix (`+0` weapon, `+8` shooter, `+0x10` projectile array), `ControlMap::RemapButton` (`rcx, rdx, r8d, r9d`), `Actor::IsSneaking` (`0x666050` AE / `0x243E0` OG), `PowerArmor::ActorInPowerArmor` (`0x9893F0` AE / `0x9CC980` OG), `ProcessLists::RequestHighestDetectionLevelAgainstActor` (`0xDB66B0` AE / `0xF0F190` OG), `TESHitEvent::GetEventSource` (`0x533FA0` AE / `0x444670` OG), and `F4SE::API::Init` guarding `GetSaveFolderName()` behind `f4seVersion >= 0.7.1` (defaulting `"Fallout4"` on `0.6.x`).
