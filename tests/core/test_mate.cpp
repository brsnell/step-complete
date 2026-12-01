#include "core/Mate.h"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakeSphere.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <gp_Vec.hxx>

#include <gtest/gtest.h>

#include <cmath>

using namespace sc;
using core::MateFeature;

namespace {

MateFeature feature(MateFeature::Kind kind, const gp_Pnt& at, const gp_Dir& direction,
                    bool hasCentre = false) {
  MateFeature result;
  result.kind = kind;
  result.axis = gp_Ax1(at, direction);
  result.hasCentre = hasCentre;
  return result;
}

void expectNear(const gp_Pnt& actual, const gp_Pnt& expected, double tolerance = 1e-9) {
  EXPECT_LT(actual.Distance(expected), tolerance) << actual.X() << ", " << actual.Y() << ", " << actual.Z();
}

void expectSameDirection(const gp_Dir& actual, const gp_Dir& expected) {
  EXPECT_LT(actual.Angle(expected), 1e-9) << actual.X() << ", " << actual.Y() << ", " << actual.Z();
}

// The first face of 'shape' whose surface is 'type' and, for planes, whose centre has this Z.
TopoDS_Shape faceOf(const TopoDS_Shape& shape, GeomAbs_SurfaceType type) {
  for (TopExp_Explorer face(shape, TopAbs_FACE); face.More(); face.Next()) {
    if (BRepAdaptor_Surface(TopoDS::Face(face.Current())).GetType() == type) {
      return face.Current();
    }
  }
  return {};
}

TopoDS_Shape edgeOf(const TopoDS_Shape& shape, GeomAbs_CurveType type) {
  for (TopExp_Explorer edge(shape, TopAbs_EDGE); edge.More(); edge.Next()) {
    if (BRepAdaptor_Curve(TopoDS::Edge(edge.Current())).GetType() == type) {
      return edge.Current();
    }
  }
  return {};
}

} // namespace

TEST(Mate, FaceToFaceTurnsTheFaceToMeetTheTarget) {
  // A top face at z = 10 onto a top face at z = 20: turned over, lying on it.
  const MateFeature moving = feature(MateFeature::Kind::Plane, gp_Pnt(0, 0, 10), gp::DZ());
  const MateFeature target = feature(MateFeature::Kind::Plane, gp_Pnt(100, 0, 20), gp::DZ());
  const core::MateResult result = core::mate(moving, target);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.kind, core::MateKind::FaceToFace);
  EXPECT_NEAR(gp_Pnt(5, 5, 10).Transformed(result.transform).Z(), 20.0, 1e-9);
  expectSameDirection(gp::DZ().Transformed(result.transform), gp::DZ().Reversed());
  expectNear(gp_Pnt(0, 0, 10).Transformed(result.transform), gp_Pnt(0, 0, 20)); // no slide

  core::MateOptions options;
  options.offset = 2.0;
  EXPECT_NEAR(gp_Pnt(5, 5, 10).Transformed(core::mate(moving, target, options).transform).Z(), 22.0, 1e-9);
  options.flip = true; // the same way: no turn, just lifted onto the plane plus the gap
  const gp_Trsf flipped = core::mate(moving, target, options).transform;
  expectSameDirection(gp::DZ().Transformed(flipped), gp::DZ());
  expectNear(gp_Pnt(5, 5, 10).Transformed(flipped), gp_Pnt(5, 5, 22));
}

TEST(Mate, FaceToFaceAtAnAngle) {
  // A face looking along +X onto one looking along +Y: a quarter turn, then across.
  const MateFeature moving = feature(MateFeature::Kind::Plane, gp_Pnt(10, 0, 0), gp::DX());
  const MateFeature target = feature(MateFeature::Kind::Plane, gp_Pnt(0, 30, 0), gp::DY());
  const core::MateResult result = core::mate(moving, target);
  ASSERT_TRUE(result.ok);
  expectSameDirection(gp::DX().Transformed(result.transform), gp::DY().Reversed());
  EXPECT_NEAR(gp_Pnt(10, 0, 0).Transformed(result.transform).Y(), 30.0, 1e-9);
}

TEST(Mate, AxisToAxisAlignsAndKeepsThePositionAlongTheAxis) {
  // An X axis through the origin onto a Y axis through (0, 10, 5).
  const MateFeature moving = feature(MateFeature::Kind::Axis, gp_Pnt(0, 0, 0), gp::DX());
  const MateFeature target = feature(MateFeature::Kind::Axis, gp_Pnt(0, 10, 5), gp::DY());
  const core::MateResult result = core::mate(moving, target);
  ASSERT_TRUE(result.ok) << result.error;
  EXPECT_EQ(result.kind, core::MateKind::AxisToAxis);
  expectSameDirection(gp::DX().Transformed(result.transform), gp::DY());
  expectNear(gp_Pnt(0, 0, 0).Transformed(result.transform), gp_Pnt(0, 0, 5)); // across only

  core::MateOptions options;
  options.offset = 3.0;
  options.flip = true;
  const gp_Trsf flipped = core::mate(moving, target, options).transform;
  expectSameDirection(gp::DX().Transformed(flipped), gp::DY().Reversed());
  expectNear(gp_Pnt(0, 0, 0).Transformed(flipped), gp_Pnt(0, -3, 5));
}

