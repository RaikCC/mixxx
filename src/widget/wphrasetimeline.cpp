#include "widget/wphrasetimeline.h"

#include <QDomNode>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <limits>

#include "moc_wphrasetimeline.cpp"
#include "skin/legacy/skincontext.h"
#include "track/phrase.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "waveform/phrasestyle.h"
#include "widget/wskincolor.h"

namespace {

/// The decks move slowly at this scale; 25 frames per second are plenty and
/// still make the highlight pulse smoothly.
constexpr int kRefreshIntervalMs = 40;

/// Room on the left for the number of the deck.
constexpr qreal kDeckLabelWidth = 14.0;
/// Space between the rows, also the room the glow of a highlight may take.
constexpr qreal kRowGap = 4.0;
constexpr qreal kMaxRowHeight = 14.0;

constexpr qreal kUpcomingAlpha = 0.70;
/// Phrases the deck has already played are dimmed.
constexpr qreal kPlayedAlpha = 0.25;

} // namespace

WPhraseTimeline::WPhraseTimeline(QWidget* pParent)
        : WWidget(pParent),
          m_backgroundColor(0x10, 0x10, 0x10),
          m_nowColor(0xff, 0xff, 0xff),
          m_textColor(0xc0, 0xc0, 0xc0) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    connect(&m_refreshTimer, &QTimer::timeout, this, QOverload<>::of(&QWidget::update));
}

void WPhraseTimeline::setup(const QDomNode& node, const SkinContext& context) {
    const auto readColor = [&](const QString& name, QColor* pColor) {
        const QColor color(context.selectString(node, name));
        if (color.isValid()) {
            *pColor = WSkinColor::getCorrectColor(color);
        }
    };
    readColor(QStringLiteral("BgColor"), &m_backgroundColor);
    readColor(QStringLiteral("NowColor"), &m_nowColor);
    readColor(QStringLiteral("TextColor"), &m_textColor);
}

void WPhraseTimeline::showEvent(QShowEvent* pEvent) {
    WWidget::showEvent(pEvent);
    m_refreshTimer.start(kRefreshIntervalMs);
}

void WPhraseTimeline::hideEvent(QHideEvent* pEvent) {
    m_refreshTimer.stop();
    WWidget::hideEvent(pEvent);
}

