#pragma once

#include <gp_Trsf.hxx>

#include <QMetaType>

// gp_Trsf travels in Qt signals (the placement gizmo and panel, docs/designs/assembly-editor.md).
Q_DECLARE_METATYPE(gp_Trsf)
