# Changelog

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
