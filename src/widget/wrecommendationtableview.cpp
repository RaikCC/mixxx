#include "widget/wrecommendationtableview.h"

#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>

#include "library/coverartcache.h"
#include "moc_wrecommendationtableview.cpp"
#include "util/dnd.h"

using mixxx::recommendations::RecommendationModel;
using mixxx::recommendations::Thumb;

namespace {

const QColor kThumbOffColor(0x58, 0x58, 0x58);
const QColor kThumbUpColor(0x6f, 0xd0, 0x8c);
const QColor kThumbDownColor(0xe0, 0x70, 0x60);
constexpr int kKeyBarWidth = 4;
constexpr int kKeyBarSpace = 8;

/// The two halves of the thumb cell, up on the left and down on the right.
QRect thumbRect(const QRect& cell, Thumb thumb) {
    const int half = cell.width() / 2;
    return thumb == Thumb::Up
            ? QRect(cell.left(), cell.top(), half, cell.height())
            : QRect(cell.left() + half, cell.top(), cell.width() - half, cell.height());
}

class RecommendationDelegate : public QStyledItemDelegate {
  public:
    explicit RecommendationDelegate(QTableView* pView)
            : QStyledItemDelegate(pView),
              m_pView(pView) {
        if (auto* pCache = CoverArtCache::instance()) {
            connect(pCache,
                    &CoverArtCache::coverFound,
                    this,
                    [this](const QObject* pRequester,
                            const CoverInfo& coverInfo,
                            const QPixmap& pixmap) {
                        if (pRequester != this) {
                            return;
                        }
                        m_requested.remove(coverInfo.cacheKey());
                        if (pixmap.isNull()) {
                            // Do not ask again with every repaint.
                            m_failed.insert(coverInfo.cacheKey());
                        } else {
                            m_pView->viewport()->update();
                        }
                    });
        }
    }

    void paint(QPainter* pPainter,
            const QStyleOptionViewItem& option,
            const QModelIndex& index) const override {
        const auto* pModel = static_cast<const RecommendationModel*>(index.model());
        const auto* pCandidate = pModel->candidate(index.row());
        QStyleOptionViewItem opt = option;
        // No focus frame around a single cell: a row is one thing.
        opt.state &= ~QStyle::State_HasFocus;
        if (!pCandidate) {
            opt.font.setBold(pModel->sourceGroup(index.row()) != nullptr);
            QStyledItemDelegate::paint(pPainter, opt, index);
            return;
        }
        switch (index.column()) {
        case RecommendationModel::ColumnCover:
            QStyledItemDelegate::paint(pPainter, opt, index);
            paintCover(pPainter, option.rect, pCandidate->track.cover);
            return;
        case RecommendationModel::ColumnKey: {
            const QColor color = index.data(RecommendationModel::KeyColorRole).value<QColor>();
            if (color.isValid()) {
                // The background of the whole cell, then the text beside the
                // bar, as in the key column of the library.
                QStyleOptionViewItem background = opt;
                initStyleOption(&background, index);
                background.text.clear();
                m_pView->style()->drawControl(
                        QStyle::CE_ItemViewItem, &background, pPainter, m_pView);
                pPainter->fillRect(option.rect.x(),
                        option.rect.y() + 2,
                        kKeyBarWidth,
                        option.rect.height() - 4,
                        color);
                opt.rect.adjust(kKeyBarSpace, 0, 0, 0);
            }
            QStyledItemDelegate::paint(pPainter, opt, index);
            return;
        }
        case RecommendationModel::ColumnThumb: {
            QStyledItemDelegate::paint(pPainter, opt, index);
            const int thumb = index.data(RecommendationModel::ThumbRole).toInt();
            paintThumb(pPainter,
                    option.rect,
                    Thumb::Up,
                    thumb > 0 ? kThumbUpColor : kThumbOffColor);
            paintThumb(pPainter,
                    option.rect,
                    Thumb::Down,
                    thumb < 0 ? kThumbDownColor : kThumbOffColor);
            return;
        }
        default:
            QStyledItemDelegate::paint(pPainter, opt, index);
        }
    }

  private:
    void paintCover(QPainter* pPainter, const QRect& rect, const CoverInfo& cover) const {
        if (cover.hasImage() && CoverArtCache::instance()) {
            const double scale = m_pView->devicePixelRatioF();
            const int width = static_cast<int>(rect.width() * scale);
            QPixmap pixmap = CoverArtCache::getCachedCover(cover, width);
            if (!pixmap.isNull()) {
                pixmap.setDevicePixelRatio(scale);
                pPainter->save();
                pPainter->setClipRect(rect);
                pPainter->drawPixmap(rect.topLeft(), pixmap);
                pPainter->restore();
                return;
            }
            const auto key = cover.cacheKey();
            if (!m_failed.contains(key) && !m_requested.contains(key)) {
                m_requested.insert(key);
                CoverArtCache::requestUncachedCover(this, cover, width);
            }
        }
        if (cover.color) {
            pPainter->fillRect(rect, mixxx::RgbColor::toQColor(cover.color));
        }
    }

