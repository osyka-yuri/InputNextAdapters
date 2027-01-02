# InputNext for Fallout 3

Adds HD haptics, adaptive triggers and light bar feedback to Fallout 3 on Windows. Connect a DualSense or DualSense Edge over USB for these features. The plugin falls back to classic rumble when HD haptics are unavailable.

## Supported runtime

- `Fallout3.exe` 1.7.0.3 and [FOSE 1.3 beta 2](https://fose.silverlock.org/).
- [InputNext 1.7.0 for Windows x86](https://github.com/osyka-yuri/InputNext/releases/tag/v1.7.0). Use the x86 archive even on 64-bit Windows.

## Installation and check

1. Close the game and install FOSE. Back up any existing files you plan to replace.
2. From `bin/` in `InputNext-1.7.0-windows-x86.zip`, copy `xinput1_3.dll`, `xinput1_4.dll`, `xinput9_1_0.dll`, `inputnext_runtime.dll`, `GameInputRedist.dll`, `GameInputRawInputProxy.exe` and `inputnext-delivery.exe` beside `Fallout3.exe`.
3. Extract `InputNextFallout3-0.1.0-windows-x86.zip` into the game directory. Check that `Data/FOSE/Plugins/` contains `InputNextFallout3.dll`, `InputNextFallout3.ini` and `InputNextFallout3.reference.ini`.
4. Start Fallout 3 through FOSE. Check `Data/FOSE/Plugins/InputNextFallout3.log` for `loaded through FOSE 1.3 beta 2` and the hook installation status.

Edit `InputNextFallout3.ini` while the game is closed. Set `ControllerSlot` to the controller you use. Adjust `BodyScale` and `TriggerScale` independently in `[Effects]`. The reference INI lists the individual profiles.

## Touchpad and gyro aiming

By default, click the left half of the touchpad to wait (Back) or the right half to pause (Start). A click without a detectable finger position sends Back. If Steam Input replaces the physical controller, disable Steam Input for this game.

Gyro aiming is off by default. Keep `AllowKeyboardMouseWithGamepad=true` in the adapter's `[General]` section and make sure `inputnext-delivery.exe` is next to `inputnext_runtime.dll`. To aim while holding L2 at least halfway, add or update this section in `inputnext.toml` beside `Fallout3.exe`. Keep your other settings and restart the game.

```toml
[input.gyro]
enabled = true
activation = "left_trigger"
threshold = 0.5
```

Load a save and move with the left stick. Hold L2 and tilt the controller to turn the camera. Moving the right stick outside its deadzone takes priority. Release L2 while walking to check that movement continues. A new key press, mouse click or wheel movement can still switch input modes.

Set `AllowKeyboardMouseWithGamepad=false` to restore the game's original input behavior. This also disables the adapter's gyro camera support.

## Controller feedback

The plugin includes 25 haptic profiles based on sounds from `Fallout - Sound.bsa`. Place a custom `InputNextFallout3.audiohaptics` bank beside the INI to override matching profiles.

With `[LED] Enabled=true` and `[LED] StealthEnabled=true`, the lightbar tracks detection while crouched in gameplay (blue for Hidden, violet shades for Caution/Detected, magenta for Danger). Set `[Logging] Diagnostics=true` in `Data/FOSE/Plugins/InputNextFallout3.ini` to record live-verification probes (`isAiming`, `bhkCharacterController` state, `AnimAction`, `Actor::Attack` / ammo spend, `ActorHitData` flags, and `player detection` transitions).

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

## Build and test

The standalone DLL links the MSVC runtime statically. The build verifies the FOSE SDK archive and API headers by SHA-256.

Use an x86 Visual Studio Developer PowerShell with CMake 4.4.4 or newer. Use `INPUTNEXT_FALLOUT3_FOSE_ARCHIVE` to supply a local copy of the pinned archive.

```powershell
cmake --preset msvc-x86-native-tests
cmake --build --preset msvc-x86-native-tests
ctest --preset msvc-x86-native-tests
cmake --build --preset msvc-x86-native-tests --target fallout3_package
```

The packaging target verifies the PE32 image, FOSE exports, static CRT linkage, and ZIP manifest (`Data/FOSE/Plugins/InputNextFallout3.dll`, both INI files, `LICENSE`, and `README.md`) before writing `build/fallout3-msvc-x86-native-tests/package/InputNextFallout3-0.1.0-windows-x86.zip`.
