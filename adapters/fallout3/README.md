# InputNext for Fallout 3

Native x86 FOSE plugin connecting `Fallout3.exe` 1.7.0.3 to the shared `fallout_gamebryo` effect policy, worker, and `inputnext_runtime.dll`.

## Supported runtime

- Windows x86 `Fallout3.exe` 1.7.0.3 and FOSE 1.3 beta 2.
- Standalone DLL with the MSVC C++ runtime linked statically (`/MT`).
- Built-in baked `fallout3.audiohaptics` bank (25 profiles from `Fallout - Sound.bsa`, with optional `InputNextFallout3.audiohaptics` override next to the INI).

The build uses the official FOSE 1.3 beta 2 SDK and pins its archive and API headers by SHA-256. [FOSE downloads](https://fose.silverlock.org/)

## Native hooks

All hooks are byte-verified `rel32` call-site patches inside `Fallout3.exe` 1.7.0.3:

- `MainGameLoop` (`0x006EEC86`) — frame sampling, ammo spend confirmation, melee swing, V.A.T.S., gait/landing, reactions, and `StealthDetection` sampling (`TotalDetectionValue` `0x00790D80`, inline `ActorProcessManager` `0x0107C0A0`, `player+0x584/+0x9A4/+0x9A5`).
- `DryFire` (`0x00706CC3`) — empty-weapon trigger pull.
- `Actor::Attack` (`0x0070EA0A`, `0x0071EF76`, `0x0077D35B`) — shot start / thrown release + diagnostic attack probes.
- `Actor::HandleHit` (`0x006F19D4`, `0x0071E0FC`, `0x0071E78B`, `0x007CE948`, `0x007D2917`) — incoming/outgoing hits, blocks (`0x0001`), criticals (`0x0004`), cripples (`0x0080`, verified at `0x007C3198`), and sneak-attack criticals (`0x0400`).
- `Explosion::HandleHit` (`0x007BF510`) — dedicated wrapper following `InitExplosionHitData` that flags explosion hits unconditionally (`force_explosion = true`; no explosion bit exists in `ActorHitData::flags`).
- `Actor::EquipItem` (`0x00618BEB`, `0x00654454`, `0x00687F48`, `0x0068B991`, `0x0068BA3B`) — UI gear equip calls (`ARMO`/`WEAP`/`AMMO`, skipping `ALCH`/`BOOK`/`INGR` consumables so `aid` does not double-fire `equip`) driving `Body.Equip`.
- `ModPCMiscStat` (`0x0055C6D3`, `0x0064C506`, `0x0065CA23`, `0x00643CD4`, `0x00713971`) — quests, locations, locks picked, computers hacked, and aid (`0x00713971` is the shared tail for `Stimpaks`, `Rad-X`, `RadAway`, and `Chems`).
- `LockPickBreak` (`0x0065CEAE`) — bobby pin break sound call.
- `TerminalFailure` (`0x00643DD4`) — terminal lockout formatting call.
- `Repair` (`0x00674239`, `0x006742B0` in `RepairServicesMenu` `0x422`; `0x0067312F` in `RepairMenu` `0x40B`) — vendor and Pip-Boy self-repair calls.
- `OSInputGlobals::Update` (`0x006198AE`, `0x006E2519`, `0x006E2558`, `0x006E444D`, `0x006E49F8`, optional via `[General] AllowKeyboardMouseWithGamepad=true` when `[General] Enabled=true`) — byte-verified `rel32` call-site wrapper that watches DirectInput keyboard/mouse and XInput state and toggles Fallout 3's native `InterfaceManager::SetDisable360Controller` (`0x00621870`) on input transitions while keeping `using_gamepad` (`0x011795C0`) synchronized on the same frame. Because Fallout 3 branches on `0x01075B28` / `0x01075CAC` (`0x00477B00`) across gameplay, movement, menus, Pip-Boy, terminals, lockpicking, and cursor control, switching the native flag keeps WASD, `Tab` open/close, mouse cursor/clicks, console `~`, `Escape`, and gamepad prompts working natively. Controller activity above the deadzone can re-enable a controller disabled in the in-game menu.
- `Player look` (`0x0077BFE8`, with the same input option) — selects the native mouse axes during gyro aiming when the right stick is inside its deadzone. The selector leaves the global input mode unchanged.

With `[LED] Enabled=true` and `[LED] StealthEnabled=true`, the lightbar tracks detection while crouched in gameplay (blue for Hidden, violet shades for Caution/Detected, magenta for Danger). Set `[Logging] Diagnostics=true` in `Data/FOSE/Plugins/InputNextFallout3.ini` to record live-verification probes (`isAiming`, `bhkCharacterController` state, `AnimAction`, `Actor::Attack` / ammo spend, `ActorHitData` flags, and `player detection` transitions).

## Touchpad and gyro aiming

Use a USB DualSense or DualSense Edge with a compatible x86 InputNext runtime. By default, clicking the left half sends View/Back and the right half sends Menu/Start. A click without a contact position sends View/Back.

For gyro aiming, install `inputnext-delivery.exe` next to `inputnext_runtime.dll`, enable `[input.gyro]` in `inputnext.toml` and keep `AllowKeyboardMouseWithGamepad=true`. Use an x86 runtime supporting the Core v1 gyro query. InputNext applies the profile's physical activation control and threshold (L2 at 50% by default), including live profile changes.

While gyro aiming is active, relative movement controls the camera without switching off the gamepad. Fallout 3 combines these deltas with physical mouse movement. After gyro motion, the next input poll can include movement buffered before release. A new key press, mouse click or wheel movement can still switch modes. With an older runtime or an unavailable player look hook, ordinary keyboard/mouse switching remains available.

## Installation and check

1. Install FOSE 1.3 beta 2 for `Fallout3.exe` 1.7.0.3 and the x86 `InputNext` runtime (`inputnext_runtime.dll` and companion files) in the Fallout 3 root directory.
2. Copy `InputNextFallout3.dll`, `InputNextFallout3.ini`, and `InputNextFallout3.reference.ini` to `Fallout 3/Data/FOSE/Plugins/`.
3. Start Fallout 3 through FOSE.
4. Check `Data/FOSE/Plugins/InputNextFallout3.log` for `loaded through FOSE 1.3 beta 2` and hook installation status.

## Build and test

Use an x86 Visual Studio Developer PowerShell with CMake 4.4.4 or newer. Use `INPUTNEXT_FALLOUT3_FOSE_ARCHIVE` to supply a local copy of the pinned archive.

```powershell
cmake --preset msvc-x86-native-tests
cmake --build --preset msvc-x86-native-tests
ctest --preset msvc-x86-native-tests
cmake --build --preset msvc-x86-native-tests --target fallout3_package
```

The packaging target verifies the PE32 image, FOSE exports, static CRT linkage, and ZIP manifest (`Data/FOSE/Plugins/InputNextFallout3.dll`, both INI files, `LICENSE`, and `README.md`) before writing `build/fallout3-msvc-x86-native-tests/package/InputNextFallout3-0.1.0-windows-x86.zip`.
