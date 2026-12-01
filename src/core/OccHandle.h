#pragma once

#include <Standard_Handle.hxx>

namespace sc {

// OCCT's smart pointer. OCCT 8 names it occ::handle<T> as well as opencascade::handle<T>; inside
// namespace sc, `occ::` means sc::occ (core/OccCompat.h), so the project spells it OccHandle.
template <class T>
using OccHandle = opencascade::handle<T>;

} // namespace sc