TEST(Mate, TwoCirclesShareTheirCentre) {
  // A bolt's circle into a hole's circle: coaxial, and the centres meet.
  const MateFeature bolt = feature(MateFeature::Kind::Axis, gp_Pnt(0, 0, 0), gp::DZ(), true);
  const MateFeature hole = feature(MateFeature::Kind::Axis, gp_Pnt(40, 10, 8), gp::DZ().Reversed(), true);
  const core::MateResult result = core::mate(bolt, hole);
  ASSERT_TRUE(result.ok);
  expectNear(gp_Pnt(0, 0, 0).Transformed(result.transform), gp_Pnt(40, 10, 8));
  expectSameDirection(gp::DZ().Transformed(result.transform), gp::DZ()); // the nearer direction: no turn
}

TEST(Mate, PointsMeetWithoutATurn) {
  const MateFeature corner = feature(MateFeature::Kind::Point, gp_Pnt(1, 2, 3), gp::DZ());
  const MateFeature centre = feature(MateFeature::Kind::Axis, gp_Pnt(10, 20, 30), gp::DX(), true);
  const core::MateResult result = core::mate(corner, centre);
  ASSERT_TRUE(result.ok);
  EXPECT_EQ(result.kind, core::MateKind::PointToPoint);
  expectNear(gp_Pnt(1, 2, 3).Transformed(result.transform), gp_Pnt(10, 20, 30));
  expectSameDirection(gp::DY().Transformed(result.transform), gp::DY());
}

TEST(Mate, MismatchedFeaturesAreRefused) {
  const MateFeature plane = feature(MateFeature::Kind::Plane, gp_Pnt(), gp::DZ());
  const MateFeature line = feature(MateFeature::Kind::Axis, gp_Pnt(), gp::DX());
  const MateFeature corner = feature(MateFeature::Kind::Point, gp_Pnt(), gp::DZ());
  for (const auto& [a, b] :
       {std::make_pair(plane, line), std::make_pair(line, corner), std::make_pair(corner, plane)}) {
    const core::MateResult result = core::mate(a, b);
    EXPECT_FALSE(result.ok);
    EXPECT_FALSE(result.error.empty());
  }
}

TEST(Mate, FeaturesOfPickedEntities) {
  const TopoDS_Shape box = BRepPrimAPI_MakeBox(gp_Pnt(0, 0, 0), 10, 20, 30).Shape();
  // The box's faces point out of it: the one at z = 30 looks up, the one at z = 0 down.
  for (TopExp_Explorer face(box, TopAbs_FACE); face.More(); face.Next()) {
    const auto plane = core::mateFeatureOf(face.Current());
    ASSERT_TRUE(plane);
    EXPECT_EQ(plane->kind, MateFeature::Kind::Plane);
    const gp_Pnt on = plane->axis.Location();
    const gp_Pnt outside = on.Translated(gp_Vec(plane->axis.Direction()) * 1.0);
    const bool inside = outside.X() > 0 && outside.X() < 10 && outside.Y() > 0 && outside.Y() < 20 &&
                        outside.Z() > 0 && outside.Z() < 30;
    EXPECT_FALSE(inside);
  }

  const TopoDS_Shape cylinder = BRepPrimAPI_MakeCylinder(gp_Ax2(gp_Pnt(5, 5, 0), gp::DZ()), 3, 12).Shape();
  const auto side = core::mateFeatureOf(faceOf(cylinder, GeomAbs_Cylinder));
  ASSERT_TRUE(side);
  EXPECT_EQ(side->kind, MateFeature::Kind::Axis);
  EXPECT_FALSE(side->hasCentre);
  EXPECT_NEAR(std::abs(side->axis.Direction().Dot(gp::DZ())), 1.0, 1e-9); // along Z, either way
  const auto rim = core::mateFeatureOf(edgeOf(cylinder, GeomAbs_Circle));
  ASSERT_TRUE(rim);
  EXPECT_EQ(rim->kind, MateFeature::Kind::Axis);
  EXPECT_TRUE(rim->hasCentre);
  EXPECT_NEAR(rim->axis.Location().X(), 5.0, 1e-9);
  const auto line = core::mateFeatureOf(edgeOf(box, GeomAbs_Line));
  ASSERT_TRUE(line);
  EXPECT_EQ(line->kind, MateFeature::Kind::Axis);

  const TopoDS_Shape ball = BRepPrimAPI_MakeSphere(gp_Pnt(1, 2, 3), 4).Shape();
  const auto centre = core::mateFeatureOf(faceOf(ball, GeomAbs_Sphere));
  ASSERT_TRUE(centre);
  EXPECT_EQ(centre->kind, MateFeature::Kind::Point);
  expectNear(centre->axis.Location(), gp_Pnt(1, 2, 3));

  TopExp_Explorer vertex(box, TopAbs_VERTEX);
  const auto corner = core::mateFeatureOf(vertex.Current());
  ASSERT_TRUE(corner);
  EXPECT_EQ(corner->kind, MateFeature::Kind::Point);
  EXPECT_FALSE(core::mateFeatureOf(TopoDS_Shape()));
}
