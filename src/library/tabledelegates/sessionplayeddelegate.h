#pragma once

#include "library/tabledelegates/tableitemdelegate.h"

/// The check mark of the tracks that were played since Mixxx was started, in
/// the middle of its cell.
class SessionPlayedDelegate : public TableItemDelegate {
    Q_OBJECT
  public:
    explicit SessionPlayedDelegate(QTableView* pTableView)
            : TableItemDelegate(pTableView) {
    }

    void paintItem(
            QPainter* painter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override;

    /// Also for tables that are not a WTrackTableView.
    static void paintCheckMark(
            QPainter* painter,
            const QRect& rect,
            const QModelIndex& index);
};
