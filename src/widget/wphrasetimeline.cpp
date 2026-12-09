#include "widget/wphrasetimeline.h"

#include <QApplication>
#include <QDomNode>
#include <QMouseEvent>
#include <QPainter>
#include <algorithm>
#include <cmath>

#include "control/controlobject.h"
#include "moc_wphrasetimeline.cpp"
#include "skin/legacy/skincontext.h"
#include "track/phrase.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "waveform/phrasesettings.h"
#include "waveform/phrasestyle.h"
#include "widget/wskincolor.h"

namespace {

/// 25 frames per second: enough for blocks that move a few pixels a second,
/// and it makes the highlight pulse smoothly.
constexpr int kRefreshIntervalMs = 40;

/// Room on the left for the number of the deck.
constexpr qreal kDeckLabelWidth = 14.0;
/// Space between the rows, also the room the glow of a highlight may take.
constexpr qreal kRowGap = 4.0;

constexpr qreal kUpcomingAlpha = 0.70;
/// Phrases the deck has already played are dimmed.
constexpr qreal kPlayedAlpha = 0.25;

/// Height of the zone at the top edge that resizes the strip when dragged.
/// It lies in the gap above the first row, so it takes nothing from the rows.
constexpr qreal kResizeEdgeHeight = 4.0;

} // namespace

WPhraseTimeline::WPhraseTimeline(QWidget* pParent, UserSettingsPointer pConfig)
        : WWidget(pParent),
          m_pConfig(pConfig),
          m_backgroundColor(0x10, 0x10, 0x10),
          m_nowColor(0xff, 0xff, 0xff),
          m_textColor(0xc0, 0xc0, 0xc0) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    // For the resize cursor on the top edge.
    setMouseTracking(true);
    connect(&m_refreshTimer, &QTimer::timeout, this, &WPhraseTimeline::slotRefresh);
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
    // The height comes from the settings, not from the skin.
    applyHeight();
}

void WPhraseTimeline::applyHeight() {
    const int wanted = PhraseSettings::timelineHeight(m_pConfig);
    if (minimumHeight() != wanted || maximumHeight() != wanted) {
        setFixedHeight(wanted);
    }
}

void WPhraseTimeline::slotRefresh() {
    // A changed setting is picked up here, outside of painting.
    applyHeight();
    update();
}

void WPhraseTimeline::showEvent(QShowEvent* pEvent) {
    WWidget::showEvent(pEvent);
    applyHeight();
    m_refreshTimer.start(kRefreshIntervalMs);
}

void WPhraseTimeline::hideEvent(QHideEvent* pEvent) {
    m_refreshTimer.stop();
    WWidget::hideEvent(pEvent);
}

qreal WPhraseTimeline::Layout::yOfRow(int row) const {
    return top + row * (rowHeight + kRowGap);
}

WPhraseTimeline::Layout WPhraseTimeline::computeLayout(
        const PhraseAlignmentSnapshot::Snapshot& snapshot) const {
    Layout layout;
    if (snapshot.decks.isEmpty()) {
        return layout;
    }
    layout.plotLeft = kDeckLabelWidth;
    layout.plotRight = width() - 2.0;
    if (layout.plotRight - layout.plotLeft <= 0.0) {
        return layout;
    }
    // The play marker sits in the middle, as on the scrolling waveforms.
    layout.nowX = std::round((layout.plotLeft + layout.plotRight) / 2.0);
    layout.secondWidth = PhraseSettings::timelineSecondWidth(m_pConfig);
    layout.rowCount = static_cast<int>(snapshot.decks.size());
    layout.rowHeight = (height() - (layout.rowCount + 1) * kRowGap) / layout.rowCount;
    if (layout.rowHeight < 2.0) {
        return layout;
    }
    layout.top = kRowGap;
    layout.valid = true;
    return layout;
}

