#pragma once

#include <QString>
#include <QTableView>
#include <optional>

#include "library/recommendations/recommendationmodel.h"

/// The list of WRecommendationPanel. Looks and moves like the track table of
/// the library, with headings the selection skips.
class WRecommendationTableView : public QTableView {
    Q_OBJECT
  public:
    WRecommendationTableView(QWidget* pParent,
            mixxx::recommendations::RecommendationModel* pModel);

    /// Shown in place of the rows when there are none.
    void setMessage(const QString& message);

    /// The row of the selected candidate, or -1.
    int selectedRow() const;
    /// Moves the selection by some rows, wrapping around.
    void moveSelection(int delta);

  signals:
    void candidateActivated(int row);
    void thumbClicked(int row, mixxx::recommendations::Thumb thumb);
    /// The row is being dragged; -1: no longer.
    void candidateDragged(int row);

  protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void focusInEvent(QFocusEvent* pEvent) override;
    void keyPressEvent(QKeyEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    QModelIndex moveCursor(CursorAction cursorAction,
            Qt::KeyboardModifiers modifiers) override;

  private slots:
    void slotAboutToBeReset();
    void slotReset();

  private:
    /// The candidate row `delta` candidates from `row`, wrapping around.
    int steppedRow(int row, int delta) const;

    mixxx::recommendations::RecommendationModel* const m_pModel;
    QString m_message;
    std::optional<mixxx::recommendations::RecommendationModel::CandidateKey> m_selectedKey;
    int m_scrollPosition{0};
};
