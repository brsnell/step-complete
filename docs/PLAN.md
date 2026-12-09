# STEP Complete: Project Plan

A cross-platform (Windows / macOS / Linux) desktop viewer for STEP (AP203/AP214/AP242)
with serious measurement and PMI (Product Manufacturing Information) support.

**Stack:** C++17 · Open CASCADE Technology (OCCT) 8.0.x · Qt 6.8 LTS · CMake · vcpkg

**License:** MIT · **Repo:** github.com/brsnell/step-complete

**Status:** M0–M4 are done; M5 (ship v1.0) is in progress, and v1.0.0 shipped for Windows and
Linux on 2026-11-15. v1.1.0 (M6) shipped on 2026-11-22, v1.2.0 (M7) and v1.3.0 (M8,
markup) on 2026-11-23, v1.4.0 (M9, exploded view and crash reports) v1.5.0 (M10, part colors) on 2026-11-26 v1.6.0 (M11, measuring with section views) and v1.7.0 (M12, several files in tabs) on 2026-11-30, and v1.8.0 (M13, side-by-side views) on 2026-12-01, see §7a. v2.0.0 (M14, the assembly editor)
shipped on 2026-12-01. Open work is in
[TODOS.md](../TODOS.md).

---

## 1. Goals and non-goals

### Goals (v1.0)
- Open large STEP assemblies reliably, with progress and cancel, without freezing the UI.
- Faithful display: assembly structure, names, colors, layers, transparency.
- Navigation: orbit/pan/zoom, view cube, standard views, fit, perspective/ortho.
- Visualization tools: hide/isolate/show-only, transparency, section planes with capping, display
  modes (shaded, shaded+edges, wireframe, hidden-line).
- **Measurement:** entity info (point, edge, face, solid), distances (min, center-to-center,
  point-to-point, along axis), angles, radius/diameter, edge length, face area, volume/mass
  properties, bounding box. Correct units and documented precision.
- **PMI:** AP242 semantic PMI (dimensions, geometric tolerances, datums, datum targets), graphical
  PMI (polyline/tessellated presentation), saved views, cross-highlighting between PMI and the
  geometry it applies to.
- Native-feeling app on all three platforms, packaged installers, file associations.

### Non-goals (v1.0)
- Editing geometry or PMI, writing STEP. (Read-only viewer; keeps scope and risk down.) Narrowed
  in v2.0: STEP is written for assemblies built in the assembly editor
  ([design](designs/assembly-editor.md)), never for a file that was opened; geometry and PMI stay
  read-only.
- Other formats besides STEP. The architecture keeps the door open (OCCT's `DE_Wrapper` handles
  IGES, glTF, OBJ, STL, VRML), but we won't polish them for v1. IGES and mesh formats came in v1.2 (§7a,
  [IGES](designs/iges-import.md), [meshes](designs/mesh-import.md)).
- Model comparison, wall-thickness analysis and markup. Model comparison and wall thickness came
  in v1.2; markup came in v1.3 (see §7a).
  Collaboration was a candidate too and was dropped on 2026-11-21.

---

## 2. Key technology decisions