void WPhraseTimeline::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QPainter painter(this);
    painter.fillRect(rect(), m_backgroundColor);

    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    if (snapshot.decks.isEmpty()) {
        return;
    }

    // The time span that holds the whole of every track, in seconds from now.
    double firstSecond = std::numeric_limits<double>::max();
    double lastSecond = std::numeric_limits<double>::lowest();
    for (const auto& deckState : snapshot.decks) {
        firstSecond = std::min(firstSecond,
                deckState.deck.secondsUntil(mixxx::audio::kStartFramePos));
        lastSecond = std::max(lastSecond,
                deckState.deck.secondsUntil(deckState.trackEnd));
    }
    // "Now" is always part of it, also for a deck in front of its track.
    firstSecond = std::min(firstSecond, 0.0);
    lastSecond = std::max(lastSecond, 0.0);
    if (lastSecond - firstSecond <= 0.0) {
        return;
    }

    const qreal plotLeft = kDeckLabelWidth;
    const qreal plotWidth = width() - plotLeft - 2.0;
    if (plotWidth <= 0.0) {
        return;
    }
    const auto xOfSecond = [&](double second) {
        return plotLeft + (second - firstSecond) / (lastSecond - firstSecond) * plotWidth;
    };

    const int rowCount = static_cast<int>(snapshot.decks.size());
    const qreal rowHeight = std::min(kMaxRowHeight,
            (height() - (rowCount + 1) * kRowGap) / rowCount);
    if (rowHeight < 2.0) {
        return;
    }
    // Centre the rows vertically if they do not fill the widget.
    const qreal top = (height() - rowCount * rowHeight - (rowCount - 1) * kRowGap) / 2.0;

    QFont font = painter.font();
    font.setPixelSize(std::max(7, static_cast<int>(std::min<qreal>(rowHeight - 1.0, 10.0))));
    font.setBold(true);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const bool labelsFit = rowHeight >= 9.0;

    const float pulse = PhraseAlignmentSnapshot::pulse();

    painter.setRenderHint(QPainter::Antialiasing, false);
    for (int row = 0; row < rowCount; ++row) {
        const auto& deckState = snapshot.decks.at(row);
        const qreal y = top + row * (rowHeight + kRowGap);

        // The number of the deck.
        painter.setPen(m_textColor);
        painter.drawText(QRectF(0.0, y, kDeckLabelWidth - 2.0, rowHeight),
                Qt::AlignRight | Qt::AlignVCenter,
                QString::number(deckState.number));

        // The extent of the track as a thin line, so gaps between phrases and
        // tracks without phrases are still visible.
        const qreal trackLeft = xOfSecond(
                deckState.deck.secondsUntil(mixxx::audio::kStartFramePos));
        const qreal trackRight = xOfSecond(
                deckState.deck.secondsUntil(deckState.trackEnd));
        QColor trackColor = m_textColor;
        trackColor.setAlphaF(0.35);
        painter.fillRect(QRectF(trackLeft,
                                 y + rowHeight / 2.0 - 0.5,
                                 std::max<qreal>(trackRight - trackLeft, 1.0),
                                 1.0),
                trackColor);

        for (const auto& pPhrase : deckState.deck.phrases) {
            const mixxx::audio::FramePos start = pPhrase->getStartPosition();
            const mixxx::audio::FramePos end = pPhrase->getEndPosition();
            const qreal left = xOfSecond(deckState.deck.secondsUntil(start));
            const qreal right = xOfSecond(deckState.deck.secondsUntil(end));
            const QRectF block(left, y, std::max<qreal>(right - left, 1.0), rowHeight);
            const mixxx::PhraseType type = pPhrase->getType();
            const QColor color = PhraseStyle::color(type);
            const bool played = end <= deckState.deck.position;
            const bool coinciding = snapshot.isCoinciding(pPhrase.get());

            QColor fill = color;
            fill.setAlphaF(played ? kPlayedAlpha : kUpcomingAlpha);
            painter.fillRect(block, fill);

            if (coinciding) {
                // A glow: a few frames around the block that fade outwards,
                // their strength swinging with the pulse.
                const QColor glowColor = color.lighter(150);
                for (int ring = 3; ring >= 1; --ring) {
                    QColor ringColor = glowColor;
                    ringColor.setAlphaF((0.15 + 0.45 * pulse) / ring);
                    painter.setPen(QPen(ringColor, 1.0));
                    painter.setBrush(Qt::NoBrush);
                    painter.drawRect(block.adjusted(
                            -ring + 0.5, -ring + 0.5, ring - 0.5, ring - 0.5));
                }
                QColor frameColor = color.lighter(100 + static_cast<int>(60 + 90 * pulse));
                painter.setPen(QPen(frameColor, 1.0));
                painter.drawRect(block.adjusted(0.5, 0.5, -0.5, -0.5));
            } else {
                QColor frameColor = color;
                frameColor.setAlphaF(played ? 0.5 : 1.0);
                painter.setPen(QPen(frameColor, 1.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(block.adjusted(0.5, 0.5, -0.5, -0.5));
            }

            if (labelsFit) {
                const QString text = mixxx::phraseTypeShortName(type);
                if (metrics.horizontalAdvance(text) + 4.0 <= block.width()) {
                    painter.setPen(played ? m_textColor : QColor(Qt::white));
                    painter.drawText(block.adjusted(2.0, 0.0, 0.0, 0.0),
                            Qt::AlignLeft | Qt::AlignVCenter,
                            text);
                }
            }
        }
    }

    // "Now", across all rows.
    const qreal nowX = std::round(xOfSecond(0.0)) + 0.5;
    painter.setPen(QPen(m_nowColor, 1.0));
    painter.drawLine(QPointF(nowX, 0.0), QPointF(nowX, height()));
}