PhrasePointer WPhraseTimeline::phraseAt(const QPointF& pos, QString* pGroup) const {
    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    const Layout layout = computeLayout(snapshot);
    if (!layout.valid || pos.x() < layout.plotLeft || pos.x() > layout.plotRight) {
        return {};
    }
    for (int row = 0; row < layout.rowCount; ++row) {
        // The gap above and below a row belongs to it half each, so the rows
        // are easy to hit although they are thin.
        const qreal y = layout.yOfRow(row);
        if (pos.y() < y - kRowGap / 2.0 || pos.y() >= y + layout.rowHeight + kRowGap / 2.0) {
            continue;
        }
        const auto& deckState = snapshot.decks.at(row);
        for (const auto& pPhrase : deckState.deck.phrases) {
            const qreal left = layout.xOfSecond(
                    deckState.deck.secondsUntil(pPhrase->getStartPosition()));
            const qreal right = layout.xOfSecond(
                    deckState.deck.secondsUntil(pPhrase->getEndPosition()));
            if (pos.x() >= left && pos.x() < std::max(right, left + 1.0)) {
                if (pGroup) {
                    *pGroup = deckState.group;
                }
                return pPhrase;
            }
        }
    }
    return {};
}

bool WPhraseTimeline::isOnResizeEdge(const QPointF& pos) const {
    return pos.y() < kResizeEdgeHeight;
}

WPhraseTimeline::~WPhraseTimeline() {
    endResize();
}

void WPhraseTimeline::beginResize(int globalY) {
    m_bResizing = true;
    m_resizeStartHeight = height();
    m_resizeStartGlobalY = globalY;
    // While the edge is dragged upwards the pointer moves onto the waveforms.
    // Those are drawn into windows of their own (OpenGLWindow), which take the
    // mouse events that arrive over them and pass them to the waveform, not to
    // this widget. Without further ado the strip would stop following the
    // pointer there and, worse, never see the button being released - it then
    // kept resizing on every later move of the mouse. So for the time of the
    // drag the events of the whole application are watched instead.
    qApp->installEventFilter(this);
}

void WPhraseTimeline::resizeTo(int globalY) {
    // The strip grows upwards: the top edge follows the pointer. The global
    // position is used because the widget moves while it is resized.
    const int wanted = std::clamp(
            m_resizeStartHeight + (m_resizeStartGlobalY - globalY),
            PhraseSettings::kMinTimelineHeight,
            PhraseSettings::kMaxTimelineHeight);
    if (wanted != PhraseSettings::timelineHeight(m_pConfig)) {
        // Stored at once: the height is taken from the setting, and so the
        // preferences page shows the dragged value as well.
        m_pConfig->setValue(PhraseSettings::kTimelineHeightKey, wanted);
        applyHeight();
    }
}

void WPhraseTimeline::endResize() {
    if (!m_bResizing) {
        return;
    }
    m_bResizing = false;
    qApp->removeEventFilter(this);
    unsetCursor();
}

