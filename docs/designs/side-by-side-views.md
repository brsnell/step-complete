# Side-by-side views

Status: APPROVED (2026-12-01); built in Phases 1 to 4 for v1.8 (M13), not released yet

## What

The 3D area can be **split into two panes**, side by side or one above the other. Each pane has
its own tab bar and shows one open file, so two files are on screen at once. One pane is
**active**: the docks, menus, window title and status bar follow the file it shows, as they
follow the current tab today. **View > Link Cameras** makes the two views turn, pan and zoom
together.

## Why

Users compare two revisions of a part, or look at a mating part while measuring another
(`TODOS.md`, Multiple files). With tabs they switch back and forth and compare from memory.
Two views on screen, turned the same way, make the comparison direct.

## Scope (decided 2026-12-01)

- **In:** two files in two panes, and linked cameras that match **orientation and zoom**: both
  views show the same world point at the same scale, so two revisions of a part overlap exactly
  and mating parts line up where they sit in their files.
- **Out (later, see the end):** two views of the *same* file, more than two panes, dragging a tab
  from one pane to the other, measuring between the two files.

## Decisions

1. **At most two panes.** View > **Split Right** (`Ctrl+\`) and **Split Down** split the 3D area
   with a `QSplitter` (horizontal or vertical). With two panes these become **Unsplit**
   (`Ctrl+\` again), which moves every tab back into one pane, keeping their order: the active
   pane's tabs first. The splitter starts at 50/50 and is not saved (no session restore; tabs
   are not restored either).
2. **A file lives in one pane.** A `ModelTab` owns one viewport, and a widget has one parent, so
   a file cannot be in both panes (two views of one file need the model/view split; see Later).
   - **Splitting with two or more tabs** moves the current tab into the new pane; the pane it
     left shows its neighbor (the right one, else the left, as closing does).
   - **Splitting with one tab** opens an empty second pane holding the "Open a STEP file" hint;
     it becomes active, so the next Open lands there.
   - **Move to Other Pane**, in the tab menu (right click on a tab) and in View
     (`Ctrl+Alt+\`), moves a tab across. Splitting is implied when there is one pane.
   - **Closing the last tab of a pane** unsplits: the other pane fills the area. An empty pane
     exists only right after Split with a single file; Unsplit or opening a file there ends it.
3. **The active pane.** It is the pane last clicked, or whose tab bar was used. A thin accent
   line along the top of its tab bar marks it (the palette's highlight color); the other tab bar
   is drawn as today. A mouse press in the other pane's view makes it active **and** acts as an
   ordinary press in that view (orbit, pick, measure with that file's own tool). Each file's
   tools are already its own (multiple-files design, decision 2), so a click never acts on the
   wrong model. Activating a pane is `activateTab(that pane's current tab)`: everything Phase 3
   of the tabs work restores (panels, actions, title, saved views, crash context) follows.
4. **Opening** (Open, Recent, drop, command line) adds the tab to the active pane. A file that
   is already open shows its tab, in whichever pane it is, and makes that pane active.
5. **Navigation inside a pane.** Next File / Previous File (`Ctrl+Tab`, ...) cycle the active
   pane's tabs. File > Close (`Ctrl+W`) closes the active tab; Close All closes both panes; the
   tab menu's Close Others and Close Tabs to the Right act on the clicked tab's pane only.
   New: **View > Other Pane** (`F6`) makes the other pane active, for the keyboard.
6. **Link Cameras** (View menu, `Ctrl+Shift+L`, checkable, off at start, not saved):
   - **What follows:** the whole `CameraState` (eye, center, up, projection, scale or field of
     view). `CameraState` already leaves out the aspect ratio, so panes of different shapes keep
     the same centre and the same model units per pixel of height.
   - **When it is turned on,** the other view takes the active view's camera.
   - **While on,** any camera change in either view (orbit, pan, zoom, Fit All, standard views,
     the view cube's animation, a restored saved view, Perspective) is applied to the other view
     in the same frame or the next. The other view's file keeps everything else (section planes,
     explode, display style, selection).
   - **A file shown in a pane while linked** (switching tabs, opening, moving a tab) takes the
     camera of the view it is linked to. So, while linked, coming back to a file does not find
     its old camera: linking is a statement about the two views, not about the files. Unlinking
     leaves both cameras where they are.
   - **Unsplit turns it off** (there is nothing to link).
   - **Fit All** fits the active view's model; the other view follows. A **Fit Both** is not
     added: two revisions of one part have the same extents, and mating parts are in one
     frame already; if users ask, it fits the union of both bounding boxes.
7. **Window-wide things stay window-wide.** Preferences, units and the frame-rate overlay apply
   to every view, as today. Export Image exports the active view (both views in one image is
   out of scope).
8. **Both shown views render.** Today only the current tab renders; with a split, both panes'
   current tabs do. Tabs hidden behind them still do not.

## Design

### `TabPane` (new, `src/app/TabPane.{h,cpp}`)

A `QWidget` holding one `QTabWidget` (the settings `modelTabs` has today: document mode,
closable, movable, middle elide, tooltip, the middle-click filter and context menu) and the
empty-pane hint. It draws the active-pane accent and forwards the tab widget's signals with
itself as the sender. The first pane keeps the `objectName` `modelTabs` on its tab widget (tests
look it up); the second is `modelTabs2`. Panes are `paneA` and `paneB`.

```cpp
class TabPane : public QWidget {
  Q_OBJECT
public:
  QTabWidget* tabs() const;
  ModelTab* currentTab() const;           // null while empty
  std::vector<ModelTab*> modelTabs() const;
  void setActive(bool active);            // the accent line
Q_SIGNALS:
  void activated(TabPane* pane);          // a click on its tab bar, or a press in its view
  void currentChanged(ModelTab* tab);
  void closeRequested(ModelTab* tab);
  void menuRequested(ModelTab* tab, const QPoint& globalPos);
};
```

### `MainWindow`

- The tabs page of `_pages` becomes a `QSplitter` holding `_paneA` and, while split, `_paneB`
  (deleted on Unsplit; its tabs are re-parented into `_paneA` first, which keeps each viewport's
  GL state: the tabs spike showed a `QOpenGLWidget` moved between parents keeps rendering, and
  `initializeGL` handles a second run where the platform recreates the context).
- `_activePane`; `paneOf(ModelTab*)`; `allTabs()`, `tabForPath()`, `openTabCount()` cover both
  panes. Every place that reads `_tabs` today goes through the active pane or these helpers.
- `activatePane(TabPane*)` = mark it, then `activateTab(pane->currentTab())`. `activateTab`
  stays the one entry point for "the docks follow this file".
- A press in a view: `ModelTab` already filters its viewport's events (PMI declutter); it emits a
  new `viewPressed()` on `MouseButtonPress`, before the viewport handles it. The window
  activates that tab's pane synchronously, so the panels are rebound before the press reaches
  the tools.
- `closeTab` looks for the neighbor in the tab's own pane; an emptied pane unsplits.

### Linked cameras (`src/app/CameraLink.{h,cpp}`)

- `render::OcctViewport` gets `Q_SIGNAL void cameraChanged()`, emitted at the end of
  `handleViewRedraw` when `cameraState()` differs from the state last reported. Changes made
  through `setCameraState` update that "last reported" state first, so applying a linked camera
  does not echo back. (`fitAll`, `setStandardView` and `setPerspective` do emit: a Fit All in one
  view must reach the other.)
- `CameraLink` (an `QObject` owned by the window) holds two `QPointer<OcctViewport>`s;
  `setViews(a, b)` reconnects. On `cameraChanged` from one it calls
  `other->setCameraState(source->cameraState())`. The window calls `setViews` whenever a pane's
  current tab changes, and `nullptr` when unsplit or unlinked.
- Comparing two `CameraState`s uses a tolerance relative to the scene size, so float noise from a
  redraw does not count as a change.

## Implementation plan

Each phase is one PR, green on CI.

### Phase 1: panes, still one (done 2026-12-01)

`TabPane` (`src/app/TabPane.{h,cpp}`) holds the tab widget (`modelTabs`) with its settings,
middle-click close and context menu, and reports them as `currentChanged`, `closeRequested` and
`menuRequested`, each naming the `ModelTab`. The window's tabs page is a `QSplitter`
(`modelPanes`) holding one pane (`paneA`); `MainWindow` reaches tabs only through `_activePane`,
`panes()`, `paneOf()` and `allTabs()`, and closing, Close Others, Close Tabs to the Right, Next and
Previous File and the tab menu act on the tab's own pane. The `app.main_window` tests pass unchanged.

One bug surfaced and is fixed: `OcctViewport::fitAll` used OCCT's window size from the last frame,
so a view resized since then (the first file opened, whose view initialized at a default
200 × 150 before the new pane was laid out) was fitted with the wrong aspect ratio and drawn too
large. A fit now tells OCCT the widget's size first, and a fit asked for before the view existed
runs on its first frame rather than in `initializeGL`.

### Phase 2: split (done 2026-12-01)

View > Split Right (`Ctrl+\`), Split Down, Unsplit (`Ctrl+\` while split), Move to Other Pane
(`Ctrl+Alt+\`, also in the tab menu) and Other Pane (`F6`); `MainWindow::splitView`, `unsplit`,
`moveToOtherPane`, `activatePane`. The second pane (`paneB`, tab widget `modelTabs2`) is created
on split and deleted later on unsplit (unsplitting can run inside one of its own signals, when its
last tab is closed on its bar). The active pane shows a 2 px accent in the palette's highlight
(`activePaneAccent`) while split; an empty pane shows the open hint (`emptyPaneHint`).
`ModelTab::viewPressed` (its viewport's event filter, ahead of the view and the tools) and a
press on a pane's tab bar or hint make that pane active. A drop opens into the pane dropped on.
`activateTab` makes the tab's pane active; the empty page shows only while nothing is open and
the area is not split. Tests: `splitMovesTheCurrentFileAcrossAndTheDocksFollowTheActivePane`,
`splitWithOneFileMoveAndUnsplit`; the tab menu test counts the new item.

### Phase 3: Link Cameras (done 2026-12-01)

- `OcctViewport::cameraChanged` is emitted at the end of `paintGL` when the camera differs
  (`CameraState::approximatelyEquals`, a billionth of the view's size) from the one last
  reported; the first frame only records it. `OcctViewport::followCamera` sets a linked camera
  and records it as reported, so it does not echo back, and skips small parts until 250 ms after
  the last move (the culling the view's own orbiting uses). `setCameraState` stays reported, so a
  restored saved view reaches the other view; it also cancels a fit still waiting for the first
  frame.
- `CameraLink` (`src/app/CameraLink.{h,cpp}`) links two views; `link(leader, follower)` copies
  the leader's camera first. `MainWindow::updateCameraLink`, called whenever a pane's shown file
  may change (activating, closing, moving, unsplitting), links the two shown views while
  View > Lin&k Cameras (`Ctrl+Shift+L`, enabled while split) is on: the newly shown view follows,
  or, when the link is turned on, the view that is not active. A file opened beside a linked
  view takes its camera after its first fit (`CameraLink::resync`). Unsplit turns it off.
- Tests: `cameraChangedReportsMovesButNotFollowedCameras` (`render.viewport_smoke`) and
  `linkedCamerasFollowEachOther` (`app.main_window`; `CameraLink` lives in `sc::app`, which the
  render tests do not link). Not measured yet: two views redrawing on the reference machine
  (Risks).

### Phase 4: docs (done 2026-12-01)

`docs/user-guide.md` (a "Comparing two files side by side" section under Opening files, the View
menu, the shortcut table, the tab's menu, the items without shortcuts), the README's status line
and controls, `docs/PLAN.md` (M13, v1.8, built and not released), `TODOS.md` (this item built,
with the hands-on checks still open, and a new "Two views of one file" entry), and
`CHANGELOG.md` under `[Unreleased]` (written in Phases 2 and 3).

## Tests

- `render.viewport_smoke`: `cameraChanged` fires once after an orbit and not after
  `setCameraState`; two linked viewports (`CameraLink`) agree after an orbit, a Fit All and a
  standard view in either one, and stop following after `setViews(nullptr, nullptr)`.
- `app.main_window` (label `render`):
  - `splitMovesTheCurrentFileAcross`: open A, B; Split Right: two panes, B on the right and
    active, A on the left; title names B.
  - `panelsFollowTheActivePane`: measure in A, section plane in B; pressing in each view
    switches the Measurements and Section panels to that file, and the measurement stays with A.
  - `openingGoesToTheActivePane`, and an already open file activates its pane.
  - `closingTheLastTabOfAPaneUnsplits`, and Unsplit keeps every tab in order.
  - `linkedCamerasFollowEachOther`: link, orbit A's view, B's camera equals A's; switch B's pane to
    C: C takes the camera; unlink and orbit: B stays.
- Each phase keeps the existing tests green; `tabsKeepEachFilesState` and
  `checksRunPerTabAndKeepTheirResults` run once more with a split to show that per-file state
  and background checks do not care which pane a file is in.

## Risks

- **Two views rendering** doubles the GPU work while split, and the reference machine (Intel HD
  520) is the target (PLAN §6: ≥ 15 fps orbiting 5M triangles). Linked orbiting redraws both.
  Mitigation: the other view's redraw is the ordinary `update()` (coalesced by Qt), and
  small-object culling while navigating (`setNavigating`) is applied to the linked view too.
  Measure with the benchmark models in `tools/` under llvmpipe and note it in
  `docs/performance.md`; check by hand with the reference-machine item in `TODOS.md`.
- **Re-parenting a viewport** on split, move and unsplit. The tabs spike moved a viewport to
  another window and back on X11 without a new context; Windows and macOS may recreate it, which
  `initializeGL` handles but CI does not run there. Check by hand on the Windows machine before
  release, together with the open multiple-files hands-on items.
- **Wrong-file clicks.** The activation-before-press order (decision 3) is what keeps a click in
  the other pane from reaching the active file's panels. It gets its own test.

## Later (not in this design; keep possible)

- **Two views of one file.** A second camera on the same model (for example front and iso).
  OCCT supports several `V3d_View`s on one `V3d_Viewer` and `AIS_InteractiveContext`, so this
  splits `ModelTab` into the model (viewer, context, scene, PMI, store data, checks) and views
  (`V3d_View`, camera, overlays). Section planes are per view in OCCT and selection is per
  context: both need a decision then. Nothing here blocks it: `TabPane` holds widgets, and a
  second view of a file would be a second widget in the other pane.
- **More than two panes**, and **dragging a tab between panes** (Qt's tab bars do not drag
  between widgets; it needs a custom drag).
- **Measuring between two files:** linked cameras do not give the two models one coordinate
  frame; that item keeps its own design.
- **Tear-off windows** reuse `TabPane`: a torn-off window is a pane in another top-level window.
