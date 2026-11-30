# Multiple open files (tabs)

Status: APPROVED (2026-11-30); built in Phases 0 to 5, shipped in v1.7.0

## What

Several models can be open at once, one per **tab** in a tab bar across the top of the 3D view.
Each tab shows the file name, has an **×** to close it, and a tooltip with the full path.
Switching tabs switches everything that belongs to a model: the 3D view and camera, the
Assembly tree (selection, expansion, filter text), Properties, Import Messages, Measurements,
PMI, Section, Exploded View, Markup, Geometry Check, Clashes, Wall Thickness, Comparison,
saved views, materials and part colors. Coming back to a tab finds it exactly as it was left.

## Why

Users compare parts and look up a mating part while measuring another. Today **Open** replaces
the model and throws away its measurements, section planes and check results (the Measurements
panel plan, `docs/superpowers/plans/2026-11-20-measurements-panel.md`, made "clear on open" the
rule precisely because there was only one model). Tabs remove that loss.

## Decisions

1. **Open adds a tab.** File > Open, Recent, drag-and-drop and command-line paths open in a new
   tab and make it current. A file that is already open is not opened twice: its tab becomes
   current (compare on the absolute, canonical path).
2. **One 3D view per tab.** Each tab owns its own `OcctViewport` (its own `V3d_Viewer`,
   `V3d_View` and `AIS_InteractiveContext`) and its own render-layer objects (`SceneManager`,
   `PmiScene`, `ThicknessScene`, `ComparisonScene`, `SectionTool`, `MeasureTool`,
   `MarkupScene`). Rejected alternative: one viewport whose scene is swapped on each switch.
   Clip planes, lights, the camera, AIS selection and every tool's presentations would have to
   be torn down and rebuilt on every switch, which is slow on large models and touches every
   tool. Per-tab viewports make "state stays with the file" true by construction.
   - The viewports share one `OpenGl_GraphicDriver` (today each viewport creates its own;
     `OcctViewport` takes an optional driver, created once by `MainWindow`).
     `Qt::AA_ShareOpenGLContexts` is already set in `main.cpp`.
   - Tabs that are not current are hidden widgets and do not render.
3. **One set of docks, rebound on switch.** The docks stay single (they are part of the window
   layout and `QSettings` state, and tests look them up by `objectName`). Each panel either
   shows a model the tab owns, or gets its rows back from state the tab stores. Dock
   visibility and layout are per window, not per tab.
4. **Background jobs belong to their tab.** A geometry check, clash check, thickness run or
   comparison started in tab A keeps running when the user switches to B. Its result is stored
   in A and shown in the panel only while A is current. The one-at-a-time rule for each job type
   becomes per tab. Closing a tab cancels its jobs (as closing the model does today).
5. **Imports run one at a time, queued.** Today a second Open cancels the import in progress.
   With tabs, a second Open (or a drop of several files) queues: each file opens in its own tab
   in order. Cancel in the progress dialog cancels only the current file. A tab is created only
   once its import succeeds, so a failed or cancelled import leaves no empty tab.
6. **Closing.** The × on a tab, middle-click on a tab, and File > Close (`Ctrl+W`) close one
   tab. New: File > Close All. Closing the current tab makes its neighbor current (the one to
   the right, else the left). Closing the last tab shows the empty hint, as today. Nothing asks
   for confirmation: everything a user makes (saved views, materials, part colors, markup) is
   already written to the per-model store as it changes; measurements and check results are
   session-only, as today.
7. **Navigation.** `Ctrl+Tab` / `Ctrl+Shift+Tab` (and `Ctrl+PgDown` / `Ctrl+PgUp`) move between
   tabs. Tabs can be reordered by dragging. The tab bar is shown whenever at least one file is
   open (`QTabWidget` with `documentMode`, `tabsClosable`, `movable`, middle elide).
