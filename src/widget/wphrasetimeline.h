#pragma once

#include <QColor>
#include <QTimer>

#include "widget/wwidget.h"

class QDomNode;
class SkinContext;

/// A narrow strip that shows the phrases of all decks at once (see
/// src/track/phrase.h): one row per deck that has a track, stacked, each with
/// every phrase of its track as a block in the colour of its type.
///
/// The rows share one time axis, in real time. A vertical line marks "now";
/// where a block lies relative to that line is when the deck gets there at
/// its current tempo. Edges of blocks in different rows that sit above each
/// other are reached at the same moment, whatever the tempos of the tracks.
/// The strip always shows the whole of all tracks.
///
/// Phrases that take part in a coincidence - the end of a phrase on one deck
/// falls on the start of a phrase on another - get a pulsing, glowing frame.
class WPhraseTimeline : public WWidget {
    Q_OBJECT
  public:
    explicit WPhraseTimeline(QWidget* pParent = nullptr);

    void setup(const QDomNode& node, const SkinContext& context);

  protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;

  private:
    QTimer m_refreshTimer;
    QColor m_backgroundColor;
    QColor m_nowColor;
    QColor m_textColor;
};
