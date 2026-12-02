#include "core/Pattern.h"

#include <gp_Vec.hxx>

#include <cmath>

namespace sc::core {

namespace {

constexpr double TwoPi = 2.0 * 3.14159265358979323846;

} // namespace

std::vector<gp_Trsf> patternTransforms(const PatternSpec& spec) {
  std::vector<gp_Trsf> copies;
  if (spec.kind == PatternSpec::Kind::Circular) {
    const double step = spec.fullCircle ? TwoPi / spec.count : spec.totalAngle / (spec.count - 1);
    if (spec.count < 2 || spec.count - 1 > MaxPatternCopies || !std::isfinite(step) ||
        std::abs(step) < 1e-12) {
      return copies;
    }
    for (int i = 1; i < spec.count; ++i) {
      gp_Trsf turn;
      turn.SetRotation(spec.axis, step * i);
      copies.push_back(turn);
    }
    return copies;
  }
  const int count2 = spec.secondDirection ? spec.count2 : 1;
  const long long total = static_cast<long long>(spec.count) * count2;
  if (spec.count < 1 || count2 < 1 || total < 2 || total - 1 > MaxPatternCopies ||
      (spec.count > 1 && spec.spacing == 0.0) || (count2 > 1 && spec.spacing2 == 0.0)) {
    return copies;
  }
  for (int j = 0; j < count2; ++j) {
    for (int i = 0; i < spec.count; ++i) {
      if (i == 0 && j == 0) {
        continue; // the original
      }
      gp_Trsf move;
      move.SetTranslation(gp_Vec(spec.direction) * (spec.spacing * i) +
                          gp_Vec(spec.direction2) * (spec.spacing2 * j));
      copies.push_back(move);
    }
  }
  return copies;
}

} // namespace sc::core
