#pragma once

// AIS container aliases (see core/OccCompat.h).

#include <AIS_InteractiveObject.hxx>
#include <NCollection_List.hxx>

namespace sc::occ {

// OCCT 8's RTTI macros (DEFINE_STANDARD_RTTI_INLINE, ...) name `occ::handle`. In a file that also
// sees this namespace, `occ::` inside namespace sc means sc::occ, so forward the name: without it
// a class declared with those macros under sc fails to compile wherever this header comes first.
using ::occ::handle;

using InteractiveList = NCollection_List<opencascade::handle<AIS_InteractiveObject>>;

} // namespace sc::occ
