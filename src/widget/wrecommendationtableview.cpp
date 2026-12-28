#include "widget/wrecommendationtableview.h"

#include <QHeaderView>
#include <QIcon>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollBar>
#include <QStyledItemDelegate>

#include "library/coverartcache.h"
#include "library/recommendations/phrasepreview.h"
#include "library/tabledelegates/sessionplayeddelegate.h"
#include "moc_wrecommendationtableview.cpp"
#include "track/trackid.h"
#include "util/dnd.h"
#include "waveform/phrasestyle.h"

using mixxx::recommendations::Candidate;
using mixxx::recommendations::PhrasePreview;
using mixxx::recommendations::RecommendationModel;
using mixxx::recommendations::Thumb;

namespace {

const QColor kThumbOffColor(0x58, 0x58, 0x58);
const QColor kThumbUpColor(0x6f, 0xd0, 0x8c);
const QColor kThumbDownColor(0xe0, 0x70, 0x60);
constexpr int kKeyBarWidth = 4;
constexpr int kKeyBarSpace = 8;

/// Room for a play button on every block.
constexpr int kMinBlockWidth = 11;
constexpr int kMinStretchedColumnWidth = 110;

/// The area of the blocks within their cell.
QRect blocksRect(const QRect& cell) {
    return cell.adjusted(3, 2, -3, -2);
}

/// The two halves of the thumb cell, up on the left and down on the right.
QRect thumbRect(const QRect& cell, Thumb thumb) {
    const int half = cell.width() / 2;
    return thumb == Thumb::Up
            ? QRect(cell.left(), cell.top(), half, cell.height())
            : QRect(cell.left() + half, cell.top(), cell.width() - half, cell.height());
}

class RecommendationDelegate : public QStyledItemDelegate {
  public:
    RecommendationDelegate(QTableView* pView, const PhrasePreview* pPreview)
            : QStyledItemDelegate(pView),
              m_pView(pView),
              m_pPreview(pPreview) {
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
        case RecommendationModel::ColumnSession: {
            // Without the icon, which the style would put at the left edge.
            QStyleOptionViewItem background = opt;
            initStyleOption(&background, index);
            background.icon = QIcon();
            background.features &= ~QStyleOptionViewItem::HasDecoration;
            m_pView->style()->drawControl(
                    QStyle::CE_ItemViewItem, &background, pPainter, m_pView);
            SessionPlayedDelegate::paintCheckMark(pPainter, option.rect, index);
            return;
        }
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
        case RecommendationModel::ColumnBlocks:
            QStyledItemDelegate::paint(pPainter, opt, index);
            paintBlocks(pPainter, blocksRect(option.rect), *pCandidate);
            return;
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

    /// Every block in the colour of its type with a play button, or a stop
    /// button while it plays. The recommended ones stand out.
    void paintBlocks(QPainter* pPainter,
            const QRect& rect,
            const Candidate& candidate) const {
        const auto& blocks = candidate.track.blocks;
        const QList<int> edges = mixxx::recommendations::layoutBlocks(
                blocks, rect.width(), kMinBlockWidth);
        if (edges.isEmpty()) {
            return;
        }
        const TrackId trackId(QVariant(candidate.track.trackId));
        pPainter->save();
        for (int i = 0; i < blocks.size(); ++i) {
            // One pixel between two blocks.
            const QRect area(rect.left() + edges[i],
                    rect.top(),
                    std::max(1, edges[i + 1] - edges[i] - 1),
                    rect.height());
            const bool isPlaying = m_pPreview->isActive(trackId, blocks[i].startFrame);
            const bool isBest =
                    blocks[i].startFrame == candidate.intro.startFrame();
            const bool isRecommended = isBest ||
                    candidate.alsoFitting.contains(blocks[i].startFrame);
            QColor color = PhraseStyle::color(blocks[i].type);
            color.setAlphaF(isPlaying || isRecommended ? 1.0f : 0.45f);
            pPainter->fillRect(area, color);
            if (isBest && !candidate.alsoFitting.isEmpty()) {
                // The one it loads at.
                pPainter->fillRect(area.left(),
                        area.bottom() - 1,
                        area.width(),
                        2,
                        QColor(0xff, 0xff, 0xff));
            }

            const double size = std::min(8, std::min(area.width(), area.height()) - 2);
            if (size < 3.0) {
                continue;
            }
            const QPointF center = QRectF(area).center();
            pPainter->setRenderHint(QPainter::Antialiasing, !isPlaying);
            pPainter->setPen(Qt::NoPen);
            pPainter->setBrush(isPlaying || isRecommended ? QColor(0xff, 0xff, 0xff)
                                                          : QColor(0xc8, 0xc8, 0xc8));
            if (isPlaying) {
                pPainter->drawRect(QRectF(
                        center.x() - size / 2, center.y() - size / 2, size, size));
                pPainter->setPen(QColor(0xff, 0xff, 0xff));
                pPainter->setBrush(Qt::NoBrush);
                pPainter->drawRect(area.adjusted(0, 0, -1, -1));
            } else {
                const double left = center.x() - size * 0.35;
                const double right = center.x() + size * 0.45;
                pPainter->drawPolygon(QPolygonF({QPointF(left, center.y() - size / 2),
                        QPointF(right, center.y()),
                        QPointF(left, center.y() + size / 2)}));
            }
        }
        pPainter->restore();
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
    const PhrasePreview* const m_pPreview;
    mutable QSet<mixxx::cache_key_t> m_requested;
    mutable QSet<mixxx::cache_key_t> m_failed;
    mutable QHash<QPair<int, QPair<QRgb, int>>, QPixmap> m_thumbs;
};

} // anonymous namespace

WRecommendationTableView::WRecommendationTableView(
        QWidget* pParent, RecommendationModel* pModel, PhrasePreview* pPreview)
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

