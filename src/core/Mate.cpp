#include "core/Mate.h"

#include "core/Measure.h"

#include <gp_Pln.hxx>
#include <gp_Vec.hxx>

#include <cmath>

namespace sc::core {

namespace {

constexpr double Pi = 3.14159265358979323846;
constexpr double AngularTolerance = 1e-9;

// The smallest turn about 'pivot' that makes 'from' point along 'to'.
gp_Trsf turnOnto(const gp_Dir& from, const gp_Dir& to, const gp_Pnt& pivot) {
  gp_Trsf turn;
  const double angle = from.Angle(to);
  if (angle < AngularTolerance) {
    return turn;
  }
  gp_Vec axis = gp_Vec(from).Crossed(gp_Vec(to));
  if (angle > Pi - AngularTolerance || axis.Magnitude() < AngularTolerance) {
    // Opposite: any axis across 'from' turns it round; take the one nearest a world axis.
    const gp_Dir candidates[] = {gp::DX(), gp::DY(), gp::DZ()};
    double best = 2.0;
    for (const gp_Dir& candidate : candidates) {
      const double along = std::abs(candidate.Dot(from));
      if (along < best) {
        best = along;
        axis = gp_Vec(from).Crossed(gp_Vec(candidate));
      }
    }
  }
  turn.SetRotation(gp_Ax1(pivot, gp_Dir(axis)), angle);
  return turn;
}

gp_Trsf translation(const gp_Vec& by) {
  gp_Trsf moved;
  moved.SetTranslation(by);
  return moved;
}

bool isPointLike(const MateFeature& feature) {
  return feature.kind == MateFeature::Kind::Point ||
         (feature.kind == MateFeature::Kind::Axis && feature.hasCentre);
}

} // namespace

std::optional<MateFeature> mateFeatureOf(const TopoDS_Shape& worldShape) {
  if (worldShape.IsNull()) {
    return std::nullopt;
  }
  const measure::EntityInfo info = measure::entityInfo(worldShape);
  MateFeature feature;
  switch (info.kind) {
  case measure::EntityKind::Vertex:
    feature.kind = MateFeature::Kind::Point;
    feature.axis = gp_Ax1(info.point, gp::DZ());
    return feature;
  case measure::EntityKind::Edge:
    if (!info.edge) {
      return std::nullopt;
    }
    if (info.edge->curve == measure::CurveKind::Line && info.edge->direction) {
      feature.kind = MateFeature::Kind::Axis;
      feature.axis = gp_Ax1(info.edge->start, *info.edge->direction);
      return feature;
    }
    if (info.edge->axis) { // circles and ellipses: centre and normal
      feature.kind = MateFeature::Kind::Axis;
      feature.axis = *info.edge->axis;
      feature.hasCentre = true;
      return feature;
    }
    return std::nullopt;
  case measure::EntityKind::Face:
    if (const std::optional<gp_Pln> plane = measure::planeOfFace(worldShape)) {
      feature.kind = MateFeature::Kind::Plane;
      feature.axis = plane->Axis();
      return feature;
    }
    if (!info.face || !info.face->axis) {
      return std::nullopt;
    }
    if (info.face->surface == measure::SurfaceKind::Sphere) {
      feature.kind = MateFeature::Kind::Point;
      feature.axis = *info.face->axis; // through the centre
      return feature;
    }
    feature.kind = MateFeature::Kind::Axis; // cylinder, cone, torus, revolution
    feature.axis = *info.face->axis;
    return feature;
  default:
    return std::nullopt;
  }
}

MateResult mate(const MateFeature& moving, const MateFeature& target, const MateOptions& options) {
  MateResult result;
  using Kind = MateFeature::Kind;
  if (moving.kind == Kind::Plane && target.kind == Kind::Plane) {
    result.kind = MateKind::FaceToFace;
    const gp_Dir normal = target.axis.Direction();
    const gp_Dir wanted = options.flip ? normal : normal.Reversed();
    const gp_Trsf turn = turnOnto(moving.axis.Direction(), wanted, moving.axis.Location());
    // Then straight across, onto the target plane plus the offset: no slide along it.
    const gp_Pnt onFace = moving.axis.Location().Transformed(turn);
    const double across = gp_Vec(onFace, target.axis.Location()).Dot(gp_Vec(normal)) + options.offset;
    result.transform = translation(gp_Vec(normal) * across) * turn;
    result.ok = true;
    return result;
  }
  if (moving.kind == Kind::Axis && target.kind == Kind::Axis) {
    result.kind = MateKind::AxisToAxis;
    gp_Dir direction = target.axis.Direction();
    if (moving.axis.Direction().Dot(direction) < 0.0) {
      direction.Reverse(); // an axis has no sense: take the nearer one
    }
    if (options.flip) {
      direction.Reverse();
    }
    const gp_Trsf turn = turnOnto(moving.axis.Direction(), direction, moving.axis.Location());
    const gp_Pnt origin = moving.axis.Location().Transformed(turn);
    gp_Vec across(origin, target.axis.Location());
    if (!(moving.hasCentre && target.hasCentre)) {
      // Keep the position along the axis: move only across it.
      const gp_Vec along = gp_Vec(target.axis.Direction());
      across -= along * across.Dot(along);
    }
    across += gp_Vec(direction) * options.offset;
    result.transform = translation(across) * turn;
    result.ok = true;
    return result;
  }
  if (isPointLike(moving) && isPointLike(target)) {
    result.kind = MateKind::PointToPoint;
    result.transform = translation(gp_Vec(moving.axis.Location(), target.axis.Location()));
    result.ok = true;
    return result;
  }
  result.error = "Pick two flat faces, two axes (cylinders, straight edges, circles) or two points "
                 "(corners, circle or sphere centres).";
  return result;
}

} // namespace sc::core