    void paintThumb(QPainter* pPainter,
            const QRect& cell,
            Thumb thumb,
            const QColor& color) const {
        const QRect area = thumbRect(cell, thumb);
        const int size = std::min(area.width(), area.height()) - 4;
        if (size <= 0) {
            return;
        }
        const double scale = m_pView->devicePixelRatioF();
        const auto key = QPair<int, QPair<QRgb, int>>(
                static_cast<int>(thumb), {color.rgb(), static_cast<int>(size * scale)});
        auto it = m_thumbs.constFind(key);
        if (it == m_thumbs.constEnd()) {
            static const QIcon s_icon(
                    QStringLiteral(":/images/library/ic_library_thumb_up.svg"));
            QPixmap pixmap = s_icon.pixmap(QSize(size, size), scale);
            {
                QPainter tint(&pixmap);
                tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                tint.fillRect(pixmap.rect(), color);
            }
            if (thumb == Thumb::Down) {
                pixmap = pixmap.transformed(QTransform::fromScale(1, -1));
                pixmap.setDevicePixelRatio(scale);
            }
            it = m_thumbs.insert(key, pixmap);
        }
        const QRect target(area.center().x() - size / 2,
                area.center().y() - size / 2,
                size,
                size);
        pPainter->drawPixmap(target, it.value());
    }

    QTableView* const m_pView;
    mutable QSet<mixxx::cache_key_t> m_requested;
    mutable QSet<mixxx::cache_key_t> m_failed;
    mutable QHash<QPair<int, QPair<QRgb, int>>, QPixmap> m_thumbs;
};

} // anonymous namespace

WRecommendationTableView::WRecommendationTableView(
        QWidget* pParent, RecommendationModel* pModel)
        : QTableView(pParent),
          m_pModel(pModel) {
    // The same behaviour as WLibraryTableView, except for the selection:
    // there is nothing to do with several candidates at once.
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setSelectionMode(QAbstractItemView::SingleSelection);
    setEditTriggers(QAbstractItemView::NoEditTriggers);
    setWordWrap(false);
    setShowGrid(false);
    setCornerButtonEnabled(false);
    setTabKeyNavigation(false);
    setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
    setAlternatingRowColors(true);
    verticalHeader()->hide();
    horizontalHeader()->setHighlightSections(false);
    horizontalHeader()->setSectionsClickable(false);
    horizontalHeader()->setDefaultAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    horizontalHeader()->setMinimumSectionSize(16);

    setItemDelegate(new RecommendationDelegate(this));
    setModel(pModel);
    connect(pModel,
            &QAbstractItemModel::modelAboutToBeReset,
            this,
            &WRecommendationTableView::slotAboutToBeReset);
    connect(pModel,
            &QAbstractItemModel::modelReset,
            this,
            &WRecommendationTableView::slotReset);
}

void WRecommendationTableView::setMessage(const QString& message) {
    if (message != m_message) {
        m_message = message;
        viewport()->update();
    }
}

int WRecommendationTableView::selectedRow() const {
    const QModelIndexList rows = selectionModel()->selectedRows();
    return rows.isEmpty() ? -1 : rows.first().row();
}

int WRecommendationTableView::steppedRow(int row, int delta) const {
    const int step = delta < 0 ? -1 : 1;
    for (int i = 0; i < std::abs(delta); ++i) {
        int next = m_pModel->firstCandidateRow(row + step, step);
        if (next < 0) {
            next = m_pModel->firstCandidateRow(step > 0 ? 0 : m_pModel->rowCount() - 1, step);
        }
        if (next < 0) {
            return -1;
        }
        row = next;
    }
    return row;
}

void WRecommendationTableView::moveSelection(int delta) {
    const int current = selectedRow();
    const int row = current < 0 ? m_pModel->firstCandidateRow(0, 1)
                                : steppedRow(current, delta);
    if (row >= 0) {
        selectRow(row);
        scrollTo(m_pModel->index(row, RecommendationModel::ColumnTitle));
    }
}

QModelIndex WRecommendationTableView::moveCursor(
        CursorAction cursorAction, Qt::KeyboardModifiers modifiers) {
    const int column = std::max<int>(
            currentIndex().isValid() ? currentIndex().column() : 0,
            RecommendationModel::ColumnTitle);
    int row = currentIndex().isValid() ? currentIndex().row() : -1;
    int step = 1;
    switch (cursorAction) {
    case QAbstractItemView::MoveUp:
        row = steppedRow(row, -1);
        break;
    case QAbstractItemView::MoveDown:
        row = steppedRow(row, 1);
        break;
    case QAbstractItemView::MoveHome:
        row = m_pModel->firstCandidateRow(0, 1);
        break;
    case QAbstractItemView::MoveEnd:
        row = m_pModel->firstCandidateRow(m_pModel->rowCount() - 1, -1);
        break;
    case QAbstractItemView::MovePageUp:
        step = -1;
        [[fallthrough]];
    case QAbstractItemView::MovePageDown: {
        const QModelIndex index = QTableView::moveCursor(cursorAction, modifiers);
        const int target = index.isValid() ? index.row() : row;
        row = m_pModel->firstCandidateRow(target, step);
        if (row < 0) {
            row = m_pModel->firstCandidateRow(target, -step);
        }
        break;
    }
    default:
        return QTableView::moveCursor(cursorAction, modifiers);
    }
    return row < 0 ? QModelIndex() : m_pModel->index(row, column);
}