    setItemDelegate(new RecommendationDelegate(this, pPreview));
    connect(pPreview, &PhrasePreview::changed, this, [this]() { viewport()->update(); });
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

void WRecommendationTableView::fitStretchedColumn() {
    const int stretched = m_pModel->stretchedColumn();
    int others = 0;
    for (int column = 0; column < RecommendationModel::NumColumns; ++column) {
        if (column != stretched) {
            others += columnWidth(column);
        }
    }
    setColumnWidth(stretched,
            std::max(kMinStretchedColumnWidth, viewport()->width() - others));
}

void WRecommendationTableView::finishEditing() {
    if (state() == QAbstractItemView::EditingState) {
        // The editor stores its text and closes when it loses the focus.
        setFocus();
    }
    m_pModel->setEditing(false);
}

bool WRecommendationTableView::edit(
        const QModelIndex& index, EditTrigger trigger, QEvent* pEvent) {
    const bool result = QTableView::edit(index, trigger, pEvent);
    if (state() == QAbstractItemView::EditingState) {
        m_pModel->setEditing(true);
    }
    return result;
}

void WRecommendationTableView::closeEditor(
        QWidget* pEditor, QAbstractItemDelegate::EndEditHint hint) {
    QTableView::closeEditor(pEditor, hint);
    // Later: Qt is not done with the cell yet, and the rows may change now.
    QMetaObject::invokeMethod(
            this,
            [this]() {
                if (state() != QAbstractItemView::EditingState) {
                    m_pModel->setEditing(false);
                }
            },
            Qt::QueuedConnection);
}

void WRecommendationTableView::resizeEvent(QResizeEvent* pEvent) {
    QTableView::resizeEvent(pEvent);
    fitStretchedColumn();
}

int WRecommendationTableView::blockAt(const QModelIndex& index, const QPoint& pos) const {
    const Candidate* pCandidate = m_pModel->candidate(index.row());
    if (!pCandidate || index.column() != RecommendationModel::ColumnBlocks) {
        return -1;
    }
    const QRect rect = blocksRect(visualRect(index));
    const QList<int> edges = mixxx::recommendations::layoutBlocks(
            pCandidate->track.blocks, rect.width(), kMinBlockWidth);
    const int x = pos.x() - rect.left();
    for (int i = 0; i + 1 < edges.size(); ++i) {
        if (x >= edges[i] && x < edges[i + 1]) {
            return i;
        }
    }
    return -1;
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
        // The editor of a cell passes the key on after it has stored its text.
        if (selectedRow() >= 0 && state() != QAbstractItemView::EditingState) {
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
    if (pEvent->button() == Qt::LeftButton) {
        const int block = blockAt(index, pEvent->pos());
        if (block >= 0) {
            emit blockClicked(index.row(), block);
            return;
        }
    }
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
    if (index.column() == RecommendationModel::ColumnThumb ||
            index.column() == RecommendationModel::ColumnBlocks) {
        // Two quick clicks, not a load.
        mousePressEvent(pEvent);
        return;
    }
    if (pEvent->button() == Qt::LeftButton &&
            m_pModel->flags(index).testFlag(Qt::ItemIsEditable)) {
        edit(index);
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
