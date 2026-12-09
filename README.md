# STEP Complete

A fast, lightweight, cross-platform viewer for STEP CAD files (AP203 / AP214 / AP242), with
accurate measurement and PMI (Product Manufacturing Information: GD&T, dimensions, datums,
saved views), and a simple assembly editor that lays out parts of open files and saves them as
STEP.

Built with C++17, [Open CASCADE Technology](https://github.com/Open-Cascade-SAS/OCCT) and
[Qt 6](https://www.qt.io). MIT licensed.

**Documentation:** [User guide](docs/user-guide.md) · [Packaging](packaging/README.md) · [Performance](docs/performance.md)

> **Status: v2.1 (Windows and Linux packages; macOS packages follow once tested on a Mac).** New in
> 2.0: build assemblies from parts of open files (place them by typing, dragging handles or mating
> faces and axes; sub-assemblies, patterns, undo) and save them as STEP; the files you open are
> never written. Opens STEP assemblies (and IGES, STL, OBJ and glTF files) with names, colors
> and structure; assembly tree, properties, hide/isolate/transparency; measurement on the exact
> geometry (distance, point to point, angle, radius, entity info, mass properties with
> validation-property check); PMI from AP242 files (dimensions, tolerances, datums, saved views,
> cross-highlighting); several files open at once in tabs, two side by side with linked cameras; review notes and sketches (markup); section view with capping; exploded view; part colors of your own; image export; view preferences; compressed `.stpz` files and a cache that reopens files near-instantly. See [docs/PLAN.md](docs/PLAN.md) for the roadmap and
> [docs/pmi-coverage.md](docs/pmi-coverage.md) for what PMI is supported.

![Measuring a distance](docs/images/m2-distance.png)
![PMI on NIST CTC-05](docs/images/m3-pmi-ctc05.png)
![Section view](docs/images/m4-section.png)

## Goals
- **Accurate measurement** on exact B-rep geometry, never the display mesh.
- **Full AP242 PMI**: semantic and graphical annotations, saved views, links to geometry.
- **Light enough for 10-year-old hardware**: a 2016 laptop with integrated graphics and 4 GB RAM.
- **Windows 10+, macOS 12+ (Intel and Apple Silicon), Linux.** Released packages are for Windows and Linux; macOS packages follow once tested on a Mac.

## Building

### Linux, quick start (Ubuntu 24.04)
Uses Qt 6.4 from Ubuntu and OCCT 8.0.1, the version the releases use, prebuilt for Ubuntu 24.04
x86_64 by the `Dev OCCT` workflow and installed under `/usr/local`. (Ubuntu's own OCCT is 7.6,
which is too old: the code needs OCCT 8. On other systems, use the vcpkg presets below.)

```bash
sudo apt install build-essential cmake ninja-build qt6-base-dev libgl-dev libgtest-dev libfontconfig-dev
```

```bash
curl -fLO https://github.com/brsnell/step-complete/releases/download/deps-occt-8.0.1/occt-8.0.1-ubuntu-24.04-x86_64.tar.gz
sudo tar -C / -xzf occt-8.0.1-ubuntu-24.04-x86_64.tar.gz && sudo ldconfig
```

```bash
cmake --preset dev
```

```bash
cmake --build --preset dev
```

```bash
ctest --preset dev
```

```bash
./build/dev/src/app/StepComplete
```

Optional real-world model tests (downloads public sample STEP files):

```bash
tests/data/fetch.sh
```

```bash
SC_TEST_DATA_DIR=tests/data/downloads ctest --preset dev
```

### All platforms, release configuration (OCCT 8 via vcpkg)
1. Install [vcpkg](https://github.com/microsoft/vcpkg) and set `VCPKG_ROOT`.
2. Install Qt 6.8 LTS (official binaries) and put it on `CMAKE_PREFIX_PATH`.
3. Configure and build:

```bash
cmake --preset vcpkg -DCMAKE_PREFIX_PATH=/path/to/Qt/6.8.x/<platform>
```

```bash
cmake --build --preset vcpkg
```

The first build compiles OCCT, which takes a while. vcpkg caches it afterwards.

### Windows, build with only Visual Studio
Visual Studio 2022 (17.6 or newer) with the **Desktop development with C++** workload already
includes CMake, Ninja and vcpkg. The `vcpkg-qt` preset takes Qt from vcpkg as well, so nothing
else needs installing.

1. Open the repository folder in Visual Studio (**File → Open → Folder**).
2. Pick the **Release (vcpkg OCCT and Qt)** configuration and let it configure.
3. Build, then run `StepComplete.exe` or the tests from the Test Explorer.

From a **Developer PowerShell for VS 2022** instead (it sets `VCPKG_ROOT` to the bundled vcpkg):

```powershell
cmake --preset vcpkg-qt
```

```powershell
cmake --build --preset vcpkg-qt
```

```powershell
ctest --preset vcpkg-qt -LE render
```

The first configure builds Qt and OCCT from source, about an hour. vcpkg caches both, so later
configures take seconds. This preset is for development; releases use the official Qt 6.8 LTS
binaries with the `vcpkg` preset.

### Windows, test a build without installing anything
CI builds the Windows installer for any branch on request, so a change can be tried on a Windows
machine that has no compiler, CMake or Qt.

1. On GitHub, open **Actions → Release → Run workflow** and pick the branch.
2. When the run finishes (about 5 minutes; longer if `vcpkg.json` changed), download
   **package-windows-x64** from the run's **Artifacts**. It holds an installer (`*-setup.exe`)
   and a portable zip that runs without installing.

With the [GitHub CLI](https://cli.github.com/):

```bash
gh workflow run release.yml --ref my-branch
```

```bash
gh run watch
```

```bash
gh run download --name package-windows-x64
```

A run that is not for a `v*` tag only uploads the packages. It does not publish a release.

## Running on old or unusual graphics
- Needs OpenGL 2.1 or newer (3.3+ recommended; every 2016-era GPU qualifies).
- **Linux:** `StepComplete --software-gl` uses Mesa's software renderer if the GPU driver is broken.
- **Linux/Wayland:** runs through XWayland automatically, because OCCT's Linux renderer uses GLX.
- **Help → Graphics Information** shows what the driver reported. Include it in bug reports.

## Controls
| Action | Mouse / key |
|---|---|
| Orbit | Left drag |
| Pan | Middle drag, or Shift + left drag |
| Zoom | Wheel (zooms at the cursor), or Ctrl + left drag |
| Select | Left click (Shift + click to add) |
| Open files | `Ctrl+O`, drag and drop, double-click in the file manager, or `StepComplete file.step other.stp`; each opens in a tab of the running window (`--new-instance` starts another) |
| Next / previous file | `Ctrl+Tab` / `Ctrl+Shift+Tab` |
| Two files side by side | `Ctrl+\` (View > Split Right; again to unsplit), `F6` other side, `Ctrl+Shift+L` link cameras |
| Close file / all files | `Ctrl+W` (or the tab's ×, or a middle click) / `Ctrl+Shift+W` |
| Hide / isolate / show all | `H` / `I` / `Shift+H` (also right-click menu) |
| Toggle transparency | `T` |
| Part color of selection | `C` (View > Reset Part Color to undo) |
| Fit selection | `Shift+F` |
| Fit all | `F` |
| Standard views | `1`–`6`, isometric `0` |
| Perspective toggle | `P` |
| Shaded / with edges / wireframe | `S` / `E` / `W` |
| Measure: entity info / distance / point to point | `M` / `D` / `Shift+D` |
| Measure: angle / radius / mass properties | `A` / `R` / `Shift+M` |
| Stop measuring | `Esc` |
| Remove measurement | `Delete` in the Measurements panel (also `Backspace` on macOS) |
| Section view | `X` (drag a plane's handle to move it) |
| Exploded view | `Shift+E` (the Exploded View panel sets the distance) |
| Export image | `Ctrl+Shift+E` |
| New assembly / save it | `Ctrl+N` / `Ctrl+S` (Edit > Add to Assembly copies selected parts in) |
| Undo / redo (assemblies) | `Ctrl+Z` / `Ctrl+Shift+Z` |
| Duplicate / delete instances | `Ctrl+D` / `Delete` (in the Assembly tree or the view) |
| Group / ungroup / rename | `Ctrl+G` / `Ctrl+Shift+G` / `F2` |
| Mate a part onto another | `J`, then click a face, edge or corner of each |
| Saved view (PMI) | double-click it in the PMI panel; View → Show All PMI to reset |

## Repository layout
```
src/core     OCCT-only logic (no Qt): import, units, measurement, PMI model
src/render   Qt <-> OCCT viewport bridge and presentations
src/app      Qt Widgets application
tests/       GoogleTest (core) and Qt Test (render smoke tests)
docs/        Plan and design notes
```

## License
MIT. See [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
