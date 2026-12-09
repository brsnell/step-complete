# Changelog

All notable changes to STEP Complete. The version lives in `VERSION`; a release is the
tag `v<VERSION>`, which builds the packages and publishes a GitHub Release.

## [2.1.0] - 2026-12-09

### Changed
- **One window:** opening a file from the file manager (double-click, a multi-selection, "Open
  with") or the command line while STEP Complete is running now opens it in a new tab of the
  running window and brings that window to the front, instead of starting another copy. Windows
  and Linux started a new window every time; macOS already behaved this way.
  `StepComplete --new-instance` starts a separate window anyway.
  [Design](docs/designs/single-instance.md).

## [2.0.0] - 2026-12-01

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Assembly editor, the reason for 2.0: STEP Complete now writes STEP, for assemblies it builds
  (never for a file you opened). [User guide](docs/user-guide.md#11-building-an-assembly),
  [design](docs/designs/assembly-editor.md).
  - **Starting an assembly:** File > New Assembly (`Ctrl+N`) opens an untitled assembly in a
    tab, and File > Edit as New Assembly copies the current model into one. The file itself is
    never changed.
  - **Adding parts:** Edit > Add to Assembly (also in the right-click menus) copies the selected
    parts and sub-assemblies into an open assembly or a new one, where they sat in their file.
    Rows can also be dragged from the Assembly tree onto an assembly shown in the other pane.
    Edit > Insert File copies a whole file in without opening it.
  - **Editing:** Duplicate (`Ctrl+D`) and Delete act on the selected instances, and Edit > Undo
    and Redo step through every change.
  - **Placing:** the Placement panel shows the selected instance's position and rotation,
    relative to its assembly or the world; type new values, or Move by and Turn by any number of
    instances. Handles in the 3D view move and turn the selection by dragging, in 1 mm and 15°
    steps (hold Shift while dragging to move freely). A click in an assembly's view selects the
    whole instance.
  - **Mating:** Edit > Mate (`J`) moves a part so that a face, axis or point of it meets one of
    another part: two flat faces face each other, two cylinders, edges or circles share an
    axis, two corners or centres meet. Its offset and Flip can be changed in the Placement
    panel right after.
  - **Sub-assemblies:** Edit > Group (`Ctrl+G`) and Ungroup (`Ctrl+Shift+G`), Rename (`F2`) and
    Rename Definition, and dragging rows onto a sub-assembly in the Assembly tree. Make Unique gives
    one copy of a shared sub-assembly its own definition, so editing inside it leaves the other
    copies alone.
  - **Patterns:** Edit > Pattern copies the selected instances in a row, a grid, or around an
    axis (the whole circle or a set angle), with a preview in the view before OK.
  - **Saving:** File > Save (`Ctrl+S`) and Save As (`Ctrl+Shift+S`) write a STEP file in
    millimetres or inches. Names, colors, layers and materials are kept; PMI is not copied.
    An assembly holding a part from a mesh file (STL, OBJ, glTF) is saved as AP242, which older
    CAD software may not open.
  - **Closing:** Close, Close All and Quit ask before discarding unsaved changes.
  - **Reopening:** a file saved this way opens as an assembly again.

### Changed
- File > Quit closes the window, so it asks about unsaved assemblies first.
- The open-file cache re-reads each file once (it now also stores which program wrote a STEP
  file).
- Building from source needs OCCT 8.0 or newer, the version the packages have always used. Ubuntu's
  OCCT 7.6 is no longer supported; the README's Linux quick start installs a prebuilt OCCT 8.0.1
  for Ubuntu 24.04 instead. The packages do not change.

## [1.8.0] - 2026-12-01

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Two open files side by side: View > Split Right (`Ctrl+\`) or Split Down shows a second pane
  with its own tabs; Move to Other Pane (`Ctrl+Alt+\`, also on a tab's menu) moves a file across,
  and Other Pane (`F6`) or a click in a view makes that side current. The docks and menus follow
  the current side. Unsplit (`Ctrl+\` again), or closing a side's last file, goes back to one.
- View > Link Cameras (`Ctrl+Shift+L`): while split, both sides turn, pan and zoom together, so two
  revisions of a part overlap exactly. A file brought into view on either side takes the linked
  camera.

### Fixed
- Fit All could zoom the model too far in or out when the 3D view had been resized since it
  last drew a frame (for example, the first file opened after the window was laid out).

## [1.7.1] - 2026-11-30

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols.

### Fixed
- Windows: opening a file could crash with "OpenGl_Window::CreateWindow: wglShareLists failed"
  (seen on Intel Iris Xe). Each tab's 3D view now has an OpenGL driver of its own instead of
  sharing one, and if OCCT still cannot attach to the window the view reports the error
  instead of aborting.

## [1.7.0] - 2026-11-30

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Several files open at once, one tab each across the top of the 3D view
  ([design](docs/designs/multiple-files.md)). Opening a file adds a tab (opening one already
  open shows its tab); close one with the tab's ×, a middle click or File > Close (`Ctrl+W`),
  or all with File > Close All (`Ctrl+Shift+W`); switch with View > Next File and Previous File
  (`Ctrl+Tab`, `Ctrl+Shift+Tab`). A tab's right-click menu has Close Others, Close Tabs to the
  Right, Copy Path and Show in Folder.
- Each file keeps its own measurements, section planes, exploded view and distance, PMI view,
  Assembly tree filter and selection, markup, camera and display style, and the results of
  Check Geometry, Check Clashes, Wall Thickness and Compare With. Those checks keep running in
  the background while another file is shown.
- Dropping several files, or naming several on the command line, opens them all, one after the
  other.

### Changed
- Opening a file no longer closes the one open: it opens in a new tab. A file asked for while
  another loads waits its turn instead of cancelling that import.

## [1.6.0] - 2026-11-30

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Measuring with a section view: with Cap on, a click on a cut face measures that face (the
  part's cross-section, reported as "Section face"), and Point to Point snaps to its corners and
  edges. It used to measure the hidden wall behind the cap.

### Fixed
- A section plane's handle no longer swallows clicks while measuring, picking a face for a plane
  or placing a note: the click reaches the part behind it. Clicks through a handle used to do
  nothing.

## [1.5.0] - 2026-11-26

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Part colors (View > Part Color, `C`): give the selected parts a color of your own, for the
  whole part over the file's colors; View > Reset Part Color gives them the file's colors back.
  The colors are kept with the model (never in the file), come back when it is opened again and
  appear in image export.

### Fixed
- Exploded view: PMI defined on an assembly now moves with the part it applies to (it stayed
  where the assembled part was), and PMI relating two parts is hidden while they are apart. A
  part that also holds an untrimmed reference plane now moves apart like any other. Exploding
  says which tools it turned off, and a model whose parts cannot move apart says so once
  instead of on every move of the slider.

## [1.4.0] - 2026-11-26

Windows installer and portable zip, Linux AppImage, and the Windows debug symbols. The macOS DMGs
are still built but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Exploded view (View > Exploded View, `Shift+E`): parts move apart so the assembly's structure
  is easy to see. Each part moves away from the center of its assembly and each sub-assembly
  moves as a unit; the Exploded View panel sets the distance live and collapses it. PMI and
  markup move with their part. Measuring, the section view, wall thickness, comparison and the
  check highlights work on the assembled model, so they put the parts back first.
- Crash reports: if the app crashes it saves a report on the computer (the cause, the call
  stack, versions, graphics driver and what it was doing; never file names) and, on Windows, a
  minidump. The next start shows the report and can open a GitHub issue with it filled in, for
  the user to review and submit; nothing is sent automatically. Help > Crash Reports opens the
  folder, and `--no-crash-handler` turns it off.
- Windows releases publish the debug symbols (`*-windows-x64-symbols.zip`) for reading
  minidumps.

## [1.3.0] - 2026-11-23

Windows installer and portable zip, Linux AppImage. The macOS DMGs are still built but held
back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Markup menu: notes pinned to a clicked face (Add Note, `Ctrl+Shift+N`) and freehand sketches
  drawn over the model (Sketch, `Ctrl+Shift+K`). They are kept with the model's own data, never
  in the model file, come back when the file is opened again, hide with their part and appear in
  image exports. The Markup panel lists, edits and deletes them; Export Markup and Import Markup
  share them as a `.scmarkup` file.

## [1.2.0] - 2026-11-23

Windows installer and portable zip, Linux AppImage. The macOS DMGs are still built but held
back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- File > Compare With: opens another revision of the model and colors what changed: changed parts
  by their deviation (with a legend), moved, added and unchanged parts by kind, and removed parts
  as ghosts. Parts pair by their place in the tree, then by shape and by name. The Comparison
  panel lists the differences with their largest deviation, and the tolerance can be changed.
- The wall thickness view shows a selected part's bounding box instead of painting it over.
- Mesh files open: STL (ASCII or binary), OBJ with its colors, and glTF/GLB with names, colors and
  the node hierarchy. glTF's metres and Y up become millimetres and Z up; STL and OBJ are taken as
  millimetres. Mass properties and wall thickness use the triangles; the exact measuring tools
  and the geometry and clash checks are off for mesh files, and the status bar says so.
- IGES files (`.igs`, `.iges`) open like STEP files, with part names, colors, layers and the
  file's unit, and every measuring and checking tool works on them. The format comes from the
  file's content, so a misnamed file still opens; Properties shows it. IGES joins "Open with" on
  Windows, macOS and Linux without becoming the default program.
- Measure > Wall Thickness: colors the selected or visible parts by local wall thickness (the ray
  method on a refined display mesh, computed in parallel in the background), with a legend, a
  readout of the thickness under the cursor, and thin and thick limits in the Wall Thickness
  panel that recolor at once.
- Measure > Check Clashes: finds parts that overlap (with the overlap volume), and optionally
  parts that touch or come closer than a clearance, among the selected or visible parts. A
  bounding-box pass keeps large assemblies quick, and pairs are checked in parallel in the
  background with Cancel. The Clashes panel lists each pair; choosing one selects both parts and
  highlights the overlap, gap or contact in red, and double-clicking zooms to it.

## [1.1.0] - 2026-11-22

Windows installer and portable zip, Linux AppImage. The macOS DMGs are still built but held
back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Measure > Check Geometry: checks the selected or visible parts for invalid geometry (OCCT's
  shape checker), open shells (solids with a gap) and edges shorter than 0.001 mm, in the
  background with Cancel. The Geometry Check panel lists each problem; selecting one highlights
  it in red in the 3D view and double-clicking zooms to it.
- File > Export Parts List: a CSV bill of materials, one row per unique part with its quantity,
  names, where it is used and the file's attributes, optionally with material, volume, mass and
  size, and a total row. All parts or only the visible ones.
- Measure > Set Material / Clear Material: give parts a material (a preset or a custom density);
  mass properties then report the mass, center of mass and mass moments of inertia, each part
  with its own density. Materials the STEP file declares are used too. Measure > Mass Unit picks
  g, kg or lb. The Properties panel shows a part's material.
- View > Saved Views: save the camera, the hidden parts and the section planes under a name
  (`Ctrl+Shift+V`), restore them from the list, and rename, delete or reorder them. Views are
  kept per file content in the app's data folder, so they survive copies, renames and re-exports.
- Section planes at any angle: each plane's axis list has **Custom**, with X, Y and Z fields for
  the plane's direction, and a **Pick Face** button puts the plane on a clicked flat face
  (facing out of the part; `Esc` cancels).
- File > Export Geometry: saves the visible or selected parts as STL (one file, or one file per
  unique part), OBJ with colors, or glTF/GLB with colors and the assembly structure. Mesh
  quality As displayed, Fine, Extra fine or a custom tolerance; finer meshes are built on a copy,
  so the open model is untouched. Unit choice for STL and OBJ, and Y up (default) or Z up for OBJ.
  Runs in the background with a progress dialog and Cancel.
- Assembly panel: a filter box above the tree (View > Find Part..., `Ctrl+F`) shows only the
  parts and assemblies whose name or product name contains the text, expanded to the matches.
- View > Hidden Line (`L`): a display style with white faces and dark sharp edges and outlines,
  with edges behind faces hidden. Part transparency and section caps work in it.
- Measurements: every successful result has a checkbox, and all checked results are drawn
  in the 3D view at once. The selected one is full orange, the others thinner and paler.
  New results start checked. A Show All / Hide All button sits next to Export CSV.
- Measurements: `Delete` removes the selected results (`Backspace` too on macOS), and the
  list has a right-click menu: Copy, Remove, Show in 3D View, Show All, Hide All, Clear All.

### Changed
- Opening another file or closing the model clears the Measurements list and its markers.
- Pressing `Esc` to stop measuring keeps the results on screen. Closing the Measurements
  panel hides the markers, and reopening it shows them again.
- Removing a result keeps the other rows as they were; older rows no longer fold up when a
  new result arrives.

### Internal
- CI keeps main's vcpkg caches warm: CI also runs on main on Mondays and Thursdays, the Windows
  vcpkg-Qt check runs on main (for dependency changes and weekly), and runs on main are no longer
  cancelled by a newer push. A pull request can only use caches from its own branch or main, and
  an evicted OCCT build cost every job 50 to 75 minutes.
- Release builds enable OCCT's `rapidjson` feature (vcpkg), which its glTF writer needs. RapidJSON
  (MIT) is listed in `THIRD_PARTY_NOTICES.md` and Help > About > Licenses.
- The code follows the naming conventions in `CLAUDE.md` (adapted from Task Complete), checked
  by a clang-tidy job in CI. Renames only: no behavior changes.
- CI and release workflows run on Node 24: `checkout` v7, `cache` v6, `upload-artifact` v7,
  `download-artifact` v8, `action-gh-release` v3. The MSVC setup is a small local action
  (`.github/actions/msvc-env`) in place of `ilammy/msvc-dev-cmd`, which has no Node 24 release.

### Fixed
- Measurement markers redraw at the right size after the window moves to a screen with
  different scaling.
- PMI annotations (lines, arrowheads, labels) redraw at the right size after the window moves
  to a screen with different scaling, keeping which items are shown, the selection and the
  semantic-labels setting.
- Release workflow: cancelling a tag run no longer publishes the release.

## [1.0.0] - 2026-11-15

First release: Windows installer and portable zip, Linux AppImage. The macOS DMGs are built
but held back until they pass a hands-on test on a real Mac (see `TODOS.md`).

### Added
- Open STEP AP203, AP214 and AP242 files, including gzip and zip compressed ones
  (`.stpz`, `.stp.gz`), with an open-file cache for fast reopening.
- Assembly tree, properties, hide / isolate / transparency.
- Measurement on the exact B-rep: entity info, distance, point to point with snapping,
  angle, radius / diameter, and mass properties; copy and CSV export.
- PMI: GD&T, dimensions and datums, saved views, and semantic dimension rendering with
  screen-space decluttering.
- Section view with up to three planes, caps and hatching.
- Image export and view preferences (background, lighting, antialiasing).
- About dialog with system info and the bundled license texts.
