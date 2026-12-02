# Assembly editor

Status: APPROVED (2026-12-01); built in Phases 1 to 7, for v2.0.0 (not released yet)

## What

**File > New Assembly** (`Ctrl+N`) opens an untitled assembly in a tab of its own. The user fills
it with **instances of parts and sub-assemblies taken from open models**, places them by typing a
position, by **dragging a gizmo** in the view, or by **snapping** one part to another (face to
face, axis to axis, point to point). Instances can be grouped into **sub-assemblies**, copied in
**linear and circular patterns**, and every edit can be **undone**. **File > Save** writes the
assembly as a STEP file.

It is a simple 3D assembly editor: it lays out existing parts. It never changes a part's
geometry, and it never edits or overwrites a file the user opened.

## Why

Users want to lay out assemblies from existing parts (a fixture from catalog parts, a layout
from mating parts kept in separate files) without a full CAD package (`TODOS.md`, Multiple
files). With tabs and side-by-side views (v1.7, v1.8) the parts are already on screen; the
missing piece is placing them together and saving the result.

This reverses a non-goal: `docs/PLAN.md` §1 lists "editing geometry or PMI, writing STEP" as out
of scope. Phase 7 updates §1 to: geometry and PMI stay read-only; writing STEP is limited to
assemblies built in the editor.

## Scope (decided 2026-12-01)

- **In:**
  - New assemblies only. An open model can be **copied in** as a starting point, but its file is
    never edited or saved over (decision 1).
  - Placement by **numeric transform**, **drag gizmo** and **snap/mate**.
  - **Sub-assemblies** (group, ungroup, rename, reparent and reorder in the Assembly tree).
  - **Undo/redo** for every edit.
  - **Pattern copies** (linear and circular).
  - Saving as STEP (AP214; AP242 when a part is a mesh, decision 11), in millimetres or inches.
- **Out (Later, at the end):** editing an opened file in place, persistent mates (constraints
  a solver keeps), editing geometry, copying PMI, autosave and recovery, AP242 output.

## Decisions

