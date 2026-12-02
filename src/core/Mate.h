#pragma once

#include <TopoDS_Shape.hxx>
#include <gp_Ax1.hxx>
#include <gp_Trsf.hxx>

#include <optional>
#include <string>

namespace sc::core {

// Mate (docs/designs/assembly-editor.md, decision 8): moves one part so that a feature of it meets
// a feature of another, once. Nothing is stored: there is no constraint to solve later.

// What a picked vertex, edge or face offers to a mate.
struct MateFeature {
  enum class Kind {
    Plane, // a flat face: 'axis' is a point on it and its outward normal
    Axis,  // a cylinder, cone or revolved face, a straight edge, a circle or an ellipse
    Point, // a vertex, or a sphere's centre
  };
  Kind kind = Kind::Point;
  gp_Ax1 axis;
  bool hasCentre = false; // an Axis whose location is a centre (circles, ellipses)
};

// The feature of a picked entity, in world coordinates (pass a world shape); nothing for one
// that has none (a free-form face, a B-spline edge, a mesh face).
std::optional<MateFeature> mateFeatureOf(const TopoDS_Shape& worldShape);

enum class MateKind { FaceToFace, AxisToAxis, PointToPoint };

struct MateOptions {
  double offset = 0.0; // mm: the gap between two faces, or a shift along the shared axis
  bool flip = false;   // faces facing the same way rather than each other; the axis reversed
};

struct MateResult {
  bool ok = false;
  std::string error;
  MateKind kind = MateKind::PointToPoint;
  gp_Trsf transform; // applied after the moving part's world placement
};

// The move that brings 'moving' onto 'target':
// - two planes: the moving face turns to face the target (or the same way, flipped) and comes
//   to lie on it, 'offset' away along the target's normal; it does not slide along the plane;
// - two axes: the moving axis turns onto the target's (the nearer of its two directions,
//   unless flipped) and moves across to it, keeping its position along it, plus 'offset'; when
//   both are circles (or ellipses) their centres meet;
// - two points (a circle's centre counts as one): the moving one goes onto the target, no turn.
// Every turn is the smallest that does the job, about the moving feature's own point, so the part
// keeps its orientation about the shared normal or axis where it can.
MateResult mate(const MateFeature& moving, const MateFeature& target, const MateOptions& options = {});

} // namespace sc::core
