#pragma once

#include <gp_Ax1.hxx>
#include <gp_Dir.hxx>
#include <gp_Trsf.hxx>

#include <vector>

namespace sc::core {

// Pattern copies of an instance (docs/designs/assembly-editor.md, decision 14): plain instances,
// no pattern feature is kept. Counts include the original.
struct PatternSpec {
  enum class Kind { Linear, Circular };
  Kind kind = Kind::Linear;

  // Linear: 'count' along 'direction', 'spacing' apart (mm); with a second direction, a grid.
  gp_Dir direction = gp::DX();
  int count = 3;
  double spacing = 10.0;
  bool secondDirection = false;
  gp_Dir direction2 = gp::DY();
  int count2 = 2;
  double spacing2 = 10.0;

  // Circular: 'count' about 'axis', spread evenly around the whole circle, or over 'totalAngle'
  // (radians; the first and last copies at its two ends).
  gp_Ax1 axis = gp::OZ();
  bool fullCircle = true;
  double totalAngle = 3.14159265358979323846 / 2.0;
};

inline constexpr int MaxPatternCopies = 1000;

// One world transform per copy (the original excluded), in order. Nothing for fewer than two in
// any direction's count, a zero spacing or angle, or more than MaxPatternCopies copies.
std::vector<gp_Trsf> patternTransforms(const PatternSpec& spec);

} // namespace sc::core
