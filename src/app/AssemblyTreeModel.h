#pragma once

#include "core/AssemblyIndex.h"

#include <QAbstractItemModel>
#include <QIcon>

#include <functional>
#include <memory>
#include <optional>
#include <vector>

namespace sc::app {

// Qt item model over an AssemblyIndex. The check box of each row shows and
// toggles visibility (tri-state for partly visible assemblies).
class AssemblyTreeModel : public QAbstractItemModel {
  Q_OBJECT

public:
  // Answers whether a part instance is currently shown.
  using PartVisibility = std::function<bool(core::NodeId part)>;

  explicit AssemblyTreeModel(QObject* parent = nullptr);

  void setModel(std::shared_ptr<const core::AssemblyIndex> index, PartVisibility visibility);
  const std::shared_ptr<const core::AssemblyIndex>& assembly() const { return _index; }

  core::NodeId nodeId(const QModelIndex& index) const;
  QModelIndex indexOf(core::NodeId node) const;

  // Re-reads visibility for every row (call after hide/show/isolate).
  void refreshVisibility();

  QModelIndex index(int row, int column, const QModelIndex& parent = {}) const override;
  QModelIndex parent(const QModelIndex& child) const override;
  int rowCount(const QModelIndex& parent = {}) const override;
  int columnCount(const QModelIndex& parent = {}) const override;
  QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
  bool setData(const QModelIndex& index, const QVariant& value, int role = Qt::EditRole) override;
  Qt::ItemFlags flags(const QModelIndex& index) const override;
  // Rows drag out as node ids, to be dropped on an assembly (docs/designs/assembly-editor.md).
  QStringList mimeTypes() const override;
  QMimeData* mimeData(const QModelIndexList& indexes) const override;
  Qt::DropActions supportedDragActions() const override { return Qt::CopyAction; }
  // An assembly's tree takes rows dropped onto its sub-assemblies (docs/designs/assembly-editor.md,
  // decision 13): nodesDropped says so, and the owner moves them. Off for a file's tree.
  void setAcceptsDrops(bool accepts) { _acceptsDrops = accepts; }
  Qt::DropActions supportedDropActions() const override {
    return _acceptsDrops ? Qt::CopyAction : Qt::IgnoreAction;
  }
  bool canDropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                       const QModelIndex& parent) const override;
  bool dropMimeData(const QMimeData* data, Qt::DropAction action, int row, int column,
                    const QModelIndex& parent) override;

  // What mimeData wrote: the tree model the rows came from (compare it with live models only)
  // and their node ids; nothing for other data.
  struct DraggedNodes {
    const AssemblyTreeModel* source = nullptr;
    std::vector<core::NodeId> nodes;
  };
  static std::optional<DraggedNodes> draggedNodes(const QMimeData* data);
  QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

Q_SIGNALS:
  // The user toggled a check box; the owner applies it and calls refreshVisibility().
  void visibilityRequested(core::NodeId node, bool visible);
  // Rows of 'source' were dropped onto the assembly row 'target' of this tree (node ids; a QList,
  // as std::vector<int> has a metatype of its own elsewhere).
  void nodesDropped(const sc::app::AssemblyTreeModel* source, const QList<int>& nodes, int target);

private:
  void computeVisibleCounts();

  std::shared_ptr<const core::AssemblyIndex> _index;
  PartVisibility _visibility;
  std::vector<int> _rowInParent;  // per node
  std::vector<int> _visibleParts; // per node: visible part instances in subtree
  std::vector<int> _totalParts;   // per node: part instances in subtree
  bool _acceptsDrops = false;
  QIcon _assemblyIcon;
  QIcon _partIcon;
};

} // namespace sc::app