1. **The editor never writes to a file it did not create.** OCCT's STEP writer drops what the
   viewer reads but the writer cannot write back (semantic PMI, saved views, validation
   properties, and anything it does not understand). Saving over a user's file would lose that
   data without warning. So an assembly tab starts untitled, and a model is copied in with **Add
   to Assembly** or **Edit as New Assembly** (decision 9). **Save** writes only the file the
   assembly was last saved to.
   - **Files STEP Complete wrote** (decision 11's header mark) open as assembly tabs again, so
     the user can keep working on what they built. Every other file opens in the read-only
     viewer, as today.
2. **One editable document per assembly tab.** `core::AssemblyEditor` (new, OCCT only) owns a
   fresh XCAF document with one root assembly named after the tab ("Assembly 1"), and makes
   every change through `XCAFDoc_ShapeTool` and `XCAFDoc_Editor`. After each edit it publishes a
   new immutable `AssemblyIndex` snapshot: an index over a **copy** of the document. Checks and
   exports read their model's document on worker threads, so a snapshot cannot share the
   document the next edit changes. The copy is of labels only: the shapes, and their meshes,
   are shared (`XCAFDoc_Editor::CloneShapeLabel` keeps the `TShape`s). The rest of the app keeps its read-only
   `std::shared_ptr<const AssemblyIndex>`, so panels, checks, export and measuring need no
   editing mode. A check whose `checkedIndex` is an older snapshot shows its result as out of
   date (`Check Again`), as when a file is reloaded.
3. **Copying keeps instancing, names, colors, layers and materials.** `XCAFDoc_Editor::Extract`
   copies a part or sub-assembly definition, with its attributes, into the editor's document.
   The editor maps each source definition (source document, prototype label) to the copy it
   made (an assembly is copied component by component, so its parts are looked up in that map
   too), so adding the same bolt twice gives two instances of one definition, not two
   definitions. Instances hidden in the source file are copied **visible**, because hiding is
   view state here (decision 12).
   - **Not copied:** PMI (its annotations reference the source file's shapes and views), saved
     views, user markup. The status bar says so the first time a model that has PMI is copied.
4. **Where a new instance lands.** At its world placement in the source file. Mating parts
   modeled in one frame then line up at once, and the gizmo is shown on the new instance so it
   can be moved straight away. **Insert at Origin** (in the Add menu) uses the part's own
   coordinates instead.
5. **Identity across edits.** Node ids change when the structure changes, so the editor and the
   UI refer to instances by `pathId` (XCAF label entries, which OCAF never reuses: a label
   emptied by an undo keeps its tag). A snapshot's copied labels have entries of their own, so
   it reports the editor's ids instead (`AssemblyIndex::Identity`). The
   selection, the tree's expanded rows and the gizmo's target survive an edit through pathIds,
   as saved views already do.
6. **Editing a shared definition.** A sub-assembly used twice is one definition in STEP, so
   moving a component inside it moves that component in every instance. Those are STEP's own
   semantics. The Placement panel says "Shared by N instances" whenever the target sits inside
   a shared definition. **Make Unique** (tree menu) copies the definition for this one instance
   first. Parts shared by many instances are not affected: placing an instance changes only
   its own location.
7. **Undo is one OCAF transaction per edit.** Each edit runs between
   `TDocStd_Document::OpenCommand` and `CommitCommand`. A `QUndoStack` with one `QUndoCommand`
   per transaction calls the document's `Undo`/`Redo`, so Qt provides the menu text ("Undo
   Move Bolt M6"), the shortcuts (`Ctrl+Z`, `Ctrl+Shift+Z`, `Ctrl+Y` on Windows) and the
   clean state (decision 10). A gizmo drag or a typed value is one command, merged while the
   same field is edited (`QUndoCommand::mergeWith`). The undo limit is 100 steps.
   - **Spike (Phase 1, done):** OCAF undo and redo restore copies, moves and removals,
     the assembly compounds included; the fallback (commands storing their own inverse) is not
     needed. Two facts it turned up: `XCAFDoc_ShapeTool::SetLocation` composes the given
     location *before* the current one (new = given · old), so setting a placement hands it the
     difference; and a definition whose last instance is removed becomes a free shape, which
     would be saved as a second root, so each edit removes orphaned definitions.
8. **Placement.**
   - **Numeric, in a new Placement dock.** It shows the selected instance's position (X, Y, Z
     in the display unit) and rotation (three angles about fixed X, Y, Z, in degrees), relative
     to its **parent assembly** (what STEP stores) or to the **world** (a toggle). Typing a
     value and pressing Enter applies it. **Move by** and **Rotate by** (about an axis
     through the part's centre or a picked point) apply relative steps. With several instances
     selected, only relative steps are offered, and they apply to the whole group.
   - **Gizmo.** OCCT's `AIS_Manipulator` (arrows, rings and planes) attached to the selection.
     It is shown while an assembly tab has a selection and no measure, section or note tool is
     active. Dragging moves the instances' presentations live (`SceneManager`). On release one
     command is committed. Steps: 1 mm (0.05 in) and 15°. Holding `Shift` while dragging moves
     freely; the steps are in Preferences. The gizmo is sized in screen pixels and drawn on
     top of the model.
   - **Snap (Mate).** **Mate** (`M`, Placement dock and view menu) picks a feature on the part
     to move, then a target feature on any other instance. It uses the measure tool's picking
     (vertex, edge, face, and section cap faces). It moves the first instance once; there is
     no stored constraint:
     - **Face to face:** two planar faces made opposite and coplanar, with an **offset** and a
       **Flip** (facing the same way).
     - **Axis to axis:** cylinders, cones, circles and straight edges made coaxial; the part
       keeps its rotation about the axis where it can, plus an optional offset along the axis.
     - **Point to point:** vertices, circle centres and sphere centres made to coincide.
     After a snap the Placement dock offers **Flip** and the offset until the next edit, each
     applied as an edit merged into the snap's command.
9. **Getting parts in.**
   - **Add to Assembly** in a model's Assembly tree menu (a submenu listing the open assembly
     tabs, plus **New Assembly**) copies the selected nodes. In side-by-side views, nodes can
     also be **dragged** from one pane's Assembly tree into the assembly's view or its tree.
   - **Edit as New Assembly** (File menu, on a viewer tab) copies the whole model into a new
     untitled assembly: the "start from an open file" case.
   - **Insert File...** (assembly tabs) copies a STEP, IGES or mesh file's content without
     opening it in a tab, through the same import as Open (with its progress dialog and the
     open-file cache).
   - **Duplicate** (`Ctrl+D`) and **Delete** act on the selected instances.
10. **Untitled and modified tabs.** An assembly tab is titled "Assembly N" until saved. An
    unsaved change shows `*` on the tab and in the window title (`windowModified`). Close,
    Close Others, Close All and Quit ask **Save / Don't Save / Cancel**, once per modified
    assembly. The undo stack's clean state decides "modified", so undoing back to the saved
    state clears the `*`.
11. **Saving.** **Save** (`Ctrl+S`) and **Save As** (`Ctrl+Shift+S`) write STEP AP214 with
    names, colors, layers and materials through `STEPCAFControl_Writer` on a worker thread
    (`SaveJob`, like `ExportJob`), behind a modal progress dialog. It writes a snapshot, so
    editing can go on meanwhile. The writer's settings go in a `DESTEP_Parameters`, not OCCT's
    global statics.
    - **A part read from a mesh file** (STL, OBJ, glTF) has faces holding only triangles, which
      AP214 cannot represent: the part would be saved empty. An assembly with such a part is
      saved as **AP242** with tessellated geometry (`TRIANGULATED_SURFACE_SET`), which our
      importer reads back. Converting the triangles to a faceted B-rep was rejected: one STEP
      face per triangle makes a 100k-triangle mesh a file of about 100 MB. The unit is millimetres or
    inches (Save As dialog; remembered as `assemblyEditor/unit`). The file is written to a
    temporary name beside the target and renamed, so a failed save leaves the old file. The
    header's `originating_system` reads "STEP Complete <version>", which decision 1 reads to
    reopen the file as an assembly. After a save, the tab is named after the file, the per-model
    store (saved views, colors, notes) is written under that path, and the file goes into
    Recent Files.
12. **View state stays view state.** Hide, Isolate, Transparency and Show All work as today
    and are not saved in the file. The document never has an invisible instance, which also
    avoids OCCT's crash on writing one (`STEPCAFControl_Writer::writeColors`, see
    `tests/support/TestModels.h`). **Part Color** in an assembly tab is an edit: it sets the
    instance's color in the document (undoable, and saved in the file).
