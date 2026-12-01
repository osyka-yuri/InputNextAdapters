# Changelog

## [0.4.0]

- Support Fallout 4 1.10.163.0 (OG) with F4SE 0.6.22+ (`version-1-10-163-0.bin`) alongside 1.11.240.0 (AE) with F4SE 0.7.9+ (`version-1-11-240-0.bin`) in one plugin exporting both `F4SEPlugin_Query` and `F4SEPlugin_Version`.
- Parameterize native hooks, UI capture, animation events, weapon bindings, instruction signatures, and keyboard-bypass patch sites per runtime using Dear-Modding-FO4 `CommonLibF4`.
- Resolve optional Address Library LED and radiation bindings cleanly when individual targets are unavailable, enforce OS page-protection checks at runtime, and allow writable executable PE code sections during code-range validation and keyboard-bypass planning.

## [0.3.0]

- Allow keyboard and gamepad input together by default while the adapter is enabled. Set `AllowKeyboardWithGamepad=false` to restore the game's input switching.
- Fix radiation event source handling and equipped-weapon detection for magazine feedback.
- Validate native addresses and input patch sites before use. Preserve concurrent readers when releasing the capture lock.

## [0.2.0]

- Add distinct synthesized HD haptics and classic rumble for projectile impacts on metal, stone, wood, and glass.
- Add a grip cue for the last round. An empty magazine releases sustained fire-trigger resistance, while aiming resistance remains available.
- Fix player attribution for extended hit events so outgoing hits and incoming damage trigger the appropriate feedback.

## [0.1.2]

- Remove unnecessary executable checks to improve compatibility with modified Fallout 4 installations.

## [0.1.1]

- Improve compatibility with modified Fallout 4 1.11.240.0 executables by replacing strict PE timestamp and image size checks with instruction signature and address bounds validation.
- Centralize executable validation and static address bounds checking across native bindings, animation events, dispatch hooks, and UI capture.
- Improve diagnostic logging for executable compatibility failures and F4SE trampoline allocation errors.

## [0.1.0]

- Native integration for Fallout 4 1.11.240 with F4SE 0.7.9.
- Adaptive triggers and body feedback for weapon actions, hits, and VATS.
- Native gameplay observation, UI capture, and configurable USB effects.
