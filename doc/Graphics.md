# OpenGL graphics settings

Open Settings → Graphics in the modern or classic menu. Changes save with the other user preferences. Restart for window mode, resolution, MSAA and shadow size. HUD and particle filters apply when their textures next load. The frame limit and VSync apply in menus and races.

## Display

Automatic uses the primary monitor's work area in a window or the desktop mode in fullscreen. Explicit fullscreen modes use the highest refresh rate advertised for that size. The windowed path fits the selection inside the work area. If a saved fullscreen resolution disappears, startup uses the desktop mode. Launch with both `--resX 1280 --resY 720` to override saved fullscreen settings for one session.

Check the startup log for the actual framebuffer size, samples and shadow resolution. MSAA targets the main framebuffer. Offscreen mirrors and transparent cutouts may still alias. Frame limits control presentation timing and leave physics settings alone. Driver overrides may affect VSync.

## Image quality

- Smooth uses trilinear track filtering with up to the selected anisotropy, subject to the GPU limit. Pixel and the existing classic graphics override use nearest sampling within mip levels and 1x AF.
- HUD controls the original gauge and font textures. FX covers vehicle particle sprites. These switches do not change car paint, menus, or the original asset resolution.
- Three 32-bit shadow cascades use roughly 12, 48 or 192 MiB at 1024, 2048 or 4096 pixels per side. Higher resolution improves texel density at the same coverage.
- Output remains SDR. No HDR signal or calibration is implemented here.

## Windows smoke test

1. Start windowed, visit Graphics by gamepad, change settings, restart and check the log.
2. Compare Hometown from the same camera at 1080p and 4K. Check road markings at a shallow angle, fence silhouettes, gauge edges and shadow movement.
3. Compare a 4:3 and an ultrawide mode. Verify the car retains its proportions and the wider view exposes more scenery.
4. Try 60, 120, 240 and uncapped with VSync off. Then enable VSync. Check lap times and controller response in each mode.
5. Verify both styles can return from Graphics to Settings and that race results remain navigable.