8. **Window-wide things stay window-wide.** Preferences (background, lighting, antialiasing,
   units display) apply to every tab's viewport. The window title, the unit in the status bar,
   the crash report's Model line and the Saved Views menu follow the current tab.
9. **No limit on tabs**, no session restore at startup (out of scope; see below). Each closed
   tab calls `core::releaseFreedMemory()`.

## Per-model state: where it moves

A new class in `src/app`, `ModelTab` (a `QWidget`: the tab page that holds the viewport), owns
everything that today hangs off `MainWindow` for "the" model:

| Today in `MainWindow` | Moves to `ModelTab` |
|---|---|
| `_viewport`, `_scene`, `_pmiScene`, `_thicknessScene`, `_comparisonScene`, `_sectionTool`, `_measureTool`, `_markupScene`, `_declutterTimer` | the render objects for this model, created in the constructor, destroyed in the order `~MainWindow` uses today (presentations before the viewer) |
| `_pmi`, the `AssemblyIndex`, import `stats`, `messages`, elapsed time | the loaded model |
| `_modelPath`, `_modelData`, `_userViews`, `_materials`, `_partColors`, `_markup` | the per-model store data |
| `_transparentParts`, `_highlight`, `_explodeLayout`, `_explodeLayoutModel`, `_exploded`, explode distance | view state |
| `_geometryCheckJob`, `_checkedIndex`, `_clashJob`, `_clashIndex`, `_clashParts`, `_clashOptions`, `_thicknessJob`, `_thicknessMarker`, `_comparisonJob`, `_comparisonPath` + each job's last result | jobs and results (Phase 4) |
| (new) measurements list, their ids and shown flags, current row | Measurements panel state |
| (new) `AssemblyTreeModel` + `AssemblyFilterProxy`, filter text, expanded rows | tree state |
| (new) PMI panel visibility/filter, measure mode, sketching on/off | tool state |

`MainWindow` keeps the window: menus and actions, the docks and panels, the tab widget, the
import queue, recent files, preferences, and `ModelTab* currentTab()`. Methods that act on the
model (`hideSelected`, `setExploded`, `checkClashesWith`, `addMarkupNote`, ...) act on
`currentTab()`; the job-finished slots capture the tab they were started for (a
`QPointer<ModelTab>`), never `currentTab()`.

### Switching tabs: `MainWindow::activateTab(ModelTab*)`

1. Disconnect the panels' signals from the previous tab's tools (one `QMetaObject::Connection`
   list per tab, or `disconnect(panel, nullptr, previousTab, nullptr)`).
2. Point the panels at the new tab:
   - Assembly tree: `_treeView->setModel(tab->treeProxy())`, restore filter text, expansion and
     selection (the selection comes from the tab's AIS context, as `onViewportSelectionChanged`
     does now).
   - Properties: `setModel(tab's index, stats, elapsed)` then `showSelection`.
   - Import Messages: refill from the tab's stored messages.
   - Measurements: new `MeasurementsPanel::setState(const State&)` / `state()` (the
     measurements, ids, shown flags and current row; `State` is what `_measurements`, `_ids`,
     `_shown` already hold). The tab's `MeasureTool` already holds the witnesses.
   - PMI: `setModel(tab->pmi())` plus restoring visible ids (`PmiScene` owns visibility).
   - Section: new `SectionPanel::setTool(render::SectionTool*)` (today the tool is fixed in the
     constructor), then `refresh()`.
   - Exploded View: `setDistance`, `setExploded`, `setAvailable` from the tab.
   - Markup: `setMarkup(tab->markup(), ...)`.
   - Geometry Check / Clashes / Wall Thickness / Comparison: `setRunning(...)` if the tab's job
     runs, else `setResult(...)` from the tab's stored result, else `clear()`.
3. Sync actions to the tab: measure-mode group, Section View, Exploded View, Wall Thickness,
   Sketch, Show Markup, Perspective, display style, Semantic Labels; then `updateActions()`.
4. Window title, unit label, crash context, Saved Views menu.

