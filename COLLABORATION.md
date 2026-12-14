# Working on this fork

This fork is shared by more than one AI assistant working for the same owner.
Read this before starting, and update it in the same commit as your work.

## Rules

- **Pull before you start, push when you finish.** Small commits, each building and passing `ctest`.
- **Claim a task** below before working on it (put your name next to it and push), so two of us
  don't build the same thing. Unclaim it if you stop.
- **Branches:** `main` is the working branch. LibOpenNFS changes go on this repo's `libopennfs`
  branch (the `lib/LibOpenNFS` submodule points there); commit there first, then bump the
  submodule pointer on `main`.
- **Never commit game data.** `resources/NFS_*` and anything extracted from EA discs stay local.
- `upstream` = github.com/AmrikSadhra/OpenNFS and github.com/OpenNFS/LibOpenNFS. Keep changes
  upstreamable where reasonable.

## Goal

All four games in one engine and launcher: Need for Speed III and High Stakes, PC and PS1,
loaded straight from the owner's disc images.

## Done

| Change | Where |
|---|---|
| Analog gamepad (GLFW): stick steering, trigger pedals; Select = reset, Start = pause, L3 = horn/siren input | `src/Input`, `src/Physics/Car.cpp` |
| SDL3 input and brake, handbrake and impact feedback (Windows default, ONFS_SDL_PAD) | Codex, src/Input and RaceSession |
| GLFW menu navigation (D-pad, left stick, A/Cross, B/Circle) | Codex, src/Input/MenuPad.h and src/UI/UIManager.cpp |
| Load discs from `discs/*.bin/.cue/.iso` (ISO 9660, mode 1 and PS1 mode 2) | `src/Loaders/DiscImport.*` |
| Start with only High Stakes installed (font fallbacks) | `resources/ui/fonts/fonts.json` |
| Hor+ widescreen, `--fov`, `--chase-distance` | `src/Camera/BaseCamera.cpp` |
| HUD/mirror use whichever PC dashboard is installed | `src/Renderer/Renderer.cpp` |
| NFS3 PS1 skies incl. cloud tile | LibOpenNFS `NFS3/PS1/TrackSky.h` |
| NFS3 PS1 XBID 20 = additive structure placements (bridge sunbeams) | LibOpenNFS `NFS2/TRK/ExtraObjectBlock.cpp` |
| Shader link log buffer overrun (glibc fortify abort) | `src/Renderer/Shaders/ShaderSet.cpp` |
| PS1 NFS3 tracks on original NFS3 physics (road rows from the PS1 virtual road, solid walls) | `src/Physics/NFS3/NFS3TrackAdapter.h`, `NFS3DriveProbe --ps1` |
| PS1 NFS3 cars on original physics via borrowed PC handling | `src/Loaders/CarLoader.cpp`, `src/Physics/PhysicsCompatibility.h` |
| Installed release selector in modern and classic setup | Codex, MainMenuState and ReleaseChoice |
| Graphics menu, display modes, filtering, MSAA, frame pacing and shadow resolution | Codex, OpenGL renderer and settings |

## Open tasks (claim one)

| Task | Claimed by | Notes |
|---|---|---|
| PS1 car handling: decode PS1 `.qda`; today PS1 cars borrow the PC counterpart's `carp.txt` (`CarLoader::_BorrowNFS3Handling`) | Claude | Goal: PS1 must play without PC NFS3 installed |
| PS1 cars that fail with "GEO vehicle is missing its body" (e.g. zbmw5, zchev, zcbus) | | |
| PS1 sound | GPT | codex/ps1-audio adds NFS III music, engines, countdown, skids and horn. Verify mix and slot assignments on Windows. High Stakes PS1, siren, ambience and impacts pending. |
| Hot Pursuit mode (cops, roadblocks, spikes, busts) | | |
| Racing AI: owner reports opponents are still very basic on PC NFS3 | | Owner feedback 2026-12-14 |
| Pause menu: works, needs polish | | Owner feedback 2026-12-14 |
| PS1 High Stakes track loader (none yet), car loader at ~50% | | |
| PS1 HUD styles | | |
| glTF export of tracks and cars | | |
| PS1 cloud layer renders too faint | | |

## Testing without a GPU

`tools/RaceSceneProbe <2|se|2ps1|3|ps1|4> <track> <car> <road-row> day <out-prefix> camera1`
renders a frame anywhere on a track; run it under `xvfb-run` with `LIBGL_ALWAYS_SOFTWARE=1`.
`tools/AssetTool import-disc image resources/` tests disc import.
