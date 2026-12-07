# What works on the S7 Edge (SM-G935F, Exynos 8890)

Status observed on the device, 2026-12-07. iOS 16.7.16 (iPhone X userland)
reaches the home screen. The port runs but is not polished: the home screen
works and shows real content, but it **stutters** and has **graphical glitches
(flicker and artifacts)**.

Confirmed working on the device:

- **Vibration motor** (iOS drives it).
- **Screen brightness** adjustment.
- **Home button.**
- **Touch screen.**
- **Battery percentage reporting and charging status.**
- **Home screen renders real content** (icons, wallpaper, UI), with the
  Mali-T880 GPU drawing through OpenGL ES.

Known problems (not blockers, but the current rough edges):

- **Stutter / low frame rate** on the home screen.
- **Graphical glitches**: flicker and visual artifacts while drawing.
- **Image-layer contents** (CGImage / IOSurface-contents layers) can sample
  black in some synthetic probe draws; the in-process `eagl_ca_test` probe
  reports these alongside the drawing that already reaches the screen.

Not working /modal/sensors/deep-sleep/Metal — see the main notes:

- modem, rear camera, sensors, deep sleep;
- Metal (the Today view / App Library blurs are black; iOS 16 UI stays on
  OpenGL ES through the EAGL shim);
- the wallpaper gallery's thumbnails.

Note: start iOS from TWRP, not by rebooting iOS, or the touch panel gets no
power.