13. **Sub-assemblies.**
    - **Group** (`Ctrl+G`) puts the selected instances into a new sub-assembly ("Group N",
      renamed in place). Each instance keeps its world position. Instances under different
      parents move to the first one's parent.
    - **Ungroup** (`Ctrl+Shift+G`) moves a sub-assembly's components up one level, keeping
      their world positions, and removes it (when it has no other instances).
    - **Rename** (`F2`, or double-click in the tree) sets the instance name. The tree menu's
      **Rename Definition** sets the product name shared by every instance.
    - **Drag in the tree** to reparent (world position kept) or reorder. A node cannot be
      dropped into itself or its own definition.
14. **Patterns** (Placement dock, **Pattern...**) create plain instances (no pattern feature
    is stored), committed as one undo step and selected afterwards:
    - **Linear:** a direction (X, Y or Z, or a picked edge or face normal), a count and a
      spacing, plus an optional second direction for a grid.
    - **Circular:** an axis (X, Y or Z through a point, or a picked cylinder, circle or edge),
      a count, and an equal spread or a total angle.
    Copies land under the source instance's parent. A preview shows them before OK.
15. **Other tools in an assembly tab.** Measuring, section views, notes, the checks (clashes
    are the useful one here), Export Geometry and Export Image work on the current snapshot.
    The exploded view and editing exclude each other: Explode turns the gizmo off and disables
    the edit commands, and any edit turns the explode off. Comparison is not offered in an
    assembly tab.