| Area | Decision | Why |
|---|---|---|
| Geometry kernel | **OCCT 8.0.x** | Released after 7.9; C++17 baseline, improved vcpkg support. Pin an exact patch version. |
| Document model | **XCAF (OCAF) document** via `STEPCAFControl_Reader` | The only OCCT path that keeps names, colors, layers, assembly structure, GD&T and saved views. |
| UI toolkit | **Qt 6.8 LTS** (Widgets, not QML) | Widgets are lighter than QML and faster to build well for docks, trees and tables. 6.8 still supports macOS 12. Release builds use Qt's official binaries; vcpkg's Qt (6.11) is newer than the baseline. |
| 3D integration | **`QOpenGLWidget` + OCCT wrapping Qt's GL context** (`Aspect_NeutralWindow`, `OpenGl_Context::Init` on the existing context, render into Qt's FBO) | The older approach (native window handle + `WA_PaintOnScreen`) misbehaves with HiDPI and fights docking and overlays. **Linux:** OCCT's driver uses GLX, so we force Qt's xcb platform and run under XWayland on Wayland desktops. Native Wayland needs an EGL build of OCCT, a post-1.0 item. |
| Build | **CMake + vcpkg manifest mode** for OCCT 8.0.1 (`vcpkg.json`, `CMakePresets.json`); Qt from official binaries | One OCCT recipe for all 3 platforms. A `dev` preset builds against Ubuntu 24.04's Qt 6.4 and a prebuilt OCCT 8 (README), so the code supports Qt ≥ 6.4 and needs OCCT ≥ 8.0 (7.6 support was dropped after v1.8.0). |
| Threading | Import and meshing on worker threads (`QtConcurrent`), OCCT parallel meshing (`BRepMesh_IncrementalMesh`, parallel on), a `Message_ProgressIndicator` subclass that sends Qt signals and supports cancel | Large STEP files take seconds to minutes to parse; the UI must stay responsive. |
| Testing | GoogleTest for core, Qt Test for UI logic, offscreen golden-image tests (Mesa llvmpipe in CI) | Measurement and PMI correctness must be guarded by regression tests. |
| Licensing | **MIT** for our code; OCCT (LGPL 2.1 + exception) and Qt (LGPL 3) **dynamically linked** | Permissive and simple. Dynamic linking plus `THIRD_PARTY_NOTICES.md` meets the LGPL obligations. |

---

## 2a. Hardware baseline: runs well on 10-year-old machines

**Reference low-end machine (2016):** dual-core Intel Skylake laptop, Intel HD 520 integrated
graphics, 4 GB RAM, HDD or SATA SSD. Also a 2016 MacBook Pro (Intel) on macOS 12.

| Platform | Minimum |
|---|---|
| Windows | 10 (64-bit) |
| macOS | 12 Monterey, **Intel and Apple Silicon** builds |
| Linux | glibc 2.35 (Ubuntu 22.04 era), X11 or Wayland (via XWayland) |
| OpenGL | 2.1 hard minimum (OCCT), 3.3+ recommended; macOS 4.1 core |

Design rules that follow from this:
- **Small dependency footprint:** Qt Core/Gui/Widgets/OpenGLWidgets, plus Network for the
  single-instance local socket only ([design](designs/single-instance.md)); no QML or WebEngine.
  OCCT built with FreeType only (no TBB, FreeImage or VTK); OCCT's own thread pool
  handles parallel work.
- **Cheap rendering defaults:** MSAA off (optional toggle), no shadows, ray tracing or PBR,
  compatibility GL profile for the widest driver support. Redraw only on demand. Hover highlight
  redraws only the immediate layer, never the whole scene.
- **Memory:** a 50 MB STEP file should peak under 2 GB and sit under 1 GB after load on a 4 GB
  machine. Instancing (§3) is mandatory, and the STEP reader's model is freed after transfer.
- **Navigation on big models:** small-object culling while orbiting (`Graphic3d_ZLayerSettings`
  culling size), deflection scaled to model size.
- **Fallback:** `--software-gl` (Mesa llvmpipe) on Linux now. A bundled Mesa `opengl32.dll`
  on Windows in M5.
- **Targets:** cold start < 2 s on an HDD, idle RAM < 150 MB, install size < 100 MB.
- **Tested:** render tests run on Mesa's software renderer in CI, a stricter bar than any
  real 2016 GPU.

---

## 3. Architecture

Three layers with dependencies pointing one way. The core has no Qt dependency, so it can be unit
tested headless and reused later (CLI tools, batch PMI reports).

```
┌──────────────────────────────────────────────────────────────┐
│ app/      Qt Widgets: MainWindow, docks, tools, settings      │
│           AssemblyTreeModel, PmiTreeModel, PropertiesPanel,   │
│           MeasureToolController, SectionToolController        │
├──────────────────────────────────────────────────────────────┤
│ render/   OCCT visualization + Qt GL bridge                   │
│           OcctViewport (QOpenGLWidget), SceneManager,         │
│           PmiPresentation, MeasurePresentation, ViewCube,     │
│           SelectionManager, ClipPlaneManager                  │
├──────────────────────────────────────────────────────────────┤
│ core/     OCCT only, no Qt                                     │
│           Document (XCAF wrapper), StepImporter, AssemblyIndex,│
│           PmiExtractor → PmiModel, Measure (pure functions),  │
│           Units, MassProps, Metadata                          │
└──────────────────────────────────────────────────────────────┘
```

