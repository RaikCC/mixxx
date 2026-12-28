#pragma once

#include <QAbstractItemDelegate>
#include <QString>
#include <QTableView>
#include <optional>

#include "library/recommendations/recommendationmodel.h"

namespace mixxx {
namespace recommendations {
class PhrasePreview;
} // namespace recommendations
} // namespace mixxx

/// The list of WRecommendationPanel. Looks and moves like the track table of
/// the library, with headings the selection skips.
class WRecommendationTableView : public QTableView {
    Q_OBJECT
  public:
    WRecommendationTableView(QWidget* pParent,
            mixxx::recommendations::RecommendationModel* pModel,
            mixxx::recommendations::PhrasePreview* pPreview);

    /// Shown in place of the rows when there are none.
    void setMessage(const QString& message);
    /// Gives one column the width the others leave.
    void fitStretchedColumn();
    /// Stores what has been typed so far.
    void finishEditing();

    /// The row of the selected candidate, or -1.
    int selectedRow() const;
    /// Moves the selection by some rows, wrapping around.
    void moveSelection(int delta);

  signals:
    void candidateActivated(int row);
    void thumbClicked(int row, mixxx::recommendations::Thumb thumb);
    /// The play or stop button of a block of the track.
    void blockClicked(int row, int block);
    /// The row is being dragged; -1: no longer.
    void candidateDragged(int row);

  protected:
    void resizeEvent(QResizeEvent* pEvent) override;
    void paintEvent(QPaintEvent* pEvent) override;
    void focusInEvent(QFocusEvent* pEvent) override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    QModelIndex moveCursor(CursorAction cursorAction,
            Qt::KeyboardModifiers modifiers) override;
    using QTableView::edit;
    bool edit(const QModelIndex& index, EditTrigger trigger, QEvent* pEvent) override;
    void closeEditor(QWidget* pEditor, QAbstractItemDelegate::EndEditHint hint) override;

  private slots:
    void slotAboutToBeReset();
    void slotReset();

  private:
    /// The block of the track at this place in the row, or -1.
    int blockAt(const QModelIndex& index, const QPoint& pos) const;
    /// The candidate row `delta` candidates from `row`, wrapping around.
    int steppedRow(int row, int delta) const;

    mixxx::recommendations::RecommendationModel* const m_pModel;
    QString m_message;
    std::optional<mixxx::recommendations::RecommendationModel::CandidateKey> m_selectedKey;
    int m_scrollPosition{0};
};