## Design

### `core::AssemblyEditor` (new, `src/core/AssemblyEditor.{h,cpp}`)

OCCT only, no Qt. Owns the editable `Document` and the source-definition map.

Phase 1's interface (later phases add the rest of the edits below):

```cpp
class AssemblyEditor {
public:
  explicit AssemblyEditor(const std::string& rootName);  // a new, empty assembly
  static std::unique_ptr<AssemblyEditor> reopen(const AssemblyIndex& model); // a file we wrote
  const std::shared_ptr<const AssemblyIndex>& snapshot() const; // replaced after each edit

  // Each edit is one OCAF transaction; the returned pathIds name what it created.
  std::vector<std::string> add(const AssemblyIndex& source, const std::vector<NodeId>& nodes,
                               const std::string& parentPathId, AddPlacement placement);
  bool remove(const std::vector<std::string>& pathIds);
  std::vector<std::string> duplicate(const std::vector<std::string>& pathIds);
  bool setLocation(const std::string& pathId, const gp_Trsf& local);
  bool transform(const std::vector<std::string>& pathIds, const gp_Trsf& world); // relative
  std::string group(const std::vector<std::string>& pathIds, const std::string& name);
  void ungroup(const std::string& pathId);
  void reparent(const std::vector<std::string>& pathIds, const std::string& parentPathId, int row);
  void rename(const std::string& pathId, const std::string& name, RenameTarget target);
  std::string makeUnique(const std::string& pathId);
  void setColor(const std::vector<std::string>& pathIds, const std::optional<Quantity_ColorRGBA>& color);
  std::vector<std::string> pattern(const std::string& pathId, const PatternSpec& spec);

  bool canUndo() const; bool canRedo() const;
  bool undo(); bool redo();

  SaveResult save(const std::string& utf8Path, LengthUnit unit, const ProgressCallback& progress = {}) const;
};

// What save() calls, from any thread: writes a snapshot.
SaveResult saveAssembly(const AssemblyIndex& snapshot, const std::string& utf8Path, LengthUnit unit,
                        const ProgressCallback& progress = {});
```

Geometry helpers live in `src/core/Mate.{h,cpp}` (`mateTransform(movingPick, targetPick,
MateOptions) -> std::optional<gp_Trsf>`) and `src/core/Pattern.{h,cpp}` (the transforms of a
pattern). Both are pure functions with unit tests. They reuse `core::Pick` from `Measure.h`.

### Scene updates

Rebuilding the whole scene after every edit would re-mesh nothing (the shapes keep their
triangulation) but would redo every presentation. `SceneManager::setModel` gets a variant that
**keeps the prototypes** (`_prototypes`, keyed by prototype entry and color) present in both the
old and new index, and rebuilds only the connected instances: cheap, even for thousands of
instances. A pure move skips even that: `SceneManager::setPlacement(pathId, trsf)` moves one
instance's presentation (the gizmo's live drag uses it).

### `app`

- `ModelTab` gets an optional `AssemblyEditor` and a `QUndoStack`. `isAssembly()`,
  `isModified()`, and `displayName()` ("Assembly 2" or the file name). `model()` returns the
  editor's current snapshot.
