#include "library/tabledelegates/sessionplayeddelegate.h"

#include <QIcon>
#include <QPainter>
#include <algorithm>

#include "moc_sessionplayeddelegate.cpp"

namespace {
constexpr int kIconSize = 16;
} // anonymous namespace

void SessionPlayedDelegate::paintItem(
        QPainter* painter,
        const QStyleOptionViewItem& option,
        const QModelIndex& index) const {
    paintItemBackground(painter, option, index);
    paintCheckMark(painter, option.rect, index);
    if (option.state & QStyle::State_HasFocus) {
        drawBorder(painter, m_focusBorderColor, option.rect);
    }
}

// static
void SessionPlayedDelegate::paintCheckMark(
        QPainter* painter,
        const QRect& rect,
        const QModelIndex& index) {
    const QIcon icon = index.data(Qt::DecorationRole).value<QIcon>();
    if (icon.isNull()) {
        return;
    }
    const int size = std::min({kIconSize, rect.width(), rect.height()});
    QRect iconRect(0, 0, size, size);
    iconRect.moveCenter(rect.center());
    icon.paint(painter, iconRect);
}