Each panel gets a test that `setState`/`setTool`/`setResult` after `clear()` reproduces what
was shown.

## Implementation plan

Each phase is one PR, green on CI (`ctest -LE render` on three platforms, `render` under Xvfb).

### Phase 0: spike (done 2026-11-30)

`OcctViewport` now takes an optional shared driver (`OcctViewport::createGraphicDriver()`), and
`render.viewport_smoke` runs a new test class, `MultiViewportTest`
(`tests/render/test_multi_viewport.cpp`), with a shared driver and with one driver per
viewport. Results under Xvfb + Mesa llvmpipe (Qt 6.4.2, OCCT 7.6.3, the `dev` preset):

- **Tabs.** Two viewports in a `QTabWidget`, a red box in one and a green sphere in the other:
  each initializes when its tab first becomes current, shows only its own part, and is
  unchanged (< 1 % of pixels) after the other tab was current. Closing a tab leaves the other
  rendering; a tab opened after a close initializes and renders, and the older tab still works.
- **Export Image.** `renderImage` works on the current tab and also on a hidden one, so a later
  "export every tab" is possible.
- **Moving a viewport to another window** (tear-off) and back: it keeps rendering its own model
  both ways, and the tab left behind is unaffected. On X11 Qt did not recreate the context
  (`initializeGL` did not run again); `initializeGL` already handles a second run, which is
  the path Windows and macOS may take. Not tested there.
- **Memory.** With these tiny parts, an open viewport costs about 1 MB with a shared driver
  and 2 MB with its own, once Mesa's caches are warm (the first round costs 60 to 90 MB
  either way, Mesa and shader warm-up). Closing every tab gives all of it back: over ten
  rounds of opening and closing six tabs, the memory left after closing falls to 0, so there
  is no per-tab leak. A real model's mesh, not the viewport, dominates a tab's cost.

**Decision (reversed in 1.7.1):** share one driver (decision 2 stands). Untested: Windows and macOS (CI does not
run the render tests there), and a real GPU driver, where each context costs more than with
llvmpipe; check on the Windows machine with Phase 3.

**Reversed after 1.7.0 (2026-11-30).** On Windows with Intel Iris Xe, opening a file crashed:
the new tab's viewport, on the shared driver, made OCCT's `OpenGl_Window` call `wglShareLists`
from the first viewport's context to Qt's new one. Qt has already created objects in that
context (and `AA_ShareOpenGLContexts` already shares it), so the driver refuses with
`ERROR_INVALID_OPERATION` and OCCT throws. Each tab now creates its own driver (about 1 MB more
per tab, per the numbers above), and `initializeGL` turns an OCCT failure in `SetWindow` into
the viewport's GL error instead of an uncaught exception. `OcctViewport` still takes an optional
driver, and `MultiViewportTest` still covers both modes.

### Phase 1: extract `ModelTab`, still one model (done 2026-11-30)

`src/app/ModelTab.{h,cpp}` now owns, for the one open model:

- the viewport (on the shared driver `MainWindow` creates) and the render objects: scene,
  PMI, thickness and comparison scenes, section and measure tools, markup scene, and the PMI
  declutter timer with its event filter on the viewport;
- the PMI model;
- the per-model store data (path, saved views, materials, part colors, markup), with
  `loadStoredData` / `saveStoredData` and a `store*` call per feature;
- view state: transparent parts, the check highlight, the exploded state and layout
  (`explodeLayout`, `cannotExplode`, `applyExplode`).

`MainWindow` keeps everything that touches the window (status bar, message boxes, panels,
actions) and reaches the model through `_tab`. `MainWindow::connectTab(ModelTab*)` makes every
connection from a tab's objects to the window, which Phase 3 calls once per new tab. The
connection order the markup scene relies on is kept: `ModelTab` forwards the viewport's
`selectionChanged` as `viewportSelectionChanged` before `createMarkupScene` is called.
View > Fit All, Perspective Projection and Show Frame Rate act on the current tab's viewport
when triggered, rather than being bound to one viewport.

