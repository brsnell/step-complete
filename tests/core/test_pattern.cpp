#include "core/Pattern.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace sc;

namespace {

constexpr double Pi = 3.14159265358979323846;

gp_Pnt moved(const gp_Pnt& point, const gp_Trsf& trsf) {
  return point.Transformed(trsf);
}

void expectNear(const gp_Pnt& actual, const gp_Pnt& expected) {
  EXPECT_LT(actual.Distance(expected), 1e-9) << actual.X() << ", " << actual.Y() << ", " << actual.Z();
}

} // namespace

TEST(Pattern, LinearCopiesAlongADirection) {
  core::PatternSpec spec;
  spec.direction = gp::DY();
  spec.count = 4;
  spec.spacing = 25.0;
  const auto copies = core::patternTransforms(spec);
  ASSERT_EQ(copies.size(), 3U); // the original is not one of them
  expectNear(moved(gp_Pnt(1, 0, 0), copies[0]), gp_Pnt(1, 25, 0));
  expectNear(moved(gp_Pnt(1, 0, 0), copies[2]), gp_Pnt(1, 75, 0));
}

TEST(Pattern, AGridFillsBothDirections) {
  core::PatternSpec spec;
  spec.count = 3;
  spec.spacing = 10.0;
  spec.secondDirection = true;
  spec.direction2 = gp::DZ();
  spec.count2 = 2;
  spec.spacing2 = 5.0;
  const auto copies = core::patternTransforms(spec);
  ASSERT_EQ(copies.size(), 5U);
  expectNear(moved(gp_Pnt(), copies.back()), gp_Pnt(20, 0, 5));
  expectNear(moved(gp_Pnt(), copies[2]), gp_Pnt(0, 0, 5)); // the second row starts over
}

TEST(Pattern, CircularSpreadsAroundOrOverAnAngle) {
  core::PatternSpec spec;
  spec.kind = core::PatternSpec::Kind::Circular;
  spec.axis = gp_Ax1(gp_Pnt(10, 0, 0), gp::DZ());
  spec.count = 4;
  const auto around = core::patternTransforms(spec);
  ASSERT_EQ(around.size(), 3U);
  expectNear(moved(gp_Pnt(20, 0, 0), around[0]), gp_Pnt(10, 10, 0)); // a quarter turn about (10, 0)
  expectNear(moved(gp_Pnt(20, 0, 0), around[1]), gp_Pnt(0, 0, 0));

  spec.fullCircle = false;
  spec.totalAngle = Pi; // the last copy at the end of the half turn
  spec.count = 3;
  const auto arc = core::patternTransforms(spec);
  ASSERT_EQ(arc.size(), 2U);
  expectNear(moved(gp_Pnt(20, 0, 0), arc[0]), gp_Pnt(10, 10, 0));
  expectNear(moved(gp_Pnt(20, 0, 0), arc[1]), gp_Pnt(0, 0, 0));
}

TEST(Pattern, NothingForAnEmptyOrHugePattern) {
  core::PatternSpec spec;
  spec.count = 1;
  EXPECT_TRUE(core::patternTransforms(spec).empty());
  spec.count = 3;
  spec.spacing = 0.0;
  EXPECT_TRUE(core::patternTransforms(spec).empty());
  spec.spacing = 1.0;
  spec.count = core::MaxPatternCopies + 2;
  EXPECT_TRUE(core::patternTransforms(spec).empty());
  spec.kind = core::PatternSpec::Kind::Circular;
  spec.count = 1;
  EXPECT_TRUE(core::patternTransforms(spec).empty());
  spec.count = 3;
  spec.fullCircle = false;
  spec.totalAngle = 0.0;
  EXPECT_TRUE(core::patternTransforms(spec).empty());
}