void WRecommendationTableView::focusInEvent(QFocusEvent* pEvent) {
    QTableView::focusInEvent(pEvent);
    // Something is selected whenever the list has the focus, so the load
    // buttons work at once.
    if (pEvent->reason() != Qt::MouseFocusReason && selectedRow() < 0) {
        moveSelection(1);
    }
}

void WRecommendationTableView::keyPressEvent(QKeyEvent* pEvent) {
    if (pEvent->key() == Qt::Key_Return || pEvent->key() == Qt::Key_Enter) {
        if (selectedRow() >= 0) {
            emit candidateActivated(selectedRow());
        }
        pEvent->accept();
        return;
    }
    QTableView::keyPressEvent(pEvent);
}

void WRecommendationTableView::mousePressEvent(QMouseEvent* pEvent) {
    DragAndDropHelper::mousePressed(pEvent);
    QTableView::mousePressEvent(pEvent);
    const QModelIndex index = indexAt(pEvent->pos());
    if (pEvent->button() == Qt::LeftButton && m_pModel->candidate(index.row()) &&
            index.column() == RecommendationModel::ColumnThumb) {
        const Thumb clicked = thumbRect(visualRect(index), Thumb::Up).contains(pEvent->pos())
                ? Thumb::Up
                : Thumb::Down;
        const auto current = static_cast<Thumb>(
                index.data(RecommendationModel::ThumbRole).toInt());
        // A second click takes it back.
        const Thumb thumb = clicked == current ? Thumb::None : clicked;
        if (thumb == Thumb::Down) {
            // The row goes to the end of the list. The selection stays here,
            // on the next one, instead of taking the view along.
            moveSelection(1);
        }
        emit thumbClicked(index.row(), thumb);
    }
}

void WRecommendationTableView::mouseDoubleClickEvent(QMouseEvent* pEvent) {
    const QModelIndex index = indexAt(pEvent->pos());
    if (index.column() == RecommendationModel::ColumnThumb) {
        // Two quick clicks, not a load.
        mousePressEvent(pEvent);
        return;
    }
    if (pEvent->button() == Qt::LeftButton && m_pModel->candidate(index.row())) {
        emit candidateActivated(index.row());
    }
}

void WRecommendationTableView::mouseMoveEvent(QMouseEvent* pEvent) {
    if (pEvent->buttons() != Qt::LeftButton) {
        QTableView::mouseMoveEvent(pEvent);
        return;
    }
    const auto* pCandidate = m_pModel->candidate(selectedRow());
    if (pCandidate && DragAndDropHelper::mouseMoveInitiatesDrag(pEvent)) {
        emit candidateDragged(selectedRow());
        DragAndDropHelper::dragTrackLocations(
                {pCandidate->track.location}, this, QStringLiteral("library"));
        emit candidateDragged(-1);
    }
}

void WRecommendationTableView::paintEvent(QPaintEvent* pEvent) {
    QTableView::paintEvent(pEvent);
    if (m_pModel->rowCount() == 0 && !m_message.isEmpty()) {
        QPainter painter(viewport());
        painter.setPen(QColor(0x90, 0x90, 0x90));
        painter.drawText(viewport()->rect().adjusted(12, 12, -12, -12),
                Qt::AlignCenter | Qt::TextWordWrap,
                m_message);
    }
}

void WRecommendationTableView::slotAboutToBeReset() {
    m_selectedKey = m_pModel->key(selectedRow());
    m_scrollPosition = verticalScrollBar()->value();
}

void WRecommendationTableView::slotReset() {
    clearSpans();
    for (int row = 0; row < m_pModel->rowCount(); ++row) {
        if (m_pModel->isTextRow(row)) {
            setSpan(row, 0, 1, m_pModel->columnCount());
        }
    }
    const int row = m_selectedKey ? m_pModel->findRow(*m_selectedKey) : -1;
    if (row >= 0) {
        // The new rows have to be laid out before there is a range to scroll.
        updateGeometries();
        verticalScrollBar()->setValue(m_scrollPosition);
        selectRow(row);
        scrollTo(m_pModel->index(row, RecommendationModel::ColumnTitle));
    } else {
        scrollToTop();
        if (hasFocus()) {
            moveSelection(1);
        }
    }
}