- `MainWindow`: New Assembly, Save, Save As, Insert File, Edit as New Assembly, the Edit menu's
  Undo/Redo (bound to the current tab's stack through a `QUndoGroup`), Duplicate, Delete, Group,
  Ungroup, Mate; close and quit prompts; `applySnapshot(tab)` refreshes the scene, tree,
  properties and section bounds after an edit, keeping the selection by pathId.
- `PlacementPanel` (new dock, `objectName` `placementDock`), shown in assembly tabs only.
- `render::PlacementGizmo` (new, `src/render`) wraps `AIS_Manipulator`, applies the steps and
  reports `dragged(gp_Trsf)` and `released(gp_Trsf)`.
- `SaveJob` (new, `src/app`) runs `AssemblyEditor::save` off the GUI thread.

## Implementation plan

Each phase is one PR, green on CI. The editor stays behind File > New Assembly, so `main` can
ship between phases. It is not announced until Phase 7.

### Phase 1: core editor and saving (done 2026-12-01)

`core::AssemblyEditor` (`src/core/AssemblyEditor.{h,cpp}`): add (with definition reuse),
remove (with orphaned definitions), duplicate, setLocation, transform, undo/redo, snapshots, and
`saveAssembly`; the OCAF undo spike's findings are under decision 7, the mesh finding under
decision 11. `AssemblyIndex` takes an `Identity` (the editor's ids for a snapshot). The STEP
importer records the header's originating system on `Document`, and the open-file cache stores
it (cache format 2; older entries are re-imported once). No user-visible change yet.

Tests (`tests/core/test_assembly_editor.cpp`, 32): the fixture's names, colors, attributes,
placements and volumes after adding; definition reuse; hidden source instances; ids and old
snapshots unchanged across edits; orphan removal; world moves inside a rotated sub-assembly; undo
and redo through every kind of edit; save and reopen; inches; a failed save leaving the old file;
an STL part (AP242); and, with `SC_TEST_DATA_DIR`, the ten downloaded models (AP203, AP214 and the
NIST AP242 files) copied, saved and read back with the same structure and extents.

### Phase 2: assembly tabs (done 2026-12-01)

New Assembly (`Ctrl+N`), Edit as New Assembly, a new Edit menu (Undo, Redo, Add to Assembly,
Duplicate `Ctrl+D`, Delete, Insert File), Save (`Ctrl+S`) and Save As (`Ctrl+Shift+S`, the unit
chosen as the file type: "STEP, millimetres" or "STEP, inches"), the `*` marker, the close and
quit prompts (Quit now closes the window), and reopening files we wrote. `ModelTab` holds the
`AssemblyEditor` and a `QUndoStack` (in the window's `QUndoGroup`) whose commands step the
editor's history; `SaveJob` writes a snapshot on a worker thread; `MainWindow::applySnapshot`
shows each new snapshot through `SceneManager::updateModel`, which keeps the parts'
presentations (keyed by `prototypeId`, each holding the snapshot whose label it reads, so a
redraw never reads a closed document) and rebuilds only the instances. Hidden, transparent and
selected nodes and the tree's open rows carry over by pathId. The kept data (saved views,
colors, notes) of an untitled assembly is written under its file when it is first saved;
`ModelDataStore::forget` drops a re-saved file's cached content key.

What changed from the decisions while building:

- **Selection after an edit is the tree's rows**, not the 3D selection: the 3D selection holds
  parts, so selecting two copied sub-assemblies came back as their parts, and the next
  Duplicate copied pins inside the shared definition. A click in the view still picks a part;
  Phase 3's gizmo has to choose the instance level (decision 8).
- **Dragging** goes from the Assembly tree onto an assembly's *view* in the other pane: there is
  one tree, showing the current file, so "into its tree" (decision 9) does not exist. The rows
  travel as `application/x-stepcomplete-nodes` (the tree model and node ids).
- **Mate's `M`** (decision 8) is taken by Measure > Entity Info; Phase 4 picks another key.

Measured (scratch benchmark, `tools/`' generator: 1,000 parts, 2,000 instances, 4 cores): an
edit costs about 200 ms in the core (Release and Debug alike: the time is OCCT's), almost all of
it copying the labels for the snapshot and indexing it twice; adding the whole model, 300 ms;
saving it, 11 s on the worker thread. Hand-built assemblies of tens to hundreds of parts do not
notice; at thousands, a move should not pay for a full snapshot. Phase 3 adds that fast path
(the gizmo commits moves), as the Risks section planned.

Tests (`app.main_window`): `assembliesAreBuiltFromOpenModelsWithUndo`,
`assembliesSaveReopenAndAskBeforeClosing`, `dragOntoAnAssemblyAndExplodeExcludeEditing`.

### Phase 3: placing instances (done 2026-12-02)

- **Moves skip the document copy.** Profiling Phase 2's 200 ms edit (2,000 instances) showed
  about 110 ms copying the parts' labels into the snapshot and the rest under 25 ms. A move
  changes only placements, so its snapshot keeps the previous document and takes the new
  placements from the editor's own index (`AssemblyIndex::withPlacementsOf`;
  `documentHasPlacements()` is then false): a move now costs about 15 ms, its undo and redo too
  (the editor keeps each step's kind beside OCAF's history). What reads placements from the
  document itself gets `AssemblyEditor::exactSnapshot()`, copied once per state (about 130 ms):
  saving, and Export Geometry's glTF and OBJ writers. `saveAssembly` refuses a lagging
  snapshot. In the window, `SceneManager::updatePlacements` re-places the parts for a move.
- **The Placement dock** (`PlacementPanel`, dock `PlacementDock`, shown while an assembly is
  current): the selected instance's position and rotation (about fixed X, then Y, then Z,
  degrees) relative to its parent or the world, typed values applied on Enter, Move by and Turn
  by (about a world axis through the selection's middle) for any number of instances, and the
  "used N times" notice of decision 6. Typed values are one undo step each; merging steps while
  one box is edited (decision 7) was left out: Enter ends an edit anyway.
- **The gizmo** (`render::PlacementGizmo`, an `AIS_Manipulator` subclass): world-aligned arrows,
  planes and rings, 110 px on screen, drawn on top, no scaling; it snaps each update of a drag
  to 1 mm and 15° before applying it (OCCT has no steps of its own) and reports the whole move
  on release, which the window makes one edit. It shows while an assembly has a selection and
  no measuring, section face pick or note is under way. Two OCCT details: a drag's
  transformation starts on its first computation, not in `StartTransform`; and in a standard
  view a ring seen edge-on lies on top of an arrow (in the top view, the ring about Y on the X
  arrow), so a press there takes the ring, which cannot turn edge-on: use an angled view.
- **Free moves** hold Shift *while* dragging: Shift+left button is Pan in this viewport, so a
  drag cannot start with Shift held (decision 8 said "holding Shift while dragging").
- **A click in an assembly's view selects the instance under the root** that the part belongs
  to (the whole instance is highlighted); parts inside a sub-assembly are chosen in the tree
  (decision 6's trap). Steps in Preferences (decision 8) are not built yet; the gizmo has
  `setSteps`.

Tests: `PlacementGizmoTest` (`render.viewport_smoke`: snapping, a real mouse drag on a handle,
hiding), `PlacementPanelTest` (`app.pmi_panel`), `placementDockAndGizmoPlaceInstances`
(`app.main_window`), and core tests for the move path.

### Phase 4: Mate (done 2026-12-02)

- `core/Mate.{h,cpp}`: `mateFeatureOf` turns a picked entity into a plane (flat face, outward
  normal), an axis (cylinder, cone, torus or revolved face, straight edge; a circle or ellipse
  with its centre) or a point (vertex, sphere centre), using `measure::entityInfo`; `mate`
  computes the move of decision 8 (the smallest turn about the moving feature, then straight
  across; two circles also bring their centres together; a circle's centre counts as a point
  against a point).
- **Edit > Mate (`J`;** `M` is Measure > Entity Info). The measure tool's picking does the
  clicks (`MeasureTool::collectPicks`: vertices, edges, faces and section caps, click again to
  un-pick) and emits the two picks with their parts (`core::Pick::part`) instead of measuring.
  The instance under the root that the first pick is on moves; two picks on the same instance
  are refused and picking goes on. One mate per Mate, one undo step.
- **Offset and Flip** appear in the Placement panel while the mate is the last edit (checked
  against the undo stack's index and text); a change undoes the mate and mates again, so the
  adjusted mate stays one undo step. A point-to-point mate offers neither.
- Two fixes on the way: `QUndoStack` moves its index *after* a command's undo ran, so what
  depends on the history refreshes on `QUndoGroup::indexChanged` too; and every edit refreshes
  the handles and panel itself (an edit that leaves the selection unchanged emits no selection
  signal).

Tests: `Mate.*` (7, `core`), `mateMovesAnInstanceOntoAnotherPart` (`app.main_window`).

### Phase 5: sub-assemblies (done 2026-12-02)

- `AssemblyEditor::group`, `ungroup`, `reparent`, `rename` (instance or definition) and
  `makeUnique`, each one undo step, every instance keeping its world placement. Group puts the
  new sub-assembly under the first instance's parent; Ungroup gives the lifted parts the group
  instance's color where they have none of their own (what they showed inside it). Group and a
  move into a sub-assembly are refused when a definition would end up inside itself, which
  shared definitions make possible (a pin of one copy of a pair grouped with the other copy).
  Make Unique copies the sub-assembly levels and keeps the parts shared.
- Edit menu and the right-click menus: **Group** (`Ctrl+G`, named "Group N"), **Ungroup**
  (`Ctrl+Shift+G`), **Rename** (`F2`), **Rename Definition**, **Make Unique** (offered only for a
  shared sub-assembly). Rename asks in a dialog rather than editing the tree row in place.
- **Dragging in the tree** moves rows into the sub-assembly (or root) dropped on
  (`AssemblyTreeModel::setAcceptsDrops`, `nodesDropped`). **Reordering is left out:** XCAF keeps
  components in label order, so moving one up re-creates every later sibling with a new id, and
  what the view keeps by id (hidden, colored, selected) would be lost for them.

Tests: 6 core tests (`GroupAndUngroupKeepWorldPlacements`, `AnUngroupedGroupsColorStaysOnItsParts`,
`ReparentMovesIntoASubAssemblyWhereItWas`, `AGroupCannotHoldTheSubAssemblyItSitsIn`,
`RenameTheInstanceOrTheDefinition`, `MakeUniqueStopsSharingTheSubAssembly`) and
`subAssembliesAreGroupedRenamedMovedAndMadeUnique` (`app.main_window`).

### Phase 6: patterns (done 2026-12-02)

- `core/Pattern.{h,cpp}`: `patternTransforms(PatternSpec)`, one world transform per copy (the
  original excluded): linear along an axis, with an optional second axis for a grid; circular
  about an axis, spread round the whole circle or over a total angle (first and last copies at
  its ends). At most 1,000 copies. `AssemblyEditor::pattern` adds the copies of every selected
  instance under its own parent, one undo step.
- Edit > **Pattern...** (also on the Placement panel and the right-click menus) opens
  `PatternDialog`: the kind, axes (X, Y or Z; circular through the selection's middle or the
  origin), counts, spacings or angle, and how many instances it will add; OK is offered only
  when it adds some. While it is open the view previews the copies
  (`SceneManager::showPreview`: connected copies of the parts, in wireframe so they read as a
  preview, not pickable). The copies are selected afterwards.
- **Not built:** a direction or axis taken from a picked edge, face or cylinder (decision 14);
  X, Y and Z through the selection's middle cover the common cases, and the Placement panel can
  turn the result.

Tests: `Pattern.*` (4, `core`), `AssemblyEditor.PatternAddsCopiesAsOneStep`, `PatternDialogTest`
(`app.pmi_panel`), `aPatternPreviewShowsCopiesUntilCleared` (`render.viewport_smoke`) and
`patternsCopyTheSelectedInstances` (`app.main_window`).

### Phase 7: docs (done 2026-12-02)

`docs/user-guide.md` (section 11, "Building an assembly", the Edit menu's items and the shortcut
table; later sections renumbered), the README (description, status, controls), `docs/PLAN.md`
(§1's non-goal narrowed to editor-built assemblies, milestone M14), `TODOS.md`,
`docs/whats-next.md` and `CHANGELOG.md`. Release as **v2.0.0** (decided 2026-12-01): the viewer
becomes an editor, and STEP writing is new.

Found while writing the shortcut table: Edit > Delete's `Delete` was a window-wide shortcut, so
in an assembly with a selection it made the Markup panel's own `Delete` ambiguous (nothing
happened) and took the key from the Measurements panel (which reads key presses). It now applies
only in the Assembly tree and the panes (`Qt::WidgetWithChildrenShortcut`); test
`deleteKeyActsWhereTheFocusIs` (`app.main_window`).

## Tests

- `core.*` (GoogleTest):
  - `AssemblyEditor` round trips: add, place, group, pattern, save in millimetres and in
    inches, re-import; the same bolt added twice stays one definition; undo and redo after
    every kind of edit; a hidden source instance; an edit inside a shared definition moves every
    instance, and Make Unique stops that.
  - `Mate`: face to face (with offset and flip), axis to axis (cylinder to circle, edge to
    cylinder), point to point, and refusals (two non-planar faces for face to face).
  - `Pattern`: linear, grid, circular with equal spread and with a total angle.
- `app.*` (offscreen): `PlacementPanel` shows parent and world values and emits one edit for
  each typed value.
- `app.main_window` (label `render`): `newAssemblyAddSaveAndReopen` (add from an open model,
  move, save, close, reopen as an assembly); `closingAModifiedAssemblyAsks`;
  `undoBackToSavedClearsModified`; `dragFromTheOtherPaneAdds`; `gizmoDragIsOneUndoStep`;
  `explodeAndEditingExcludeEachOther`.
- `render.viewport_smoke`: `PlacementGizmo` follows the selection, and a scripted drag moves the
  instance by whole steps.

## Risks

- **OCCT's STEP writer.** Its crash on hidden instances is known (decision 12 avoids it); there
  may be others on unusual source files. Phase 1's round-trip tests cover the fixture, the ten
  real models and an STL mesh (which needed AP242, decision 11). A failing write is reported and
  leaves the old file.
- **AP242 files from mesh parts** may not open in older CAD systems, which read AP214 but not
  tessellated geometry. Phase 2's Save As says so when an assembly has a mesh part.
- **OCAF undo memory** grows with large copies; the 100-step limit bounds it. (Whether undo
  restores XCAF correctly was settled by the Phase 1 spike, decision 7.)
- **Snapshot cost.** Each edit copies the document's labels (not its geometry) and builds two
  `AssemblyIndex`es (the editor's own, to resolve ids, and the snapshot's), then Phase 2 rebuilds
  the instances. That is fine for hundreds of instances; for thousands, measure with `tools/`'
  benchmark models in Phase 2, and if needed patch the snapshot for moves only.
- **Lost work.** Without autosave, a crash loses unsaved edits. The crash reporter runs; recovery
  is in Later. The modified marker and close prompts are the only guard until then.
- **Shared-definition surprises** (decision 6). Mitigated by the "Shared by N instances" notice
  and Make Unique.
- **Gizmo on HiDPI, under linked cameras and on macOS:** check by hand along with the open
  macOS and Windows items.

## Later (not in this design; keep possible)

- **Editing an opened file in place**, with a clear list of what the save will drop.
- **Persistent mates** (constraints kept and re-solved when a part moves).
- **Autosave and recovery** after a crash.
- **AP242 output**, and carrying PMI along with copied parts.
- **Measuring between two files** (`TODOS.md`): partly met here, since two models copied into one
  assembly share one frame. The cross-pane measurement keeps its own item.
