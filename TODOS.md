# TODOS

State as of 2026-11-16. M0–M4 are done and M5 (ship v1.0) is mostly done; see [docs/PLAN.md](docs/PLAN.md) §7. Packaging, the release workflow, file associations, the open-file cache and the user guide are on `main`. The Windows packages passed a hands-on test on real hardware (2026-11-16). v1.0.0 ships for Windows and Linux only; the release workflow builds the macOS DMGs but does not publish them until the hands-on macOS check below passes.

Update 2026-11-26: v1.1 (M6), v1.2 (M7), v1.3 (M8, markup), v1.4 (M9, exploded view and crash reports) v1.5 (M10, part colors) v1.6 (M11, measuring with section views), v1.7 (M12, several files in tabs), v1.8 (M13, side-by-side views) and v2.0 (M14, the assembly editor) shipped (the v1.2 milestone was drafted as "v2"; it shipped as 1.2 because it only adds to the viewer). See [docs/PLAN.md](docs/PLAN.md) §7a. Every open item under Release and Viewport is blocked on hardware or a cost decision. Each item gets a design in `docs/designs/` before work starts.

## Release

### Manual test of the packages on a real Mac

**What:** Install both macOS DMGs (arm64, x64) on a real Mac. Open the NIST PMI models, measure, use a section view and saved views, and export an image. Then publish the DMGs in the next release: add the `package-macos-*` download back to the `release` job in `.github/workflows/release.yml`, and drop the "not published yet" notes from `docs/user-guide.md` and `README.md`.

**Why:** CI renders with Mesa llvmpipe on Linux only. The viewport, PMI and measurement have never been run by hand on macOS.

**Context:** GitHub retired the `macos-14` runner image on 2026-11-02, so from then until 2026-11-17 every macOS job in CI and Release was cancelled before it started ("The configuration 'macos-14-arm64-us-default' is not supported"). Both workflows now use `macos-15`; the deployment target stays macOS 12 (set in `cmake/triplets/*-osx-sc.cmake`). Windows is done: the maintainer tested the Windows packages on a real machine with a real GPU on 2026-11-16, and they worked well. That closes the Windows and real-GPU parts of the open hands-on items in M2 (measurement) and M3 (PMI); only macOS remains. The release workflow runs on `v*` tags or by hand. The CI DMG smoke test only proves the DMGs install and start.

**Effort:** S
**Priority:** P1
**Depends on:** A Mac to test on (none available as of 2026-11-16).

### Signing certificates for Windows and macOS

**What:** Get an Apple Developer ID certificate and a Windows code-signing certificate, and add them as repository Actions secrets.

**Why:** Without them the packages are unsigned (Windows) or only ad-hoc signed (macOS), so SmartScreen warns and Gatekeeper blocks the app until the user overrides it.

**Context:** The workflow already signs and notarizes when the secrets exist ([packaging/README.md](packaging/README.md)): `MACOS_CERT_P12_BASE64`, `MACOS_CERT_PASSWORD`, `MACOS_SIGN_IDENTITY`, plus `MACOS_NOTARY_APPLE_ID`, `MACOS_NOTARY_TEAM_ID`, `MACOS_NOTARY_PASSWORD` for notarization; `WINDOWS_CERT_PFX_BASE64`, `WINDOWS_CERT_PASSWORD` for Windows. Buying them is a cost decision for the maintainer, not code. v1.0 can ship unsigned if that decision is to wait.

**Effort:** S (operator setup, not code)
**Priority:** P2
**Depends on:** A decision to pay for the certificates.

### Performance check on the 2016 reference machine

**What:** Measure open time and orbit frame rate against the §6 targets on a 2016-era machine (dual-core Skylake, Intel HD 520, 4 GB RAM), or a VM with an Intel iGPU passed through. A 2016 Intel MacBook Pro on macOS 12 covers the Mac side.

**Why:** The "runs well on 10-year-old machines" promise (PLAN §2a) is unverified. Every number in [docs/performance.md](docs/performance.md) comes from CI or a modern machine, and the rendering numbers come from software rendering.

**Context:** Targets: 50 MB / ~1,000 parts interactive in ~30 s, and ≥ 15 fps orbiting 5M triangles on the reference machine. A first hands-on data point: Hidden Line ran on an older laptop (Core i7-4600U, Intel HD 4400, 8 GB, Windows 10) on 2026-11-21, but nothing was timed. The benchmark model generator and import benchmark tools in `tools/` make this repeatable.

**Effort:** M
**Priority:** P2
**Depends on:** Access to the reference hardware.

## Viewport

### Check the macOS drawable choice on real hardware

**What:** On a real Mac, check whether binding OCCT to the widget's NSView (current) or to `window()->winId()` is the right choice.