bool WPhraseTimeline::eventFilter(QObject* pObject, QEvent* pEvent) {
    Q_UNUSED(pObject);
    if (!m_bResizing) {
        return false;
    }
    switch (pEvent->type()) {
    case QEvent::MouseMove: {
        const auto* pMouseEvent = static_cast<QMouseEvent*>(pEvent);
        if (!(pMouseEvent->buttons() & Qt::LeftButton)) {
            // The button is up although no release was seen: the drag is over.
            endResize();
            return false;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        resizeTo(pMouseEvent->globalPosition().toPoint().y());
#else
        resizeTo(pMouseEvent->globalPos().y());
#endif
        // Nothing else reacts to the pointer while the edge is dragged.
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const auto* pMouseEvent = static_cast<QMouseEvent*>(pEvent);
        if (pMouseEvent->button() == Qt::LeftButton) {
            endResize();
            return true;
        }
        return false;
    }
    case QEvent::WindowDeactivate:
    case QEvent::ApplicationDeactivate:
        endResize();
        return false;
    default:
        return false;
    }
}

void WPhraseTimeline::mousePressEvent(QMouseEvent* pEvent) {
    if (pEvent->button() != Qt::LeftButton) {
        WWidget::mousePressEvent(pEvent);
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF pos = pEvent->position();
    const int globalY = pEvent->globalPosition().toPoint().y();
#else
    const QPointF pos = pEvent->localPos();
    const int globalY = pEvent->globalPos().y();
#endif
    if (isOnResizeEdge(pos)) {
        // Dragging the top edge changes the height of the strip.
        beginResize(globalY);
        return;
    }
    QString group;
    const PhrasePointer pPhrase = phraseAt(pos, &group);
    if (!pPhrase) {
        return;
    }
    // The deck jumps to the start of the phrase like to a hotcue.
    ControlObject::set(ConfigKey(group, QStringLiteral("phrase_goto")),
            pPhrase->getStartPosition().toEngineSamplePos());
    update();
}

void WPhraseTimeline::mouseMoveEvent(QMouseEvent* pEvent) {
    if (m_bResizing) {
        // Handled by eventFilter().
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF pos = pEvent->position();
#else
    const QPointF pos = pEvent->localPos();
#endif
    // The up-down double arrow marks the edge that can be dragged.
    if (isOnResizeEdge(pos)) {
        setCursor(Qt::SizeVerCursor);
    } else {
        unsetCursor();
    }
    WWidget::mouseMoveEvent(pEvent);
}

void WPhraseTimeline::mouseReleaseEvent(QMouseEvent* pEvent) {
    if (m_bResizing && pEvent->button() == Qt::LeftButton) {
        endResize();
        return;
    }
    WWidget::mouseReleaseEvent(pEvent);
}

void WPhraseTimeline::leaveEvent(QEvent* pEvent) {
    if (!m_bResizing) {
        unsetCursor();
    }
    WWidget::leaveEvent(pEvent);
}

void WPhraseTimeline::paintEvent(QPaintEvent* pEvent) {
    Q_UNUSED(pEvent);
    QPainter painter(this);
    painter.fillRect(rect(), m_backgroundColor);

    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    const Layout layout = computeLayout(snapshot);
    if (!layout.valid) {
        return;
    }
    const qreal rowHeight = layout.rowHeight;

    QFont font = painter.font();
    font.setPixelSize(std::max(7, static_cast<int>(std::min<qreal>(rowHeight - 1.0, 12.0))));
    font.setBold(true);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const bool labelsFit = rowHeight >= 9.0;

    const float pulse = PhraseAlignmentSnapshot::pulse();

    painter.setRenderHint(QPainter::Antialiasing, false);
    for (int row = 0; row < layout.rowCount; ++row) {
        const auto& deckState = snapshot.decks.at(row);
        const qreal y = layout.yOfRow(row);

        // Everything of a row is clipped to the plot, so the blocks do not
        // run into the deck numbers on the left.
        painter.setClipRect(QRectF(layout.plotLeft,
                0.0,
                layout.plotRight - layout.plotLeft,
                height()));

        // The extent of the track as a thin line, so gaps between phrases and
        // tracks without phrases are still visible.
        const qreal trackLeft = layout.xOfSecond(
                deckState.deck.secondsUntil(mixxx::audio::kStartFramePos));
        const qreal trackRight = layout.xOfSecond(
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
            const qreal left = layout.xOfSecond(deckState.deck.secondsUntil(start));
            const qreal right = layout.xOfSecond(deckState.deck.secondsUntil(end));
            if (right < layout.plotLeft - 4.0 || left > layout.plotRight + 4.0) {
                continue; // not on the strip at this width
            }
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
                // The full name with the beat count if the block is wide
                // enough, else the abbreviation. The label sticks to the left
                // edge of the strip while its block reaches beyond it.
                const int beats = PhraseStyle::beatCount(deckState.pBeats, *pPhrase);
                const qreal textLeft = std::max(block.left(), layout.plotLeft) + 2.0;
                const qreal available = block.right() - textLeft - 2.0;
                QString text;
                for (const QString& candidate : {PhraseStyle::label(type, beats),
                             PhraseStyle::shortLabel(type, beats),
                             mixxx::phraseTypeShortName(type)}) {
                    if (metrics.horizontalAdvance(candidate) <= available) {
                        text = candidate;
                        break;
                    }
                }
                if (!text.isEmpty()) {
                    painter.setPen(played ? m_textColor : QColor(Qt::white));
                    painter.drawText(QRectF(textLeft, y, available, rowHeight),
                            Qt::AlignLeft | Qt::AlignVCenter,
                            text);
                }
            }
        }

        // The number of the deck, in front of the plot.
        painter.setClipping(false);
        painter.setPen(m_textColor);
        painter.drawText(QRectF(0.0, y, kDeckLabelWidth - 2.0, rowHeight),
                Qt::AlignRight | Qt::AlignVCenter,
                QString::number(deckState.number));
    }

    // The play marker: fixed, across all rows.
    painter.setPen(QPen(m_nowColor, 1.0));
    painter.drawLine(QPointF(layout.nowX + 0.5, 0.0), QPointF(layout.nowX + 0.5, height()));
}
