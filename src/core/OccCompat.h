#pragma once

// Container aliases and helpers for OCCT 8.
//
// OCCT 8 deprecates the per-container typedefs (TDF_LabelSequence, TColStd_*, TopTools_*, ...) in
// favor of spelling the NCollection templates directly; these aliases name them once.

#include <NCollection_HSequence.hxx>
#include <NCollection_IndexedDataMap.hxx>
#include <NCollection_IndexedMap.hxx>
#include <NCollection_List.hxx>
#include <NCollection_Map.hxx>
#include <NCollection_Sequence.hxx>
#include <Standard_Failure.hxx>
#include <TCollection_AsciiString.hxx>
#include <TCollection_ExtendedString.hxx>
#include <TDF_Label.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS_Shape.hxx>

#include <string>

namespace sc::occ {

// OCCT 8's RTTI macros (DEFINE_STANDARD_RTTI_INLINE, ...) name `occ::handle`. In a file that also
// sees this namespace, `occ::` inside namespace sc means sc::occ, so forward the name: without it
// a class declared with those macros under sc fails to compile wherever this header comes first.
using ::occ::handle;

using LabelSequence = NCollection_Sequence<TDF_Label>;
using AsciiStringSequence = NCollection_Sequence<TCollection_AsciiString>;
using HExtendedStringSequence = NCollection_HSequence<TCollection_ExtendedString>;
using StringStringMap = NCollection_IndexedDataMap<TCollection_AsciiString, TCollection_AsciiString>;
using AsciiStringMap = NCollection_Map<TCollection_AsciiString>;
using ShapeList = NCollection_List<TopoDS_Shape>;
using IndexedShapeMap = NCollection_IndexedMap<TopoDS_Shape, TopTools_ShapeMapHasher>;

// Message of an OCCT exception.
inline std::string errorMessage(const Standard_Failure& failure) {
  const char* text = failure.what();
  return text != nullptr ? std::string(text) : std::string("unknown error");
}

} // namespace sc::occ