**Why:** The current choice follows OCCT's Qt sample but has never run on Mac hardware. A wrong choice shows up as a black or misplaced viewport, or as broken compositing of the other widgets.

**Context:** `TODO(M0)` in `src/render/OcctViewport.cpp` (the drawable selection in context setup). Do this during the macOS package test above.

**Effort:** S
**Priority:** P2
**Depends on:** Manual macOS package test.

## Single instance

### Hands-on check of single instance on Windows and macOS

**What:** On real Windows and macOS machines, with the app closed and with it running (also minimised): double-click a STEP file, select several and press Enter, use "Open with", drop a file on the desktop icon, and run `StepComplete --new-instance`. Each file should open in a tab of the one window, and the window should come to the front. On Windows, also check that the same-user check on the pipe lets your own launches through (normal and "Run as administrator" copies), since that code only compiles there.

**Why:** [The design](docs/designs/single-instance.md) is covered by `app.single_instance` and was run end to end on Linux (Xvfb), but bringing a window forward from another process depends on each platform's focus rules (`AllowSetForegroundWindow` on Windows), which CI cannot show.

**Context:** Implemented on `feature/single-instance` (2026-12-09). The Windows installer keeps its `"%1"` verbs: Explorer starts one process per selected file, and the claim lock makes all but one forward. The packages now ship Qt Network (the AppImage and DMG used to prune it).

**Effort:** S
**Priority:** P1
**Depends on:** A Windows machine (and a Mac for the macOS half).

## v1.1 (M6)

Shipped as v1.1.0 on 2026-11-22 (see `CHANGELOG.md`).

## v1.2 (M7)

Shipped as v1.2.0 on 2026-11-23 (see `CHANGELOG.md`).

## v1.3 (M8)

Shipped as v1.3.0 on 2026-11-23 with markup ([design](docs/designs/markup.md), `CHANGELOG.md`).
Moving a note's box, shapes and colors of one's own, and replies or statuses are out of its
scope; add them here if users ask.

## v1.4 (M9)

Shipped as v1.4.0 on 2026-11-26 with the exploded view ([design](docs/designs/exploded-view.md))
and crash reports ([design](docs/designs/crash-reporting.md)), see `CHANGELOG.md`. Its review
notes on assembly-level PMI and unbounded geometry were fixed in v1.5.0.

## v1.5 (M10)

Shipped as v1.5.0 on 2026-11-26 with part colors ([design](docs/designs/part-color-overrides.md))
and the exploded view's follow-ups, see `CHANGELOG.md`. Colors per face or per definition, and
colors in exported geometry, are out of its scope; add them here if users ask.

## v1.6 (M11)

Shipped as v1.6.0 on 2026-11-30 with measurements that follow section views
([design](docs/designs/section-aware-measurement.md)), see `CHANGELOG.md`.

### Pick Face and notes on a section cap

**What:** Make a section plane's Pick Face and placing a note treat a click on a cap as a click
on the cut face, as measuring does.

**Why:** They still pick the hidden wall behind the cap (a note lands on the far side of the
part).

**Context:** `MeasureTool::sectionFaceAt` and `core/SectionCap.h` already find the cap; the
note would also need to say whether it follows the plane.

**Effort:** S
**Priority:** P3
**Depends on:** Users placing notes on sections.

## v1.7 (M12)