Still in `MainWindow`, moved later: the background jobs and their results (Phase 4) and the
panels' contents (Phase 2). No behavior change; the 29 `app.main_window` tests and the rest of
ctest pass unchanged, and the app opens and shows the NIST CTC 01 model with its PMI as before.

### Phase 2: panels that can be rebound (done 2026-11-30)

- **Measurements:** `MeasurementsPanel::State` with `state()` / `setState()`: the results, their
  ids and checkboxes, the next id (so a tab's witnesses never share an id), the current row,
  the expanded rows and the hint. `setState` emits `currentChanged` and `displayChanged` once.
- **Section:** `SectionPanel::setModel(SectionModel*)` and `setTool(render::SectionTool*)`
  (the panel owns the adapter `setTool` makes). The panel re-reads the planes, stops hearing
  from the previous model, and emits nothing.
- **PMI:** `PmiPanel::Filter` with `filter()` / `setFilter()`: the filter text and kind.
  Visibility and selection need no new state: each tab's `PmiScene` keeps them
  (`visibleIds()`, `highlighted()`), and the panel's `setVisible` / `selectPmi` show them.
- **Assembly tree:** each `ModelTab` owns its `AssemblyTreeModel` and `AssemblyFilterProxy`.
  `MainWindow::showTreeOf(ModelTab*)` puts a tab's tree in the dock and reconnects the new
  selection model. Expansion and the filter text are saved and restored in Phase 3.
- **Properties, Import Messages, unit:** each `ModelTab` keeps an `ImportSummary` (stats, load
  time, message lines, file unit); `MainWindow::showImportSummaryOf(ModelTab*)` shows it.
- **Geometry Check, Clashes, Wall Thickness, Comparison, Exploded View, Markup:** their existing
  calls already restore them (`setResult` / `setRunning` / `clear`, `setCurrentIndex`,
  `ThicknessPanel::setLimits`, `ExplodePanel::setDistance` / `setExploded` / `setAvailable`,
  `MarkupPanel::setMarkup`); the results to restore move onto the tab in Phase 4. Two things to
  decide then: "Show unchanged" in the Comparison panel and the explode distance, today one
  value for the app (exploded-view design, decision 2), become per tab so that a tab coming
  back shows the distance its parts are at.
- Tests: `stateRoundTripsThroughAnotherModel` (Measurements), `setModelFollowsAnotherModel`
  (Section), `filterSurvivesAnotherModel` (PMI).

### Phase 3: tabs (done 2026-11-30)

- **Layout.** The central widget is a `QStackedWidget`: the empty page, or a `QTabWidget`
  (`modelTabs`: document mode, closable, movable, middle elide, the full path as tooltip). The
  empty page is a `ModelTab` without a model (`emptyModelTab`) carrying the "Open a STEP file"
  hint. Its viewport initializes at startup, as the one viewport did before, so the OpenGL check,
  Help > Graphics Information and `openFileWhenReady` work as they did, and the current tab
  (`MainWindow::currentTab()`) is never null.
- **Opening.** Open, Recent, drag-and-drop (now several files), and command-line paths (now all
  of them) go through `openFile`: a file already open shows its tab; while an import runs the
  others queue (`_openQueue`), each later opening in its own tab, and a file asked for twice is
  opened once. The tab is created when its import succeeded (`createTab`: connected, with the
  window's preferences, units, frame-rate overlay and current display style) and loaded at once;
  `OcctViewport::fitAll` now waits for the view's first `initializeGL` when called before it.
- **Switching** (`activateTab`): `leaveTab` saves the panels into the tab's
  `ModelTab::PanelState` (measurements, PMI filter, tree filter and expanded rows, explode
  distance, "Show unchanged") and ends a face pick; `enterTab` puts the new tab's state back
  into every panel, re-checks the menu items that follow a tab (`syncActionsToTab`: measure
  mode, Section View, Exploded View, Sketch, Show Markup, Perspective, display style, PMI
  labels, Wall Thickness), and updates the title, saved views, unit and crash context.
  **Per tab now:** the explode distance (new tabs start at 50 %) and the Comparison panel's
  "Show unchanged", as well as everything the tab's own objects keep (section planes, exploded
  state, measure mode and witnesses, sketching, PMI visibility, camera, display style).
  **Until Phase 4:** the check results (Geometry Check, Clashes, Wall Thickness, Comparison) are
  ended when their tab is left, as they were when another file replaced the model.
- **Closing.** File > Close (`Ctrl+W`), the tab's ×, and a middle click close one tab; the right
  neighbor, else the left one, becomes current. File > Close All (`Ctrl+Shift+W`). View > Next
  File / Previous File (`Ctrl+Tab`, `Ctrl+PgDown` / `Ctrl+Shift+Tab`, `Ctrl+PgUp`) wrap around.
- **Window-wide:** preferences, measure units and the frame-rate overlay apply to every tab.
- **Tests.** The `app.main_window` tests reach the view and tools through `currentTab()`;
  tests that relied on "opening a file again replaces the model" now open a second file. New:
  `tabsKeepEachFilesState` and `tabsOpenInTurnAndCloseToTheirNeighbor` (queue, duplicate,
  neighbor on close, middle click, Previous File wrapping, Close All with a running check).

### Phase 4: background jobs per tab (done 2026-11-30)

- **Per tab.** `ModelTab::Checks` holds each check's job, progress, result and the row its
  panel showed: Geometry Check (result, checked model), Clashes (result, checked model, parts
  and options for Check Again), Wall Thickness (the panel's limits; the result is in the tab's
  `ThicknessScene`) and Comparison (other file, error; the result is in the tab's
  `ComparisonScene`). The jobs are children of their tab, so closing a tab cancels its checks
  (`~ModelTab` deletes them first: each cancels and waits).
- **Running in the background.** A check keeps running when its tab is left. Progress and the
  finish handlers are bound to the tab the check started on (`onGeometryCheckFinished(ModelTab*)`
  and so on, through a `QPointer`), store the result on that tab, and update the panels only if
  it is current. The status bar names the file when the tab is not shown
  ("main.step: 3 clashes ...", `aboutTab`). The crash report's activity line counts checks
  running in any tab.
- **Switching.** `leaveTab` no longer ends checks: it saves the rows chosen in the four panels
  and the thickness limits. `enterTab` calls `showChecksOf`, which shows a running check's
  progress, a finished one's result and row, a comparison's error, or the idle panel, with the
  panels' signals blocked so that restoring a row does not zoom or redraw a highlight (the
  tab's highlight is still in its scene). Wall Thickness stays checked for a tab whose
  measurement runs or is shown.
- Test: `checksRunPerTabAndKeepTheirResults` starts all three checks on one file, shows the
  other file at once, and checks that they finish into the first file's tab only, are announced
  with its name, and come back with their rows when its tab is shown again.

### Phase 5: polish and docs (done 2026-11-30)

- **Tab menu** (right click on a tab, `MainWindow::showTabMenu`): Close, Close Others
  (`closeOtherTabs`), Close Tabs to the Right (`closeTabsToTheRightOf`), Copy Path, and Show in
  Folder: Explorer with the file selected on Windows, Finder (`open -R`) on macOS, the folder in
  the file manager on Linux, which has no common way to select a file. Each acts on the tab
  clicked, which need not be the current one. Test: `tabMenuClosesOthersAndCopiesThePath`.
- **Docs:** `docs/user-guide.md` (Opening files, a new "Working with several files", the panels
  that used to clear on opening another file, the explode distance, the shortcut table),
  `CHANGELOG.md` under `[Unreleased]`, the README's controls, `docs/PLAN.md` (M12), and a note
  in the exploded-view design that the distance is now per file.
- **Still to do by hand:** open several large files on the Windows machine with a real GPU
  (memory per tab, switching speed), and Show in Explorer / Show in Finder on those systems.

## Tests

`tests/app/test_main_window.cpp` (label `render`) uses `findChild<OcctViewport*>()`,
`findChild<MeasureTool*>()` and `findChild<SectionTool*>()`, which become ambiguous with
several tabs. Add `MainWindow::currentTab()` (and `ModelTab::viewport()`, `measureTool()`,
`sectionTool()`) and switch those lookups to it. New cases:

- Open A and B: two tabs, B current, title names B.
- Measure in A, switch to B: Measurements panel empty; back to A: the measurement and its
  witness are there.
- Section plane in A only; B has no clip planes; the Section panel follows.
- Exploded in A, not B; Exploded View panel and action follow.
- Open A again: still two tabs, A current.
- Close the current tab: the neighbor becomes current; close the last: empty hint, actions
  disabled.
- Start a clash check in A, switch to B before it ends: B's Clashes panel stays empty; A's
  shows the result when made current.
- Drop two files: both open, in order.
- Closing a tab with a running job does not crash (ASan job in CI if available).

## Risks

- **Memory.** Every open tab keeps its model, triangulation and GL buffers. Large assemblies in
  several tabs can exhaust a 4 GB reference machine (PLAN §2a). Mitigation: measure in Phase 3
  with the benchmark models in `tools/`; if needed, a later option to release the GL buffers of
  hidden tabs. No tab limit for now.
- **Size of the Phase 1 refactor.** It touches most of `MainWindow.cpp`. Keep it mechanical,
  with no behavior change, so review is a move check.
- **Signals reaching a closed tab.** Every connection from a tab's objects to `MainWindow`
  uses the tab as context object, so deleting the tab drops them (the same class of bug
  `~MainWindow` guards against today).
- **macOS drawable choice** (TODOS, Viewport) applies to every tab's viewport; still untested
  on real hardware.

## Out of scope (planned later, see `TODOS.md`)

- Restoring the open tabs at the next start.
- Side-by-side (split) views of two tabs, with optionally linked cameras.
- Measuring between two files.
- Tearing a tab off into its own window.
- Building a new model from instances of open models (see below).

## Later: what this design must not block

These come after tabs. They are not built here, but Phases 1 to 4 keep them possible:

- **Side-by-side views and tear-off windows.** Keep "the model" and "a view of it" apart inside
  `ModelTab`: the loaded model, its store data and its job results in one object, the
  viewport and per-view state (camera, section planes, selection) in another. A split view or
  a torn-off window is then a second view on the same model, and the panels follow whichever
  view has focus (`activateTab` becomes "activate view"). Moving a `QOpenGLWidget` to another
  top-level window recreates its GL context, so `OcctViewport` will need to re-initialize its
  OCCT view on `aboutToBeDestroyed` / `initializeGL`; the Phase 0 spike should note what that
  takes.
- **Measuring between two files.** A measurement whose two picks come from different models
  needs one coordinate frame for both: either both models shown in one view (side by side in
  one scene, each with a placement), or a placement per tab. Keep `core::Measurement` free of
  any "one model" assumption; picks already carry world points.
- **Building a new model from instances (a simple 3D assembly editor).** A new or existing
  tab holds an *assembly being edited*: instances of parts or sub-assemblies taken from open
  models, each with its own placement (move, rotate, snap to faces/edges), saved as a new STEP
  file (XCAF document written with `STEPCAFControl_Writer`, keeping names, colors and, where
  possible, PMI). Implications for this design: a `ModelTab`'s model must not have to come
  from a file (an "Untitled" tab, with a save path chosen later and a "modified" mark on the
  tab), closing such a tab *does* need a "save changes?" prompt (decision 6 then gets an
  exception), and `SceneManager` / `AssemblyIndex` will need to accept a model that changes
  after load. That last point is the largest change and needs its own design.
