#pragma once

#include "core/OccHandle.h"
#include "render/ViewSettings.h"

#include <AIS_InteractiveContext.hxx>
#include <AIS_ViewController.hxx>
#include <Graphic3d_GraphicDriver.hxx>
#include <NCollection_Vec2.hxx>
#include <V3d_TypeOfOrientation.hxx>
#include <V3d_View.hxx>
#include <V3d_Viewer.hxx>

#include <QOpenGLWidget>
#include <gp_Dir.hxx>
#include <gp_Pnt.hxx>

#include <QImage>
#include <QString>
#include <QTimer>
#include <optional>

class AIS_ViewCube;
class V3d_DirectionalLight;
class V3d_AmbientLight;

namespace sc::render {

// Transparent child widget that paints 2D markers over the 3D view. Qt
// composites it on top of the GL output, so it never touches OCCT's OpenGL
// state (QPainter on the GL widget itself would).
class OverlayWidget : public QWidget {
public:
  explicit OverlayWidget(QWidget* parent);
  void setMarker(const std::optional<QPointF>& position, const QString& caption);

protected:
  void paintEvent(QPaintEvent* event) override;

private:
  std::optional<QPointF> _position;
  QString _caption;
};

// 3D viewport: OCCT's V3d viewer rendering inside a QOpenGLWidget.
//
// Qt owns the OpenGL context and the framebuffer object. OCCT wraps both
// (OpenGl_Context::Init on the current context, OpenGl_FrameBuffer::InitWrapper
// on Qt's FBO) and draws into them. This lets the viewport live inside normal
// widget layouts and docks, and handle HiDPI correctly, which the older
// "native window handle" integration cannot do.
//
// Input goes through AIS_ViewController, so OCCT's navigation, selection,
// highlighting and view animation all work as in OCCT's own viewers.
// Redraws happen only on demand (input, animation, scene changes).
// Receives left-button drags that start on an object it claims (e.g. a section
// plane handle) instead of the view navigating. Same behavior on every OCCT version.
class DragHandler {
public:
  virtual ~DragHandler() = default;
  // Called on a left press over 'detected'; return true to take the drag.
  virtual bool beginDrag(const OccHandle<AIS_InteractiveObject>& detected,
                         const NCollection_Vec2<int>& pixel) = 0;
  virtual void drag(const NCollection_Vec2<int>& from, const NCollection_Vec2<int>& to) = 0;
  virtual void endDrag() = 0;
};

// A camera as a saved view stores it: where it is and what it looks at, without the window's
// aspect ratio (a restored view keeps its centre and scale in a differently shaped window).
struct CameraState {
  gp_Pnt eye{0.0, 0.0, 1.0};
  gp_Pnt center{0.0, 0.0, 0.0};
  gp_Dir up{0.0, 1.0, 0.0};
  bool perspective = false;
  double scale = 1.0;        // orthographic: height of the view in model units (mm)
  double fieldOfView = 45.0; // perspective: vertical angle in degrees

  // The same camera up to rounding: distances within a billionth of the view's size.
  bool approximatelyEquals(const CameraState& other) const;
};

class OcctViewport : public QOpenGLWidget, public AIS_ViewController {
  Q_OBJECT

public:
  // 'driver' lets several viewports (one per open model) share one OpenGL driver; null
  // creates one for this viewport alone (see createGraphicDriver).
  explicit OcctViewport(QWidget* parent = nullptr, const OccHandle<Graphic3d_GraphicDriver>& driver = {});
  ~OcctViewport() override;

  OcctViewport(const OcctViewport&) = delete;
  OcctViewport& operator=(const OcctViewport&) = delete;

  // Must be called before the QApplication is constructed.
  static void configureDefaultSurfaceFormat();
  // An OpenGL driver set up to render into Qt's framebuffer, for the constructor.
  static OccHandle<Graphic3d_GraphicDriver> createGraphicDriver();

  const OccHandle<V3d_Viewer>& viewer() const { return _viewer; }
  const OccHandle<V3d_View>& view() const { return _view; }
  const OccHandle<AIS_InteractiveContext>& context() const { return _context; }

  // True once OCCT has successfully wrapped Qt's OpenGL context.
  bool isGlReady() const { return _glReady; }
  // Multi-line driver/renderer/version report, for the Graphics Information dialog.
  QString glInfo() const { return _glInfo; }
  // One-line summary, e.g. "OpenGL 4.6 · Mesa Intel(R) HD Graphics 520".
  QString glSummary() const { return _glSummary; }

  // Schedules a full redraw. Call after changing displayed objects (styles,
  // visibility, new shapes). Plain update() only redraws OCCT's immediate layer
  // (hover highlight), which is what keeps hovering cheap on large models.
  void invalidateScene();

  // Fits the camera to the scene; before the first initializeGL, on the first frame after it.
  void fitAll();
  void setStandardView(V3d_TypeOfOrientation orientation);
  void setPerspective(bool enabled);
  bool isPerspective() const;
  // The camera now, and back to a stored one (saved views). No-ops before OpenGL is ready.
  CameraState cameraState() const;
  void setCameraState(const CameraState& state);
  // Takes a linked view's camera (docs/designs/side-by-side-views.md): as setCameraState, but
  // not reported back as cameraChanged, and with small parts skipped while it keeps moving.
  void followCamera(const CameraState& state);
  void setMsaaSamples(int samples);
  int msaaSamples() const;
  void setShowFrameRate(bool enabled);

  // Background and lighting preferences; both take effect immediately.
  void setBackground(const BackgroundStyle& style);
  const BackgroundStyle& background() const { return _background; }
  void setLighting(LightingPreset preset);
  LightingPreset lighting() const { return _lighting; }

