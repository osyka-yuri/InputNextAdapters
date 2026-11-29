# Changelog

## [0.2.0]

- Allow keyboard and gamepad input together by default when both input sites match. Set `AllowKeyboardWithGamepad=false` to restore the game's input switching.
- Check exact signatures for Steam 1.7.104.0. On other listed runtimes, the adapter scans for a unique pair at startup. Validation on those executables is pending.
- Update CommonLibSSE-NG to 16.13.0.

## [0.1.0]

- Native integration for Skyrim Special Edition and Anniversary Edition through SKSE.
- Adaptive triggers and body feedback with configurable USB audio haptics and classic rumble fallback.
- Gameplay, menu, and focus handling through native SKSE bindings.