### Repository layout
```
step-complete/
  CMakeLists.txt  CMakePresets.json  vcpkg.json
  src/core/   src/render/   src/app/
  resources/  (icons, fonts for GD&T symbols, translations)
  tests/core/  tests/render/  tests/data/ (fetch script, not checked-in models)
  packaging/  (windows/, macos/, linux/)
  .github/workflows/ci.yml
```

### Core components
- **`StepImporter`**: configures `STEPCAFControl_Reader` with color, name, layer, props, GD&T,
  SHUO, view and metadata modes on. Reads into a fresh `TDocStd_Document` (XmlXCAF/BinXCAF
  formats registered). Handles the length unit (`XCAFDoc_DocumentTool::SetLengthUnit`), reports
  progress, supports cancel, and collects translator warnings to show the user ("12 entities
  skipped").
- **`AssemblyIndex`**: flattens the XCAF label graph using `XCAFPrs_DocumentExplorer` into stable
  node IDs (instance path → ID). Everything else (tree, selection, PMI links) refers to these IDs,
  never to raw `TDF_Label`s from the UI.
- **`PmiExtractor` → `PmiModel`**: walks `XCAFDoc_DimTolTool` (dimensions, geometric tolerances,
  datums), `XCAFDoc_ViewTool` (saved views) and `XCAFDoc_NotesTool`. Produces plain value objects
  (type, values, tolerance, modifiers, datum references, attached shapes, presentation polylines,
  annotation plane, text position). The UI and renderer depend on `PmiModel`, not on XCAF.
- **`Measure`**: stateless functions that take `TopoDS_Shape`s plus transforms and return results
  with units and precision. Built on `BRepExtrema_DistShapeShape`, `BRepGProp`,
  `BRepAdaptor_Curve/Surface` (to detect lines, circles, planes, cylinders, cones, spheres) and
  `Bnd_OBB`. This is the most test-heavy part of the codebase.

### Render components
- **`OcctViewport`**: `QOpenGLWidget` that owns `V3d_Viewer`, `V3d_View`, `AIS_InteractiveContext`.
  Handles device pixel ratio (Retina/HiDPI), maps Qt mouse/touch/gesture events to
  `AIS_ViewController`, and redraws on demand only (no continuous loop).
- **`SceneManager`**: builds presentations from the document. Uses `XCAFPrs_AISObject` for
  colored shapes. **Instancing:** one presentation per prototype (part), placed with
  `AIS_ConnectedInteractive` per instance, so a bolt used 500 times is meshed once.
- **`PmiPresentation`**: custom `AIS_InteractiveObject`s that render
  1. *graphical PMI*: the polylines/tessellation from the file, drawn as-is (most faithful), and
  2. *semantic-only PMI*: our own generated annotation (dimension lines, arrows, text, feature
     control frames with GD&T symbols) when the file has no presentation.
  Text uses `Graphic3d_Text` with a bundled font that covers the GD&T Unicode symbols
  (⌀ ⏥ ⌭ ⟂ ∥ ∠ ⌖ ⌒ ⌓ ↗ ⌰ Ⓜ Ⓛ Ⓕ Ⓟ …).
- **`MeasurePresentation`**: measurement overlays using `PrsDim_*` (length, angle, radius,
  diameter dimensions) plus custom labels. Always on top, screen-space text.

### App
- Dockable panels: **Assembly**, **PMI**, **Saved Views**, **Properties**, **Measurements**.
- Selection is synchronized everywhere: picking in 3D selects in the tree and the reverse, and
  selecting PMI highlights the geometry it applies to.
- Command pattern for view-state changes (visibility, isolate, section), which gives undo for
  view operations.

---

## 4. Measurement design (the "serious" part)

Credibility rules:
1. **Measure the exact B-rep, never the mesh.** The mesh is for display and picking only. After
   picking, map back to the exact `TopoDS_Face/Edge/Vertex` and compute on that.
2. **Respect instance transforms.** Every measurement is done in world coordinates with the full
   assembly location applied.
3. **Units:** store everything internally in mm (OCCT convention once the unit is set). Show
   values in the user's chosen unit, and show the file's source unit.
4. **Precision:** set displayed decimals per user preference. Expose the geometric tolerance of
   the entities involved, so users can see when a result is at the noise floor.
5. **Show the work:** each result draws its witness geometry (closest points, axes, normals) in
   3D so users can verify what was measured.

### Measurement modes
| Mode | Picks | Output |
|---|---|---|
| Entity info | any 1 | Vertex XYZ; edge type/length/radius/center; face type/area/normal/radius/axis |
| Distance | 2 entities | Minimum distance + ΔX/ΔY/ΔZ; center-to-center for circles/cylinders/spheres; parallel-plane distance for parallel planar faces |
| Point-to-point | 2 points (snapped: vertex, edge midpoint, arc center, face point) | Distance + deltas |
| Angle | 2 lines/planes/axes | Angle (and supplement), with 3D arc |
| Radius/diameter | circular edge / cylindrical or spherical face | R, ⌀, center, axis |
| Mass properties | solid(s) / selection | Volume, area, centroid, inertia tensor, bounding box (axis-aligned and oriented). Compare against the file's STEP validation properties when present. |

UX details: pre-highlight on hover, snap markers, a pinned result list (copy to clipboard, export
CSV), results that survive hide/show, and picks that follow section views (a cut face measures
the cut face; results stay whole).

---

## 5. PMI design

What OCCT gives us (via `STEPCAFControl_Reader` with GD&T mode on):
- Semantic dimensions (`XCAFDimTolObjects_DimensionObject`): type, value, tolerance,
  limits/fits class, modifiers, qualifier, presentation, plane, text position.
- Geometric tolerances (`XCAFDimTolObjects_GeomToleranceObject`): characteristic, value, zone
  modifiers, material modifiers, datum system.
- Datums and datum targets (`XCAFDimTolObjects_DatumObject`).
- Saved views (`XCAFView_Object`): camera, clipping, which shapes and PMI are visible.
- Links from PMI to geometry (the faces/edges each annotation applies to).

Features:
- PMI tree grouped by type and by saved view. Filter by type. Search.
- Activating a saved view animates the camera and applies its visibility and clipping.
- Selecting PMI highlights its target geometry (and the reverse: "show PMI for this face").
- Toggle graphical vs. semantic rendering when both exist.
- Properties panel shows the full semantic content of the selected PMI item, including fields
  that aren't rendered.

**Known risk:** OCCT's AP242 PMI coverage is good but not complete. Some constructs come through
partially (for example some datum-target types, unusual modifier combinations and some
tessellated-annotation variants). Mitigation:
- Validate early against the **NIST MBE PMI test models** (CTC/FTC, public domain) and CAx-IF
  AP242 test files, with expected counts per file in the tests.
- Keep a coverage matrix in `docs/pmi-coverage.md`.
- If a gap matters, patch it locally behind a vcpkg overlay port and upstream the fix to OCCT.
- Show unsupported PMI as "present but not interpreted" instead of hiding it.

---

## 6. Performance targets

| Scenario | Target |
|---|---|
| 50 MB STEP, ~1,000 parts | Interactive within ~10 s on a modern laptop, ~30 s on the 2016 reference machine; UI never blocks |
| Orbit on 5M triangles | ≥ 30 fps on a modern iGPU; ≥ 15 fps on the 2016 reference machine (culling while moving) |
| Re-opening a file | Near-instant via a cache (BinXCAF document + triangulation, keyed by file hash) |

Techniques: instancing (§3), parallel meshing, deflection tuned to model size, coarse first pass
then refinement, frustum culling (built into OCCT), lazy tree model, and a cancellable import.

---

## 7. Milestones

Each milestone ends with something runnable on all three platforms in CI.

### M0: Foundations (≈1–2 weeks): ✅ done
- Repo, CMake presets, vcpkg manifest (OCCT 8.0.x with freetype; Qt base + opengl), pinned
  baseline.
- GitHub Actions: Windows/MSVC, macOS/arm64, Ubuntu/GCC. Cache vcpkg binaries (the first OCCT
  build is slow).
- `OcctViewport` showing a demo part with view cube, orbit/pan/zoom and HiDPI handling, on X11
  and XWayland.
- Render smoke tests (Xvfb + llvmpipe): rendering, resize, display styles.
- **Exit:** the same binary behavior on all 3 OSes. This milestone proves the riskiest
  integration (Qt + OCCT GL) first.

### M1: Open and view (≈3–4 weeks): ✅ done, green in CI on all platforms (OCCT 8.0.1)
- ✅ `StepImporter` with progress/cancel on a worker thread; import messages panel.
- ✅ `AssemblyIndex`, assembly tree, names, colors (incl. inherited instance colors), layers,
  user-defined attributes (OCCT ≥ 7.7), instancing (`AIS_ConnectedInteractive`).
- ✅ Selection and highlight synced between tree and 3D; Properties panel.
- ✅ Display modes, hide/isolate/show all/transparency, standard views, fit all/selection,
  perspective/ortho; only sharp edges drawn in "shaded with edges".
- ✅ Recent files, drag-and-drop, command-line open.
- ✅ Tests: synthetic STEP fixtures, SceneManager render tests, optional real-world models
  (AS1 AP214/AP203 via `tests/data/fetch.sh`).
- ⏳ NIST CTC/FTC models: their hosts are unreachable from the dev container; add them to
  `fetch.sh` from a machine with access.
- **Measured** (software renderer, debug build): 2,500 instances / 25 unique filleted parts
  (3.3 MB STEP) load in 2.2 s; peak RSS 464 MB; empty app 236 MB. Both RSS figures include
  Mesa's in-process software renderer, so re-measure on a real GPU against §2a.

### M2: Measurement (≈3–4 weeks): ✅ done (manual check on real GPUs pending)
- ✅ `core/Measure` with full unit tests (analytic shapes with known answers), including every
  mode on a rotated and translated instance.
- ✅ `core/Measurement`: picks → formatted result + witness geometry, point snapping
  (vertices, edge ends/midpoints, circle centers), clipboard text and CSV. Headless tests.
- ✅ `MeasureTool`: sub-shape picking on instanced parts with hover pre-highlight, click to
  pick / click again to un-pick, witness drawn on top. Render tests drive real picks.
- ✅ Measure menu (Entity Info, Distance, Point to Point, Angle, Radius), Measurements panel
  (copy, CSV export, remove), length unit / precision / angle unit preferences.
- ✅ STEP validation properties read from the file (`AssemblyIndex::validationProperties`).
- ✅ Mass Properties (Shift+M) for the selected parts: volume, area, centroid, principal
  moments, axis-aligned and oriented boxes; for one part, compared against the file's declared
  validation properties (AS1: computed 96858.573 mm³ vs declared 96858.571 mm³ → "Matches").
- ✅ Point to Point shows where a click will snap while hovering (vertex, endpoint, midpoint,
  center, on edge, on face).
- ✅ Picks that follow section views (M11, [design](designs/section-aware-measurement.md)).
- ⏳ Manual check on a real GPU and on Windows/macOS.
- **Exit:** test suite covers every mode across transformed instances.

### M3: PMI (≈4–6 weeks): ✅ done
- ✅ `PmiModel` (+ `PmiText` for GD&T text) with tests on a synthetic XCAF fixture and 8 NIST
  CTC/FTC AP242 models (public domain, fetched from a pinned GitHub mirror). CI logs what each
  OCCT version extracts and renders every model and saved view (`sc_pmi_snapshots`).
- ✅ Graphical PMI on every instance; PMI panel (groups, search, filter, visibility);
  cross-highlighting of target geometry; full semantics in Properties.
- ✅ Saved views: camera read from the STEP `CAMERA_MODEL_D3` (OCCT drops its position), visible
  PMI, clipping planes.
- ✅ Semantic-only rendering: boxed feature control frames, datum flags, dimension values,
  extension/dimension lines with constant-size arrows, labels re-laid out when the camera
  settles, bundled GD&T font (STIX Two Math, OFL). Automatically off when most items have
  graphics from the file (View > PMI Labels from Semantics).
- ✅ PMI coverage matrix: [docs/pmi-coverage.md](pmi-coverage.md), including OCCT reader gaps.
- **Exit check:** OCCT 8 renders the NIST models' authored PMI completely (CI snapshots);
  remaining gaps (unlinked graphics on FTC-06, lower-tolerance sign) are documented upstream
  candidates. A hands-on check on a real GPU is still to do.

### M4: Visualization tools (≈2 weeks): ✅ done
- ✅ Section view (View > Section View, `X`): up to 3 planes clipping the parts only (PMI,
  witnesses and the view cube stay whole), capping in the part's color, hatching, drag handles
  (same behavior on OCCT 7.6 and 8), Section panel synced with the handles.
- ✅ Image export (File > Export Image…, Ctrl+Shift+E): view size or custom up to 8192 px,
  as shown / white / transparent background.
- ✅ Preferences: background (gradient, solid, white), lighting presets, anti-aliasing.
- ✅ Exploded view: deferred here, built in v1.4 (M9) with the PMI and markup following the parts.

### M5: Ship v1.0 (≈2–3 weeks): 🚧 in progress
- ✅ Performance pass against §6 targets ([performance.md](performance.md)): parallel meshing
  (2.6× on 4 cores), freed memory returned to the OS after import (851 → 325 MB on a 91 MB
  model), small-object culling while the camera moves, benchmark tools and a CI benchmark.
- ✅ Open-file cache: BinXCAF document + triangulation + sidecar (cameras, units, messages), keyed
  by a sampled file hash; 39 s → 1.3 s to re-open the 91 MB benchmark. Toggle and Clear Cache
  in Preferences, 1 GB LRU cap.
- ✅ Compressed STEP: `.stpz` / `.stp.gz` (gzip) and zipped STEP, detected by content (zlib).
- ✅ Packaging scripts and a release workflow (tags `v*`, or run by hand): Linux AppImage,
  Windows Inno Setup installer + portable zip (app-local VC++ runtime), macOS DMGs for arm64 and
  x64 (ad-hoc signed by default). Signing and notarization run only when the secrets listed in
  [packaging/README.md](../packaging/README.md) are configured.
- ✅ File associations: Windows "Open with" + ProgIDs (default handler only if the user opts in),
  macOS document types + imported UTIs and Finder open events, Linux desktop file + MIME types.
- ✅ About dialog with system info (copyable for bug reports) and the full license texts
  (LGPL notice, OCCT exception, Qt, FreeType, zlib, OFL); application icon.
- ✅ User guide ([user-guide.md](user-guide.md)).
- ⏳ Signing certificates (Apple Developer ID, Windows code signing) are the maintainer's to
  provide; until then packages are unsigned/ad-hoc signed.
- ⏳ Manual test of the packages on real Windows/macOS machines and GPUs, then tag v1.0.0.
- ⏸ Deferred: bundled Mesa `opengl32.dll` for software rendering on Windows (OCCT links
  `opengl32` directly, so it needs a delay-loaded OCCT GL toolkit; not testable here),
  Flathub, a coarse-then-fine first mesh. Crash reporting was built after v1.3
  ([design](designs/crash-reporting.md)).

**Total:** about 4–5 months for one experienced developer. M2 and M3 can run in parallel with two
people.

---

## 7a. After v1.0: v1.1, v1.2 and v1.3

Drafted 2026-11-21, after v1.0.0 shipped. Not approved yet: each feature gets a design in
`docs/designs/` (marked `Status: APPROVED`) before work starts. Working order and per-item detail
are in [TODOS.md](../TODOS.md).

### Order and why
1. **Finish v1** (hidden-line), because it was promised in §1 and never built.
2. **v1.1: quick wins.** Small features users of other viewers expect. Each one fits the
   read-only viewer as it is today.
3. **v1.2: the larger features.** (Planned as "v2"; every one adds to the viewer without
   changing what was there, so it ships as a minor release.) Clash detection and wall thickness
   first, because they are read-only analysis like measurement. Other import formats next: the importer supports them
   already, but every subsystem assumes STEP. Model comparison and markup come last: they need
   things v1 does not have (two models at once, saving data of our own). Markup moved to v1.3
   (M8).

Collaboration (a candidate in §1) was dropped on 2026-11-21.

Feedback from users can reorder what is left.

### M6: v1.1 (≈5–7 weeks): ✅ shipped as v1.1.0 (2026-11-22)
- ✅ **Hidden-line display style** (View > Hidden Line, `L`): white unlit faces, sharp edges and a
  GPU silhouette for outlines, so the depth buffer hides what is behind
  ([design](designs/hidden-line.md)). OCCT's exact hidden-line removal was not used: it
  recomputes on every camera move.
- ✅ **Search in the assembly tree** (View > Find Part..., `Ctrl+F`): a filter box above the
  Assembly tree that matches part and product names, keeps the path to each match and expands to
  it ([design](designs/assembly-search.md)).
- ✅ **Geometry export** (File > Export Geometry...): STL (merged or one file per unique part), OBJ
  with colors and glTF/GLB with colors and the assembly tree, at the display's mesh quality or
  finer on a private copy ([design](designs/geometry-export.md)). Writing STEP stays a non-goal.
- ✅ **Section planes at any angle**: Custom (a typed normal) in each plane's axis list, and Pick
  Face to put a plane on a clicked flat face ([design](designs/angled-section-planes.md)).
- ✅ **User saved views** (View > Saved Views): the camera, hidden parts and section planes under a
  name. Per-file data lives in the app data folder, keyed by the file's content
  ([design](designs/user-saved-views.md)); material densities and markup reuse that store.
- ✅ **Material density for mass properties** (Measure > Set Material): per-part densities (a
  preset or custom, or the file's material); mass, center of mass and mass moments, each part
  weighted by its own density ([design](designs/material-density.md)).
- ✅ **Parts-list export** (File > Export Parts List): a CSV bill of materials, one row per unique
  part with quantity, names, where used, file attributes and optional material, volume, mass and
  size ([design](designs/parts-list-export.md)).
- ✅ **Geometry validity check** (Measure > Check Geometry): invalid geometry, open shells and
  tiny edges in the selected or visible parts, listed in a panel and highlighted in 3D when
  selected ([design](designs/geometry-check.md)).

### M7: v1.2: ✅ shipped as v1.2.0 (2026-11-23)
- ✅ **Clash and interference detection** (Measure > Check Clashes): interference with its overlap
  volume, and optionally touching and clearance, among the selected or visible parts; a
  bounding-box pass, then exact checks in parallel in the background
  ([design](designs/clash-detection.md)).
- ✅ **Wall thickness analysis** (Measure > Wall Thickness): ray casting on the refined display
  mesh, a color map with a legend and adjustable limits, and a hover readout
  ([design](designs/wall-thickness.md)). About 300,000 points a second on a 4-core machine.
- ✅ **IGES import**: names, colors, layers and units through the XCAF IGES reader, the format
  detected from the content, and "Open with" associations ([design](designs/iges-import.md)).
- ✅ **Mesh import** (STL, OBJ, glTF): OCCT's mesh readers into the same document; exact
  measuring and the checks are off for mesh files and say so, mass properties and wall thickness
  use the triangles ([design](designs/mesh-import.md)). PMI stays AP242 only.
- ✅ **Model comparison** (File > Compare With): the other revision imported as data, parts paired
  by path, shape and name, classified on exact properties, changed parts colored by mesh
  deviation with a legend, removed parts as ghosts ([design](designs/model-comparison.md)).
  Alignment of models that do not share coordinates is out of scope.

### M8: v1.3: ✅ shipped as v1.3.0 (2026-11-23)
- ✅ **Markup** (the Markup menu): notes pinned to a clicked face and freehand sketches, anchored
  to the part in its own coordinates and hidden with it. They are kept in the per-model store
  that saved views use (never in the STEP file; a `.scmarkup` export shares them) and appear in
  image export ([design](designs/markup.md)).

### M9: v1.4: ✅ shipped as v1.4.0 (2026-11-26)
- ✅ **Exploded view** (View > Exploded View, `Shift+E`): parts move apart by assembly level,
  with a distance slider in the Exploded View panel. PMI and markup move with their part; the
  tools that measure or draw on the assembled model (measuring, section view, wall thickness,
  comparison, the check highlights) collapse it first ([design](designs/exploded-view.md)).
- ✅ **Crash reports** (from v1.3's follow-up): a local report on a crash, shown at the next start,
  with a GitHub issue link the user fills in ([design](designs/crash-reporting.md)).

### M10: v1.5: ✅ shipped as v1.5.0 (2026-11-26)
- ✅ **Part color overrides** (View > Part Color, `C`): a color of the user's on part instances,
  kept with the model's data ([design](designs/part-color-overrides.md)).

### M11: v1.6: ✅ shipped as v1.6.0 (2026-11-30)
- ✅ **Measurements that follow section views** (from Deferred): a click on a cut face measures
  the cut face, and the plane handles let measuring clicks through
  ([design](designs/section-aware-measurement.md)).

### M12: v1.7: ✅ shipped as v1.7.0 (2026-11-30)
- ✅ **Several open files in tabs**, each keeping its own measurements, sections, exploded view,
  PMI, markup and check results; checks run in the background of their tab
  ([design](designs/multiple-files.md)). Hands-on check on Windows with a real GPU pending.
- Next, each with its own design (`TODOS.md`, Multiple files): side-by-side views, measuring
  between two files, tearing a tab off into its own window, and building a new model from
  instances of open models.

### M13: v1.8: ✅ shipped as v1.8.0 (2026-12-01)
- ✅ **Side-by-side views**: two open files in two panes (View > Split Right / Split Down), the
  docks following the pane last clicked in, and View > Link Cameras to turn, pan and zoom both
  together ([design](designs/side-by-side-views.md)). Hands-on checks pending: moving a view
  between panes on Windows and macOS, and two views redrawing on the reference machine.
- Two views of one file, and measuring between two files, keep their own entries in `TODOS.md`.

### M14: v2.0: ✅ shipped as v2.0.0 (2026-12-01)
- ✅ **Assembly editor**: File > New Assembly, parts copied in from open files (Add to Assembly,
  dragging between panes, Insert File), placed by typing (Placement panel), by dragging handles in
  the view, or by mating faces, axes and points; sub-assemblies (group, ungroup, rename, Make
  Unique), linear and circular patterns, undo, and Save as STEP AP214 (AP242 with a mesh part)
  ([design](designs/assembly-editor.md)). A major version: the viewer now writes STEP.
- Left for later (the design's Later section): editing an opened file in place, persistent mates,
  autosave, AP242 with PMI, and reordering rows by drag.

### Candidates, not scheduled
Seen in other viewers. Waiting on user demand: 3D mouse (3Dconnexion) support. The other deferred
items in `TODOS.md` are unchanged.

---

## 8. Testing strategy
- **Core unit tests** (GoogleTest), headless: importer, assembly index, measurement, PMI
  extraction.
- **Test corpus:** script in `tests/data/fetch.sh` downloads the NIST MBE PMI models, CAx-IF
  samples and generated fixtures. Not committed to git (size).
- **Render tests:** offscreen `V3d_View` dumps compared to golden images with a tolerance, run in
  CI under Mesa llvmpipe.
- **UI smoke tests** (Qt Test): open file → select → measure → activate a saved view.
- Sanitizers (ASan/UBSan) on the Linux CI job; clang-tidy and clang-format enforced.

---

## 9. Risks

| Risk | Impact | Mitigation |
|---|---|---|
| Qt ↔ OCCT OpenGL integration (Wayland, HiDPI, macOS) | High | Solve first in M0 with the `QOpenGLWidget` approach |
| macOS OpenGL deprecation | Medium (long-term) | Still works (GL 4.1 core). OCCT has no Metal backend; monitor it. |
| Gaps in AP242 PMI support | High for the PMI promise | NIST test models early, coverage matrix, patch and upstream |
| Large-file memory and time | Medium | Instancing, parallel meshing, cache, cancel |
| OCCT 8.0 is a fresh major release | Low–medium | Pin a patch version, track 8.0.x maintenance releases |
| vcpkg cold builds of OCCT + Qt in CI | Low (CI time) | Binary caching |

---

## 10. Decisions (resolved)
1. **License:** open source, **MIT**.
2. **Name:** **STEP Complete** (`step-complete`).
3. **Order after M1:** **measurement (M2) first**, then PMI (M3).
4. **Platform minimums:** hardware from 10 years ago; see §2a.
5. **Hosting:** GitHub, `brsnell/step-complete`.

---

## 11. Next steps
1. ✅ CI green on Windows, macOS (arm64 and x64) and Linux, warnings-as-errors everywhere.
2. ✅ M0–M4; M5 mostly done (see §7).
3. The remaining work (release checks, signing, reference-machine performance, deferred items) is
   tracked in [TODOS.md](../TODOS.md).
4. M6 (v1.1), M7 (v1.2), M8 (v1.3), M9 (v1.4), M10 (v1.5), M11 (v1.6), M12 (v1.7) and M13 (v1.8) shipped (§7a). Each next feature gets a design before it
   is built.