  // Renders the current scene and camera to an image of width x height pixels
  // (clamped to 1..MaxExportSize), without disturbing the on-screen view. The size
  // may differ from the widget's; the camera's field of view is kept (a different
  // aspect ratio shows more or less of the scene). Transparent returns ARGB32 with
  // real alpha; the others return opaque RGB32. Returns a null image when the
  // viewport is not ready. Must be called from the GUI thread.
  static constexpr int MaxExportSize = 8192;
  QImage renderImage(int width, int height, ExportBackground background);
  // Size in device pixels of the on-screen framebuffer (what a 1:1 export uses).
  QSize framebufferSize() const;

  // While measuring, left clicks toggle entities in the selection (accumulating
  // picks) instead of replacing it. Shift+click always toggles.
  void setAccumulatingSelection(bool accumulate);
  // Model-space length (mm) covered by this many logical pixels at the view center.
  double pixelsToModel(double logicalPixels) const;

  // A 2D marker drawn over the 3D view at a world point (e.g. where a click
  // would snap), with an optional caption. Drawn with QPainter after OCCT, so
  // moving it only repaints the overlay, never the scene.
  struct OverlayMarker {
    gp_Pnt point;
    QString caption;
  };
  void setOverlayMarker(const std::optional<OverlayMarker>& marker);
  const std::optional<OverlayMarker>& overlayMarker() const { return _overlay; }

  // At most one handler; null removes it. Not owned.
  void setDragHandler(DragHandler* handler);
  // A handler offered every plain left press, wherever it lands ('detected' may be null), before
  // the drag handler and navigation (e.g. sketching markup). At most one; null removes it. Not
  // owned.
  void setPressHandler(DragHandler* handler);
  DragHandler* pressHandler() const { return _pressHandler; }

  QSize minimumSizeHint() const override { return {200, 150}; }

Q_SIGNALS:
  void glInitialized(bool ok, const QString& message);
  void selectionChanged();
  // Hover detection was updated (the entity under the cursor may have changed).
  void hoverUpdated();
  // The widget's device pixel ratio changed (moved to a screen with other scaling).
  // Queued: presentations sized in device pixels can be rebuilt outside painting.
  void devicePixelRatioChanged();
  // The camera moved (orbit, pan, zoom, a fit, a standard or saved view, the projection), seen
  // when the frame showing it is drawn. Not for followCamera, nor for the view's first frame.
  void cameraChanged();

protected:
  bool event(QEvent* event) override;
  void initializeGL() override;
  void paintGL() override;

  void mousePressEvent(QMouseEvent* event) override;
  void mouseReleaseEvent(QMouseEvent* event) override;
  void mouseMoveEvent(QMouseEvent* event) override;
  void wheelEvent(QWheelEvent* event) override;
  void leaveEvent(QEvent* event) override;

  // AIS_ViewController
  void handleViewRedraw(const OccHandle<AIS_InteractiveContext>& context,
                        const OccHandle<V3d_View>& view) override;
  void handleMoveTo(const OccHandle<AIS_InteractiveContext>& context,
                    const OccHandle<V3d_View>& view) override;
  void OnSelectionChanged(const OccHandle<AIS_InteractiveContext>& context,
                          const OccHandle<V3d_View>& view) override;

private:
  void updateOverlayPosition();
  // The widget's size in device pixels, and telling OCCT's window about a new size. paintGL
  // does it every frame; a fit does it first, since the widget may have been resized since the
  // last frame and the fit needs the right aspect ratio.
  NCollection_Vec2<int> widgetPixelSize() const;
  void syncViewSize(const NCollection_Vec2<int>& pixels);
  void resizeEvent(QResizeEvent* event) override;
  // While the camera moves, parts smaller than a few pixels are skipped so orbiting
  // big assemblies stays fluid on old GPUs; full detail returns when it stops.
  void setNavigating(bool navigating);
  NCollection_Vec2<int> toViewPixels(const QPointF& logicalPos) const;
  void configureNavigation();
  void collectGlInfo(int glMajor, int glMinor);
  void applyBackground(const BackgroundStyle& style);
  void applyLighting();
  QImage dumpView(int width, int height);
  void failGl(const QString& message);

  OccHandle<V3d_Viewer> _viewer;
  OccHandle<V3d_View> _view;
  OccHandle<AIS_InteractiveContext> _context;
  OccHandle<AIS_ViewCube> _viewCube;
  OccHandle<V3d_DirectionalLight> _headlight;
  OccHandle<V3d_AmbientLight> _ambientLight;
  BackgroundStyle _background;
  LightingPreset _lighting = LightingPreset::Default;

  QString _glInfo;
  QString _glSummary;
  bool _glReady = false;
  bool _fitAllPending = false; // fitAll before the view had a window: done on its first frame
  bool _glFailed = false;
  qreal _lastDpr = 0.0; // 0 until the first check

  // Emits devicePixelRatioChanged (queued) when the ratio differs from the last check.
  void checkDevicePixelRatio();
  DragHandler* _dragHandler = nullptr;
  DragHandler* _pressHandler = nullptr;
  DragHandler* _activeDrag = nullptr; // the handler that took the current drag
  bool _dragging = false;
  // Small-object culling while the camera moves (see setNavigating).
  bool _navigating = false;
  QTimer _navigationEnd;
  std::optional<CameraState> _reportedCamera; // the camera cameraChanged last stood for
  NCollection_Vec2<int> _dragStart;
  std::optional<OverlayMarker> _overlay;
  OverlayWidget* _overlayWidget = nullptr;
};

} // namespace sc::render
