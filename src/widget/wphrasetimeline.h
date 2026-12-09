#pragma once

#include <QColor>
#include <QTimer>

#include "preferences/usersettings.h"
#include "track/phrase.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "widget/wwidget.h"

class QDomNode;
class SkinContext;

/// A narrow strip that shows the phrases of all decks at once (see
/// src/track/phrase.h): one row per deck that has a track, stacked, each with
/// the phrases of its track as blocks in the colour of their type.
///
/// The play marker is a fixed line in the middle, as on the scrolling
/// waveforms; the blocks move past it. The scale is in real time: every
/// second of playing time is the same number of pixels wide (a setting), at
/// the current tempo of each deck. A block is as wide as its phrase takes to
/// play right now. How much of the tracks fits on the strip follows from that
/// width; it does not always show everything. Edges of blocks in different
/// rows that sit above each other are reached at the same moment, whatever
/// the tempos of the tracks.
///
/// Phrases that take part in a coincidence - the end of a phrase on one deck
/// falls on the start of a phrase on another, in time - get a pulsing, glowing
/// frame.
///
/// A click on a block makes its deck jump to the start of that phrase, like a
/// jump to a hotcue (`phrase_goto`, see PhraseControl).
///
/// The height can also be changed by dragging the top edge of the strip.
///
/// Height and width are settings (waveform/phrasesettings.h, edited on
/// the "Phrases" page of the preferences) and are applied while running.
class WPhraseTimeline : public WWidget {
    Q_OBJECT
  public:
    WPhraseTimeline(QWidget* pParent, UserSettingsPointer pConfig);
    ~WPhraseTimeline() override;

    /// Sees the mouse events of the whole application while the top edge is
    /// being dragged, see beginResize().
    bool eventFilter(QObject* pObject, QEvent* pEvent) override;

    void setup(const QDomNode& node, const SkinContext& context);

  protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseReleaseEvent(QMouseEvent* pEvent) override;
    void leaveEvent(QEvent* pEvent) override;

  private slots:
    void slotRefresh();

  private:
    /// Where things are for a given state of the decks. Computed the same way
    /// for painting and for finding what is under the mouse.
    struct Layout {
        bool valid{false};
        qreal plotLeft{0.0};
        qreal plotRight{0.0};
        /// x of the play marker
        qreal nowX{0.0};
        qreal secondWidth{0.0};
        qreal rowHeight{0.0};
        qreal top{0.0};
        int rowCount{0};

        qreal xOfSecond(double secondsFromNow) const {
            return nowX + secondsFromNow * secondWidth;
        }
        qreal yOfRow(int row) const;
    };
    Layout computeLayout(const PhraseAlignmentSnapshot::Snapshot& snapshot) const;

    /// The phrase under `pos` and the deck it belongs to, or null.
    PhrasePointer phraseAt(const QPointF& pos, QString* pGroup) const;

    /// Takes the height from the settings.
    void applyHeight();

    /// Whether `pos` is on the top edge, which resizes the strip when dragged.
    bool isOnResizeEdge(const QPointF& pos) const;
    void beginResize(int globalY);
    void resizeTo(int globalY);
    void endResize();

    UserSettingsPointer m_pConfig;
    QTimer m_refreshTimer;
    // Dragging the top edge: the height and the pointer position (global y)
    // at the press.
    bool m_bResizing{false};
    int m_resizeStartHeight{0};
    int m_resizeStartGlobalY{0};
    QColor m_backgroundColor;
    QColor m_nowColor;
    QColor m_textColor;
};