Shipped as v1.7.0 on 2026-11-30 with several files open in tabs
([design](docs/designs/multiple-files.md)), see `CHANGELOG.md`. v1.7.1 (same day) fixes a crash on
Windows when opening a file (Intel Iris Xe refused the shared OpenGL driver's `wglShareLists`):
each tab now has its own driver (confirmed on that machine, 2026-12-01). Still to check by hand: several
large models on Windows with a real GPU (memory per tab, switching), and Show in Explorer and
Show in Finder.

## v1.8 (M13)

Shipped as v1.8.0 on 2026-12-01 with two files side by side and linked cameras
([design](docs/designs/side-by-side-views.md)), see `CHANGELOG.md`. Still to check by hand: moving a
view between panes on Windows and macOS (CI runs the render tests on Linux only), and two views
redrawing on the reference machine (with the performance check under Release).

## v2.0 (M14)

Shipped as v2.0.0 on 2026-12-01 with the assembly editor ([design](docs/designs/assembly-editor.md)),
see `CHANGELOG.md`. Still to check by hand: the placement handles, Mate and dragging between panes on
Windows with a real GPU, and on macOS with the package test (CI runs the render tests on Linux only).

## Crash reporting follow-ups

### Debug info for the Linux and macOS packages

**What:** Publish separate debug info with each release (`objcopy --only-keep-debug` for the AppImage's binary, a dSYM for the macOS app), so their crash reports' module + offset lines resolve to functions and lines.

**Why:** Crash reports shipped without it (docs/designs/crash-reporting.md, decision 5): Windows gets a PDB, Linux and macOS stacks show only exported symbols.

**Context:** The AppImage tooling strips the binary; the build would need `-g` in release and a debug-info artifact in `release.yml`.

**Effort:** S
**Priority:** P3
**Depends on:** Crash reports coming in from Linux or macOS.

## Multiple files (after tabs)

Tabs shipped in v1.7.0 ([design](docs/designs/multiple-files.md)). These
build on them; each gets its own design before work starts. The design's "Later" section lists
what the tabs work must keep possible for each.

### Side-by-side views

**What:** Show two tabs (or two views of one model) next to each other, with an option to link their cameras.

**Why:** Comparing two revisions or mating parts by eye without switching tabs.

**Update 2026-12-01:** shipped in v1.8.0 (M13, [design](docs/designs/side-by-side-views.md)): two files in two panes, cameras linked on orientation and zoom. Still to do: two views of one file (below), and the hands-on checks listed under v1.8 (M13) above.

**Effort:** M
**Priority:** P2
**Depends on:** Tabs.

### Two views of one file

**What:** A second view of the file shown (for example front and isometric at once), in the other pane.

**Why:** The side-by-side work shows two files; looking at one model from two directions needs a second view of the same model.

**Context:** Splits `ModelTab` into the model (viewer, context, scene, PMI, stored data, checks) and its views (`V3d_View`, camera, overlays); OCCT supports several `V3d_View`s on one viewer. Section planes are per view in OCCT and selection is per context: both need a decision. See the design's Later section.

**Effort:** M
**Priority:** P3
**Depends on:** Users asking for it.

### Measuring between two files

**What:** A measurement whose picks come from two different open models.

**Why:** Checking how a part fits a mating part that lives in another file.

**Context:** Needs one coordinate frame for both models (shown together, each with a placement).

**Effort:** M
**Priority:** P2
**Depends on:** Side-by-side views, or showing two models in one view.

### Tear a tab off into its own window

**What:** Drag a tab out of the tab bar to open it in a new window (and back).

**Why:** Multi-monitor work.

**Context:** Moving a `QOpenGLWidget` to another window recreates its GL context; `OcctViewport` must re-initialize.

**Effort:** M
**Priority:** P3
**Depends on:** Tabs.

### Build a new model from instances of open models

**What:** Create a new file, or add to an open one, by placing instances of parts and sub-assemblies from open models (move, rotate, snap), and save the result as STEP: a simple 3D assembly editor.

**Why:** Users want to lay out assemblies from existing parts without a full CAD package.

**Update 2026-12-01:** design approved ([assembly-editor.md](docs/designs/assembly-editor.md)), to ship as v2.0.0. Scope: new assemblies only, numeric, gizmo and mate placement, sub-assemblies, undo, patterns. Shipped in v2.0.0 (M14, 2026-12-01). Still to do: the hands-on checks listed under v2.0 (M14) above. Left for later, each when users ask: editing an opened file in place, persistent mates, autosave and recovery, AP242 output with PMI, reordering rows by drag, and pattern or mate axes taken from a picked edge or face.

**Context:** Turns the viewer into an editor: untitled and modified tabs, save prompts, and a scene and assembly index that change after load. Largest of these; needs its own design. Saving STEP must not hand OCCT a hidden component instance: `STEPCAFControl_Writer` crashes in `writeColors` on one (OCCT 7.6 and still 8.0.1, checked 2026-12-01; see `tests/support/TestModels.h`).

**Effort:** L
**Priority:** P2
**Depends on:** Tabs; ideally side-by-side views.

## Deferred

### Bundled Mesa `opengl32.dll` for software rendering on Windows

**What:** Ship Mesa's `opengl32.dll` as a fallback for Windows machines without a working GL driver (VMs, RDP, old drivers).

**Why:** Without a GL 3.3+ driver the app cannot render on Windows.

**Context:** OCCT links `opengl32` directly, so the fallback needs a delay-loaded OCCT GL toolkit. It cannot be tested here. Deferred in M5.

**Effort:** M
**Priority:** P3
**Depends on:** Bug reports from users who hit it.

### Flathub package

**What:** Publish on Flathub alongside the AppImage.

**Why:** It's the normal way Linux users find and update desktop apps.

**Context:** Deferred in M5.

**Effort:** M
**Priority:** P4
**Depends on:** v1.0 released.

### Coarse-then-fine first mesh

**What:** Show a coarse mesh right after import, then refine it in the background.

**Why:** A model shows up sooner the first time it's opened. Re-opens already take seconds thanks to the open-file cache.

**Context:** Deferred in M5. Parallel meshing (2.6× on 4 cores) already landed.

**Effort:** M
**Priority:** P4
**Depends on:** Reference-machine numbers showing first-open time misses the §6 target.

