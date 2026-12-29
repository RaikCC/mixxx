#include "widget/wphrasetimeline.h"

#include <QApplication>
#include <QDateTime>
#include <QDomNode>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QPolygonF>
#include <QWheelEvent>
#include <algorithm>
#include <cmath>

#include "control/controlobject.h"
#include "library/recommendations/phrasematchmarks.h"
#include "mixer/referencehotcues.h"
#include "moc_wphrasetimeline.cpp"
#include "skin/legacy/skincontext.h"
#include "track/cue.h"
#include "track/phrase.h"
#include "track/track.h"
#include "util/color/color.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "waveform/phraseprogramsteps.h"
#include "waveform/phrasesettings.h"
#include "waveform/phrasestyle.h"
#include "waveform/waveformwidgetfactory.h"
#include "widget/phrasetimelinemarkers.h"
#include "widget/wskincolor.h"
#include "widget/wwaveformviewer.h"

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

/// The frame of the phrase the user wants recommendations for.
constexpr QRgb kChosenColor = 0xffff3dbb;

/// Height of the zone at the top edge that resizes the strip when dragged.
/// It lies in the gap above the first row, so it takes nothing from the rows.
constexpr qreal kResizeEdgeHeight = 4.0;

/// How far the pointer has to move sideways with the button down before a
/// press counts as dragging the row instead of clicking a block.
constexpr int kDragThresholdPx = 4;

/// The bar along the bottom that moves the play marker sideways, and the
/// grip on it below the marker.
constexpr qreal kPanBarHeight = 7.0;
constexpr qreal kPanGripHalfWidth = 12.0;
/// The play marker keeps this far from the ends of the plot, so there is
/// always something on either side of it.
constexpr qreal kMinNowMargin = 24.0;

/// One notch of the wheel zooms by this factor.
constexpr double kZoomStepFactor = 1.15;
/// The wheel zooms no further than to show this much of the tracks across
/// the strip, and no less: more than a quarter of an hour shows the whole of
/// every track on both sides of the marker, less than a minute only a few
/// phrases. The setting on the preferences page may go beyond either.
constexpr double kMinVisibleSeconds = 60.0;
constexpr double kMaxVisibleSeconds = 960.0;

/// After the button is let go the deck is still steered until it has arrived
/// where the pointer let go: the control that moves it follows the pointer
/// with a delay, the longer the audio buffer the more. Handing the deck back
/// at once would leave it short of that place, or - while it is still fast -
/// throw it like a record and carry it far past. The deck counts as arrived
/// once it moves less than this many seconds of its track per refresh, twice
/// in a row; after kMaxSettleTicks refreshes it is handed back in any case.
constexpr double kSettledSecondsPerTick = 0.01;
constexpr int kMaxSettleTicks = 75; // 3 s

/// The engine takes the scratch position it finds when it first sees the
/// drag as the place the drag started at. That is up to one audio buffer
/// after the drag was switched on; whatever the pointer has moved until then
/// must not have been passed on yet, or that stretch is lost and the deck
/// stops short. So the first movement is held back for this many audio
/// buffers, within the limits below.
constexpr double kLatchBuffers = 2.5;
constexpr qint64 kMinLatchMs = 30;
constexpr qint64 kMaxLatchMs = 250;

/// How long the pennant of a half-made step is on and off.
constexpr qint64 kBlinkHalfPeriodMs = 200;

const QString kScratchPositionEnable = QStringLiteral("scratch_position_enable");
const QString kScratchPosition = QStringLiteral("scratch_position");

qreal pennantHeight(qreal rowHeight) {
    return std::max<qreal>(5.0, rowHeight - 2.0);
}

/// The font of the names, at most as high as the row.
QFont labelFont(QFont font, qreal rowHeight) {
    font.setPixelSize(std::max(7, static_cast<int>(std::min<qreal>(rowHeight - 1.0, 12.0))));
    font.setBold(true);
    return font;
}

QFont pennantFont(QFont font, qreal rowHeight) {
    font.setPixelSize(
            std::clamp(static_cast<int>(pennantHeight(rowHeight) - 1.0), 6, 11));
    font.setBold(true);
    return font;
}

/// The outline of a pennant: a flag with a point on the right.
QPolygonF pennantShape(qreal left, qreal top, qreal width, qreal height) {
    const qreal tip = height * 0.4;
    QPolygonF shape;
    shape << QPointF(left, top)
          << QPointF(left + width - tip, top)
          << QPointF(left + width, top + height / 2.0)
          << QPointF(left + width - tip, top + height)
          << QPointF(left, top + height);
    return shape;
}

qreal pennantWidth(const QFontMetricsF& metrics, const QString& text, qreal height) {
    return metrics.horizontalAdvance(text) + 5.0 + height * 0.4;
}

void drawPennant(QPainter* pPainter,
        qreal left,
        qreal top,
        qreal width,
        qreal height,
        const QString& text,
        const QColor& fill,
        const QColor& ink) {
    pPainter->save();
    pPainter->setRenderHint(QPainter::Antialiasing, true);
    // A thin line in the colour of the number, so the pennant stands out on
    // a block of any colour.
    QColor outline = ink;
    outline.setAlphaF(0.7);
    pPainter->setPen(QPen(outline, 1.0));
    pPainter->setBrush(fill);
    pPainter->drawPolygon(pennantShape(left, top, width, height));
    pPainter->setPen(ink);
    pPainter->drawText(QRectF(left + 2.5, top, width - 2.5 - height * 0.4, height),
            Qt::AlignCenter,
            text);
    pPainter->restore();
}

/// Smaller than this there is no room for a number.
constexpr qreal kMinNumberedHotcueSize = 8.0;

/// A loop: a ring with an arrow in its colour, the number in it.
void drawLoopHotcue(QPainter* pPainter,
        const QRectF& rect,
        const QColor& color,
        const QString& text) {
    const QColor ground(0x14, 0x14, 0x14);
    const qreal size = rect.width();
    const qreal thickness = std::max<qreal>(1.4, size * 0.1);
    // The arrow sticks out at the top, so the ring sits a little lower.
    const qreal arrow = thickness * 1.9;
    const qreal radius = (size - arrow - thickness / 2.0) / 2.0;
    const QPointF center(rect.center().x(), rect.bottom() - radius - thickness / 2.0);
    const QRectF ring(center.x() - radius, center.y() - radius, 2.0 * radius, 2.0 * radius);

    pPainter->save();
    pPainter->setRenderHint(QPainter::Antialiasing, true);
    pPainter->setPen(Qt::NoPen);
    pPainter->setBrush(ground);
    const qreal outside = thickness / 2.0 + 0.5;
    pPainter->drawEllipse(ring.adjusted(-outside, -outside, outside, outside));
    // Clockwise once around, with a gap in front of the arrow head at the top.
    QPen pen(color, thickness);
    pen.setCapStyle(Qt::FlatCap);
    pPainter->setPen(pen);
    pPainter->setBrush(Qt::NoBrush);
    pPainter->drawArc(ring, 90 * 16, 295 * 16);
    pPainter->setPen(Qt::NoPen);
    pPainter->setBrush(color);
    const QPointF tip(center.x() + arrow, center.y() - radius);
    pPainter->drawPolygon(QPolygonF({tip,
            QPointF(center.x() - arrow * 0.3, tip.y() - arrow),
            QPointF(center.x() - arrow * 0.3, tip.y() + arrow)}));
    if (size >= kMinNumberedHotcueSize) {
        QFont font = pPainter->font();
        font.setPixelSize(std::max(7, static_cast<int>(size * 0.6)));
        font.setBold(true);
        pPainter->setFont(font);
        pPainter->setPen(Color::isDimColor(color) ? QColor(Qt::white) : color);
        pPainter->drawText(ring.adjusted(-size, -size, size, size), Qt::AlignCenter, text);
    }
    pPainter->restore();
}

void drawHotcue(QPainter* pPainter, const QRectF& rect, const QColor& color, const QString& text) {
    pPainter->save();
    pPainter->fillRect(rect, color);
    // A thin dark edge sets it off against a phrase or a neighbour of the same
    // colour.
    pPainter->setPen(QPen(QColor(0, 0, 0, 150), 1.0));
    pPainter->setBrush(Qt::NoBrush);
    pPainter->drawRect(rect.adjusted(0.5, 0.5, -0.5, -0.5));
    if (rect.width() >= kMinNumberedHotcueSize) {
        QFont font = pPainter->font();
        font.setPixelSize(std::max(7, static_cast<int>(rect.width() * 0.8)));
        font.setBold(true);
        pPainter->setFont(font);
        pPainter->setPen(Color::isDimColor(color) ? QColor(Qt::white) : QColor(Qt::black));
        pPainter->drawText(rect, Qt::AlignCenter, text);
    }
    pPainter->restore();
}

} // namespace

WPhraseTimeline::WPhraseTimeline(QWidget* pParent, UserSettingsPointer pConfig)
        : WWidget(pParent),
          m_pConfig(pConfig),
          m_backgroundColor(0x10, 0x10, 0x10),
          m_nowColor(0xff, 0xff, 0xff),
          m_textColor(0xc0, 0xc0, 0xc0) {
    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
    // For the resize cursor on the top edge and the glow under the pointer.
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
    // The widget takes no keyboard focus, so it asks for the state of the
    // keys.
    const Qt::KeyboardModifiers modifiers = QGuiApplication::queryKeyboardModifiers();
    m_bShiftHeld = modifiers.testFlag(Qt::ShiftModifier);
    m_bCtrlHeld = modifiers.testFlag(Qt::ControlModifier);
    if (!m_bShiftHeld && m_pPendingTrigger) {
        // Shift was let go before the target was picked: no step.
        dropPendingTrigger();
    }
    if (!m_bCtrlHeld && (m_pAlignEnd || m_pAlignHotcue)) {
        // Likewise Ctrl before the second phrase or hotcue was picked:
        // nothing moves.
        dropPendingAlign();
    }
    settleScrub();
    update();
}

void WPhraseTimeline::showEvent(QShowEvent* pEvent) {
    WWidget::showEvent(pEvent);
    applyHeight();
    m_refreshTimer.start(kRefreshIntervalMs);
}

void WPhraseTimeline::hideEvent(QHideEvent* pEvent) {
    m_refreshTimer.stop();
    endScrub();
    releaseScrub();
    endPan();
    m_bPressed = false;
    m_bHovered = false;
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
    if (layout.plotRight - layout.plotLeft <= 2.0 * kMinNowMargin) {
        return layout;
    }
    // The play marker sits below that of the waveforms, unless it has been
    // moved aside.
    layout.referenceX = referenceNowX(layout.plotLeft, layout.plotRight);
    layout.nowX = std::round(std::clamp(layout.referenceX + m_nowOffset,
            layout.plotLeft + kMinNowMargin,
            layout.plotRight - kMinNowMargin));
    layout.secondWidth = PhraseSettings::timelineSecondWidth(m_pConfig);
    layout.rowCount = static_cast<int>(snapshot.decks.size());
    layout.barTop = height() - kPanBarHeight;
    layout.rowHeight = (layout.barTop - (layout.rowCount + 1) * kRowGap) / layout.rowCount;
    if (layout.rowHeight < 2.0) {
        return layout;
    }
    layout.top = kRowGap;
    layout.valid = true;
    return layout;
}

WPhraseTimeline::Hit WPhraseTimeline::hitTest(const QPointF& pos) const {
    Hit hit;
    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    const Layout layout = computeLayout(snapshot);
    if (!layout.valid || pos.x() < layout.plotLeft || pos.x() > layout.plotRight) {
        return hit;
    }
    for (int row = 0; row < layout.rowCount; ++row) {
        // The gap above and below a row belongs to it half each, so the rows
        // are easy to hit although they are thin.
        const qreal y = layout.yOfRow(row);
        if (pos.y() < y - kRowGap / 2.0 || pos.y() >= y + layout.rowHeight + kRowGap / 2.0) {
            continue;
        }
        const auto& deckState = snapshot.decks.at(row);
        hit.group = deckState.group;
        hit.pTrack = deckState.pTrack;
        hit.framesPerPixel = deckState.deck.framesPerSecond / layout.secondWidth;
        for (const auto& pPhrase : deckState.deck.phrases) {
            const qreal left = layout.xOfSecond(
                    deckState.deck.secondsUntil(pPhrase->getStartPosition()));
            const qreal right = layout.xOfSecond(
                    deckState.deck.secondsUntil(pPhrase->getEndPosition()));
            if (pos.x() >= left && pos.x() < std::max(right, left + 1.0)) {
                hit.pPhrase = pPhrase;
                break;
            }
        }
        // The gap above belongs to the row, so also to what is at its top.
        const QPointF inRow(pos.x(), std::clamp(pos.y(), y, y + layout.rowHeight - 0.5));
        const QList<HotcueBox> hotcues = hotcueBoxes(deckState, layout, y);
        for (const HotcueBox& hotcue : hotcues) {
            if (hotcue.rect.contains(inRow)) {
                hit.pHotcue = hotcue.pCue;
            }
        }
        if (hit.pHotcue) {
            // What is on top is what one means: a pennant is part of its phrase.
            for (const auto& pPhrase : deckState.deck.phrases) {
                const qreal left = layout.xOfSecond(
                        deckState.deck.secondsUntil(pPhrase->getStartPosition()));
                const qreal right = layout.xOfSecond(
                        deckState.deck.secondsUntil(pPhrase->getEndPosition()));
                const QRectF block(
                        left, y, std::max<qreal>(right - left, 1.0), layout.rowHeight);
                const Pennants pennants = pennantsOf(pPhrase, block, true);
                for (const Pennant& pennant : pennants.list) {
                    if (pennant.rect.contains(inRow)) {
                        hit.pHotcue.reset();
                    }
                }
            }
        }
        return hit;
    }
    return hit;
}

QList<WPhraseTimeline::HotcueBox> WPhraseTimeline::hotcueBoxes(
        const PhraseAlignmentSnapshot::DeckState& deckState,
        const Layout& layout,
        qreal y) const {
    QList<HotcueBox> boxes;
    if (!PhraseSettings::timelineHotcues(m_pConfig) || !deckState.pTrack) {
        return boxes;
    }
    const int size = PhraseTimelineMarkers::size(
            layout.rowHeight, PhraseSettings::timelineHotcueMinSize(m_pConfig));
    if (size <= 0) {
        return boxes;
    }
    const QList<CuePointer> cues = deckState.pTrack->getCuePoints(
            ReferenceHotcues::currentBank(deckState.group));
    for (const CuePointer& pCue : cues) {
        if (pCue->getHotCue() != Cue::kNoHotCue && pCue->getPosition().isValid()) {
            boxes.append(HotcueBox{pCue, QRectF()});
        }
    }
    std::sort(boxes.begin(), boxes.end(), [](const HotcueBox& a, const HotcueBox& b) {
        const mixxx::audio::FramePos positionA = a.pCue->getPosition();
        const mixxx::audio::FramePos positionB = b.pCue->getPosition();
        return positionA != positionB ? positionA < positionB
                                      : a.pCue->getHotCue() < b.pCue->getHotCue();
    });
    // Relative to the start of the track, which does not change while it plays.
    // So neither does the way they are stacked.
    QList<qreal> lefts;
    lefts.reserve(boxes.size());
    for (const HotcueBox& box : std::as_const(boxes)) {
        lefts.append(box.pCue->getPosition().value() / deckState.deck.framesPerSecond *
                layout.secondWidth);
    }
    const QList<PhraseTimelineMarkers::Slot> places = PhraseTimelineMarkers::place(
            lefts, size, PhraseTimelineMarkers::levels(layout.rowHeight, size));
    const qreal trackLeft =
            layout.xOfSecond(deckState.deck.secondsUntil(mixxx::audio::kStartFramePos));
    for (int i = 0; i < boxes.size(); ++i) {
        // On whole pixels, for the sake of the number.
        boxes[i].rect = QRectF(std::round(trackLeft + places[i].left),
                std::round(y) + places[i].level * size,
                size,
                size);
    }
    return boxes;
}

WPhraseTimeline::Pennants WPhraseTimeline::pennantsOf(
        const PhrasePointer& pPhrase, const QRectF& block, bool withPending) const {
    // Those of the steps that jump to this phrase sit at its left end, those
    // of the steps its end triggers at its right end; several of a kind side
    // by side.
    Pennants result;
    result.left = block.left() + 1.0;
    result.right = block.right() - 1.0;
    PhraseProgramSteps& program = PhraseProgramSteps::instance();
    const int numSteps = static_cast<int>(program.steps().size());
    if (numSteps == 0 && !m_pPendingTrigger) {
        return result;
    }
    const qreal height = pennantHeight(block.height());
    const qreal top = block.top() + (block.height() - height) / 2.0;
    const QFontMetricsF metrics(pennantFont(font(), block.height()));
    for (const int number : program.targetNumbers(pPhrase.get())) {
        const QString text = QString::number(number);
        const qreal width = pennantWidth(metrics, text, height);
        result.list.append(Pennant{QRectF(result.left, top, width, height), text, false});
        result.left += width + 1.0;
    }
    QList<int> triggerNumbers = program.triggerNumbers(pPhrase.get());
    if (withPending && pPhrase == m_pPendingTrigger) {
        // Half-made: the number it will get.
        triggerNumbers.append(numSteps + 1);
    }
    for (const int number : std::as_const(triggerNumbers)) {
        const QString text = QString::number(number);
        const qreal width = pennantWidth(metrics, text, height);
        result.right -= width;
        result.list.append(Pennant{QRectF(result.right, top, width, height), text, true});
        result.right -= 1.0;
    }
    return result;
}

qreal WPhraseTimeline::referenceNowX(qreal plotLeft, qreal plotRight) const {
    const qreal middle = std::round((plotLeft + plotRight) / 2.0);
    QWidget* pWindow = window();
    if (!pWindow || pWindow == this) {
        return middle;
    }
    const bool viewerGone = std::any_of(m_waveformViewers.cbegin(),
            m_waveformViewers.cend(),
            [](const QPointer<WWaveformViewer>& pViewer) { return pViewer.isNull(); });
    if (m_waveformViewers.isEmpty() || viewerGone) {
        m_waveformViewers.clear();
        const QList<WWaveformViewer*> viewers = pWindow->findChildren<WWaveformViewer*>();
        for (WWaveformViewer* pViewer : viewers) {
            m_waveformViewers.append(pViewer);
        }
    }
    // The waveforms of all decks are stacked with the same width; the
    // topmost one that is shown is taken.
    const WWaveformViewer* pTopmost = nullptr;
    QPoint topmostPos;
    for (const auto& pViewer : std::as_const(m_waveformViewers)) {
        // Only waveforms that scroll sideways have a marker to line up with.
        if (!pViewer || !pViewer->isVisible() || pViewer->width() <= pViewer->height()) {
            continue;
        }
        const QPoint pos = pViewer->mapTo(pWindow, QPoint(0, 0));
        if (!pTopmost || pos.y() < topmostPos.y()) {
            pTopmost = pViewer;
            topmostPos = pos;
        }
    }
    if (!pTopmost) {
        return middle;
    }
    // Drawn the way WaveformWidgetRenderer::drawPlayPosmarker() does.
    const double markerPosition = WaveformWidgetFactory::instance()->getPlayMarkerPosition();
    const qreal x = topmostPos.x() +
            std::round(pTopmost->width() * markerPosition) -
            mapTo(pWindow, QPoint(0, 0)).x();
    if (x < plotLeft + kMinNowMargin || x > plotRight - kMinNowMargin) {
        return middle;
    }
    return x;
}

bool WPhraseTimeline::isOnResizeEdge(const QPointF& pos) const {
    return pos.y() < kResizeEdgeHeight;
}

bool WPhraseTimeline::isOnPanBar(const QPointF& pos) const {
    return pos.y() >= height() - kPanBarHeight && pos.x() >= kDeckLabelWidth;
}

void WPhraseTimeline::zoomBy(double notches) {
    const double current = PhraseSettings::timelineSecondWidth(m_pConfig);
    const double plotWidth = width() - 2.0 - kDeckLabelWidth;
    if (plotWidth <= 0.0 || notches == 0.0) {
        return;
    }
    const double widest = std::min(
            PhraseSettings::kMaxTimelineSecondWidth, plotWidth / kMinVisibleSeconds);
    const double narrowest = std::max(
            PhraseSettings::kMinTimelineSecondWidth, plotWidth / kMaxVisibleSeconds);
    double wanted = current * std::pow(kZoomStepFactor, notches);
    // A width set beyond the limits on the preferences page is not pushed
    // back by the wheel, only kept from going further out.
    if (notches > 0.0) {
        wanted = std::min(wanted, std::max(widest, current));
    } else {
        wanted = std::max(wanted, std::min(narrowest, current));
    }
    wanted = std::round(wanted * 100.0) / 100.0;
    if (wanted == current) {
        return;
    }
    // Stored at once, like a dragged height: the width is taken from the
    // setting, and the preferences page shows the zoomed value as well.
    m_pConfig->setValue(PhraseSettings::kTimelineSecondWidthKey, wanted);
    update();
}

void WPhraseTimeline::beginPan(int globalX, Qt::MouseButton button) {
    m_bPressed = false;
    m_bPanning = true;
    m_panButton = button;
    m_panStartGlobalX = globalX;
    m_panStartOffset = m_nowOffset;
    setCursor(Qt::SizeHorCursor);
    // As for resizing: the pointer may leave the strip for the waveforms,
    // whose windows keep the mouse events that arrive over them.
    qApp->installEventFilter(this);
}

void WPhraseTimeline::panTo(int globalX) {
    m_nowOffset = m_panStartOffset + (globalX - m_panStartGlobalX);
    // Not further than the marker can go: dragging back then moves it at
    // once, instead of first making up for the stretch beyond the end.
    const qreal plotLeft = kDeckLabelWidth;
    const qreal plotRight = width() - 2.0;
    if (plotRight - plotLeft > 2.0 * kMinNowMargin) {
        const qreal reference = referenceNowX(plotLeft, plotRight);
        m_nowOffset = std::clamp(m_nowOffset,
                plotLeft + kMinNowMargin - reference,
                plotRight - kMinNowMargin - reference);
    }
    update();
}

void WPhraseTimeline::endPan() {
    if (!m_bPanning) {
        return;
    }
    m_bPanning = false;
    m_panButton = Qt::NoButton;
    qApp->removeEventFilter(this);
    unsetCursor();
}

void WPhraseTimeline::resetPan() {
    endPan();
    m_nowOffset = 0.0;
    update();
}

WPhraseTimeline::~WPhraseTimeline() {
    endResize();
    endScrub();
    releaseScrub();
    endPan();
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

void WPhraseTimeline::beginScrub(int globalX) {
    m_bPressed = false;
    // The deck of the drag before may still be on its way to the place the
    // pointer let go at.
    if (!m_scrubGroup.isEmpty() && m_scrubGroup != m_pressed.group) {
        releaseScrub();
    }
    if (m_scrubGroup.isEmpty()) {
        m_scrubGroup = m_pressed.group;
        m_scrubValue = 0.0;
        // The position first: enabling takes it as the point to start from.
        ControlObject::set(ConfigKey(m_scrubGroup, kScratchPosition), m_scrubValue);
        ControlObject::set(ConfigKey(m_scrubGroup, kScratchPositionEnable), 1.0);
        const double bufferMs = ControlObject::get(
                ConfigKey(QStringLiteral("[App]"), QStringLiteral("output_latency_ms")));
        m_scrubLatchMs = std::clamp(
                static_cast<qint64>(kLatchBuffers * bufferMs), kMinLatchMs, kMaxLatchMs);
        m_scrubLatchTimer.start();
    }
    // Engine sample positions: two for every frame.
    m_scrubSamplesPerPixel = m_pressed.framesPerPixel * 2.0;
    m_scrubStartValue = m_scrubValue;
    m_pressGlobalX = globalX;
    m_bScrubbing = true;
    // As for resizing: the pointer may leave the strip for the waveforms,
    // whose windows keep the mouse events that arrive over them.
    qApp->installEventFilter(this);
}

void WPhraseTimeline::scrubTo(int globalX) {
    // Dragging to the right pulls the blocks to the right: the deck moves
    // back in its track.
    m_scrubValue = m_scrubStartValue -
            (globalX - m_pressGlobalX) * m_scrubSamplesPerPixel;
    passOnScrubValue();
}

void WPhraseTimeline::passOnScrubValue() {
    if (m_scrubGroup.isEmpty() || m_scrubLatchTimer.elapsed() < m_scrubLatchMs) {
        // Not yet, see kLatchBuffers. The refresh passes it on later even if
        // the pointer does not move again.
        return;
    }
    ControlObject::set(ConfigKey(m_scrubGroup, kScratchPosition), m_scrubValue);
}

void WPhraseTimeline::endScrub() {
    if (!m_bScrubbing) {
        return;
    }
    m_bScrubbing = false;
    qApp->removeEventFilter(this);
    // From here on settleScrub() watches the deck arrive.
    m_scrubSettleTicks = 0;
    m_scrubStillTicks = 0;
    m_scrubLastPosition = mixxx::audio::kInvalidFramePos;
}

void WPhraseTimeline::settleScrub() {
    passOnScrubValue();
    if (m_bScrubbing || m_scrubGroup.isEmpty() ||
            m_scrubLatchTimer.elapsed() < m_scrubLatchMs) {
        return;
    }
    mixxx::audio::FramePos position;
    double framesPerSecond = 0.0;
    for (const auto& deckState : PhraseAlignmentSnapshot::get().decks) {
        if (deckState.group == m_scrubGroup) {
            position = deckState.deck.position;
            framesPerSecond = deckState.deck.framesPerSecond;
            break;
        }
    }
    if (!position.isValid() || ++m_scrubSettleTicks > kMaxSettleTicks) {
        // The track is gone, or the deck does not come to rest.
        releaseScrub();
        return;
    }
    const bool still = m_scrubLastPosition.isValid() &&
            std::abs(position - m_scrubLastPosition) <
                    kSettledSecondsPerTick * framesPerSecond;
    m_scrubLastPosition = position;
    m_scrubStillTicks = still ? m_scrubStillTicks + 1 : 0;
    if (m_scrubStillTicks >= 2) {
        releaseScrub();
    }
}

void WPhraseTimeline::releaseScrub() {
    if (m_scrubGroup.isEmpty()) {
        return;
    }
    ControlObject::set(ConfigKey(m_scrubGroup, kScratchPositionEnable), 0.0);
    m_scrubGroup.clear();
}

bool WPhraseTimeline::eventFilter(QObject* pObject, QEvent* pEvent) {
    Q_UNUSED(pObject);
    if (!m_bResizing && !m_bScrubbing && !m_bPanning) {
        return false;
    }
    // The marker may be moved with the wheel pressed, everything else is
    // dragged with the left button.
    const Qt::MouseButton dragButton = m_bPanning ? m_panButton : Qt::LeftButton;
    switch (pEvent->type()) {
    case QEvent::MouseMove: {
        const auto* pMouseEvent = static_cast<QMouseEvent*>(pEvent);
        if (!(pMouseEvent->buttons() & dragButton)) {
            // The button is up although no release was seen: the drag is over.
            endResize();
            endScrub();
            endPan();
            return false;
        }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        const QPoint globalPos = pMouseEvent->globalPosition().toPoint();
#else
        const QPoint globalPos = pMouseEvent->globalPos();
#endif
        if (m_bResizing) {
            resizeTo(globalPos.y());
        } else if (m_bPanning) {
            panTo(globalPos.x());
        } else {
            scrubTo(globalPos.x());
        }
        // Nothing else reacts to the pointer during the drag.
        return true;
    }
    case QEvent::MouseButtonRelease: {
        const auto* pMouseEvent = static_cast<QMouseEvent*>(pEvent);
        if (pMouseEvent->button() == dragButton) {
            endResize();
            endScrub();
            endPan();
            return true;
        }
        return false;
    }
    case QEvent::WindowDeactivate:
    case QEvent::ApplicationDeactivate:
        endResize();
        endScrub();
        endPan();
        return false;
    default:
        return false;
    }
}

void WPhraseTimeline::dropPendingTrigger() {
    m_pPendingTrigger.reset();
    m_pPendingTrack.reset();
    m_pendingGroup.clear();
}

void WPhraseTimeline::dropPendingAlign() {
    m_pAlignEnd.reset();
    m_pAlignHotcue.reset();
    m_pAlignTrack.reset();
    m_alignGroup.clear();
}

void WPhraseTimeline::alignToPending(const Hit& hit) {
    const PhrasePointer pEndPhrase = m_pAlignEnd;
    const QString endGroup = m_alignGroup;
    const TrackPointer pEndTrack = m_pAlignTrack.lock();
    dropPendingAlign();
    if (!pEndPhrase || !pEndTrack || !hit.pPhrase) {
        return;
    }
    // Where the two decks are and how fast they play, as of the last audio
    // callback. Only used to tell which programme steps lie on the way; the
    // engine works the alignment out itself, to the sample.
    const PhraseAlignmentSnapshot::DeckState* pEndDeck = nullptr;
    const PhraseAlignmentSnapshot::DeckState* pStartDeck = nullptr;
    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    for (const auto& deckState : snapshot.decks) {
        if (deckState.group == endGroup) {
            pEndDeck = &deckState;
        } else if (deckState.group == hit.group) {
            pStartDeck = &deckState;
        }
    }
    if (!pEndDeck || !pStartDeck || pEndDeck->pTrack != pEndTrack ||
            !pEndDeck->deck.phrases.contains(pEndPhrase)) {
        return; // the track or the phrase picked first is gone
    }
    const mixxx::audio::FramePos alignedPosition = mixxx::phrasePreAlignPosition(
            hit.pPhrase->getStartPosition(),
            pStartDeck->deck.framesPerSecond,
            pEndDeck->deck.position,
            pEndPhrase->getEndPosition(),
            pEndDeck->deck.framesPerSecond);
    if (!alignedPosition.isValid()) {
        return; // the first deck is past the end of its phrase already
    }
    // First the steps that would fire on the way, then the move: the engine
    // takes both over with its next callback, in this order.
    PhraseProgramSteps::instance().removeForAlign(endGroup,
            pEndPhrase.get(),
            pEndDeck->deck.position.value(),
            hit.group,
            hit.pPhrase.get(),
            alignedPosition.value());
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_align_deck")),
            pEndDeck->number);
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_align_end")),
            pEndPhrase->getEndPosition().toEngineSamplePos());
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_align")),
            hit.pPhrase->getStartPosition().toEngineSamplePos());
}

void WPhraseTimeline::alignHotcueToPending(const Hit& hit) {
    const CuePointer pFirst = m_pAlignHotcue;
    const QString firstGroup = m_alignGroup;
    const TrackPointer pFirstTrack = m_pAlignTrack.lock();
    dropPendingAlign();
    if (!pFirst || !pFirstTrack || !hit.pHotcue) {
        return;
    }
    // As in alignToPending(): only to know which programme steps are in the
    // way.
    const PhraseAlignmentSnapshot::DeckState* pFirstDeck = nullptr;
    const PhraseAlignmentSnapshot::DeckState* pSecondDeck = nullptr;
    const PhraseAlignmentSnapshot::Snapshot& snapshot = PhraseAlignmentSnapshot::get();
    for (const auto& deckState : snapshot.decks) {
        if (deckState.group == firstGroup) {
            pFirstDeck = &deckState;
        } else if (deckState.group == hit.group) {
            pSecondDeck = &deckState;
        }
    }
    if (!pFirstDeck || !pSecondDeck || pFirstDeck->pTrack != pFirstTrack ||
            !pFirstTrack->getCuePoints(ReferenceHotcues::currentBank(firstGroup))
                     .contains(pFirst)) {
        return; // the track or the hotcue picked first is gone
    }
    const mixxx::audio::FramePos firstPoint = pFirst->getPosition();
    const mixxx::audio::FramePos secondPoint = hit.pHotcue->getPosition();
    const mixxx::audio::FramePos alignedPosition =
            mixxx::alignedPosition(secondPoint,
                    pSecondDeck->deck.framesPerSecond,
                    pFirstDeck->deck.position,
                    firstPoint,
                    pFirstDeck->deck.framesPerSecond);
    if (!alignedPosition.isValid() || alignedPosition >= pSecondDeck->trackEnd) {
        return; // the second track would be over by now
    }
    PhraseProgramSteps::instance().removeForAlign(firstGroup,
            firstPoint.value(),
            pFirstDeck->deck.position.value(),
            hit.group,
            secondPoint.value(),
            alignedPosition.value());
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_align_deck")),
            pFirstDeck->number);
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_align_end")),
            firstPoint.toEngineSamplePos());
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("hotcue_align")),
            secondPoint.toEngineSamplePos());
}

void WPhraseTimeline::pickForAlign(const Hit& hit, bool isHotcue) {
    m_alignGroup = hit.group;
    m_pAlignTrack = hit.pTrack;
    m_pAlignEnd = isHotcue ? PhrasePointer() : hit.pPhrase;
    m_pAlignHotcue = isHotcue ? hit.pHotcue : CuePointer();
    // Without this the next refresh could see Ctrl as not held yet and drop
    // the pick again.
    m_bCtrlHeld = true;
}

void WPhraseTimeline::handleLeftClick(const Hit& hit, Qt::KeyboardModifiers modifiers) {
    if (modifiers.testFlag(Qt::ControlModifier) && !modifiers.testFlag(Qt::ShiftModifier)) {
        // Lining two phrases up: first the phrase that ends, then, on
        // another deck, the phrase that is to start at that moment. Or two
        // hotcues, one on top of the other. A second click on the same deck
        // picks anew - a deck cannot be lined up against itself. The first
        // click decides between phrases and hotcues; until Ctrl is let go
        // clicks on the other kind do nothing.
        dropPendingTrigger();
        const bool isHotcue = m_pAlignHotcue || (!m_pAlignEnd && hit.pHotcue);
        if (isHotcue ? !hit.pHotcue : (hit.pHotcue || !hit.pPhrase)) {
            return;
        }
        if ((!m_pAlignEnd && !m_pAlignHotcue) || hit.group == m_alignGroup) {
            pickForAlign(hit, isHotcue);
        } else if (isHotcue) {
            alignHotcueToPending(hit);
        } else {
            alignToPending(hit);
        }
        return;
    }
    if (!hit.pPhrase) {
        return;
    }
    if (modifiers.testFlag(Qt::ShiftModifier)) {
        dropPendingAlign();
        // Programming a step: first the phrase whose end triggers it, then
        // the phrase whose start is jumped to.
        if (!m_pPendingTrigger) {
            m_pendingGroup = hit.group;
            m_pPendingTrack = hit.pTrack;
            m_pPendingTrigger = hit.pPhrase;
            // Without this the next refresh could see Shift as not held yet
            // and drop the pick again.
            m_bShiftHeld = true;
        } else {
            PhraseProgramSteps::instance().add(m_pendingGroup,
                    m_pPendingTrack.lock(),
                    m_pPendingTrigger,
                    hit.group,
                    hit.pTrack,
                    hit.pPhrase);
            dropPendingTrigger();
        }
        return;
    }
    const double start = hit.pPhrase->getStartPosition().toEngineSamplePos();
    // The deck jumps to the start of the phrase like to a hotcue.
    ControlObject::set(ConfigKey(hit.group, QStringLiteral("phrase_goto")), start);
}

void WPhraseTimeline::handleRightClick(const Hit& hit, Qt::KeyboardModifiers modifiers) {
    const bool shift = modifiers.testFlag(Qt::ShiftModifier);
    const bool ctrl = modifiers.testFlag(Qt::ControlModifier);
    if (shift && ctrl) {
        PhraseProgramSteps::instance().clear();
        dropPendingTrigger();
    } else if (!hit.pPhrase) {
        return;
    } else if (shift) {
        PhraseProgramSteps::instance().removeOneAt(hit.pPhrase.get());
    } else if (!ctrl) {
        emit phraseChosen(hit.group, hit.pPhrase);
    }
}

void WPhraseTimeline::mousePressEvent(QMouseEvent* pEvent) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF pos = pEvent->position();
    const QPoint globalPos = pEvent->globalPosition().toPoint();
#else
    const QPointF pos = pEvent->localPos();
    const QPoint globalPos = pEvent->globalPos();
#endif
    if (m_bPanning || m_bResizing || m_bScrubbing) {
        // A second button during a drag changes nothing.
        return;
    }
    if (pEvent->button() == Qt::RightButton) {
        handleRightClick(hitTest(pos), pEvent->modifiers());
        update();
        return;
    }
    if (pEvent->button() == Qt::MiddleButton) {
        // Dragging with the wheel pressed moves the play marker sideways.
        beginPan(globalPos.x(), Qt::MiddleButton);
        return;
    }
    if (pEvent->button() != Qt::LeftButton) {
        WWidget::mousePressEvent(pEvent);
        return;
    }
    if (isOnResizeEdge(pos)) {
        // Dragging the top edge changes the height of the strip.
        beginResize(globalPos.y());
        return;
    }
    if (isOnPanBar(pos)) {
        // So does dragging the bar along the bottom.
        beginPan(globalPos.x(), Qt::LeftButton);
        return;
    }
    const Hit hit = hitTest(pos);
    if (hit.group.isEmpty()) {
        return;
    }
    if (pEvent->modifiers() & (Qt::ShiftModifier | Qt::ControlModifier)) {
        handleLeftClick(hit, pEvent->modifiers());
        update();
        return;
    }
    // A click or the start of a drag: decided when the pointer moves or the
    // button is let go.
    m_bPressed = true;
    m_pressed = hit;
    m_pressGlobalX = globalPos.x();
}

void WPhraseTimeline::mouseMoveEvent(QMouseEvent* pEvent) {
    if (m_bResizing || m_bScrubbing || m_bPanning) {
        // Handled by eventFilter().
        return;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF pos = pEvent->position();
    const QPoint globalPos = pEvent->globalPosition().toPoint();
#else
    const QPointF pos = pEvent->localPos();
    const QPoint globalPos = pEvent->globalPos();
#endif
    m_bHovered = true;
    m_hoverPos = pos;
    if (m_bPressed) {
        if (!(pEvent->buttons() & Qt::LeftButton)) {
            m_bPressed = false;
        } else if (std::abs(globalPos.x() - m_pressGlobalX) >= kDragThresholdPx) {
            // Starts where the button went down, so the block stays under
            // the pointer.
            beginScrub(m_pressGlobalX);
            scrubTo(globalPos.x());
            return;
        }
    }
    // The double arrows mark what can be dragged: up-down the top edge,
    // sideways the bar along the bottom.
    if (isOnResizeEdge(pos)) {
        setCursor(Qt::SizeVerCursor);
    } else if (isOnPanBar(pos)) {
        setCursor(Qt::SizeHorCursor);
    } else {
        unsetCursor();
    }
    WWidget::mouseMoveEvent(pEvent);
}

void WPhraseTimeline::mouseReleaseEvent(QMouseEvent* pEvent) {
    if (m_bPanning && pEvent->button() == m_panButton) {
        endPan();
        return;
    }
    if (pEvent->button() != Qt::LeftButton) {
        WWidget::mouseReleaseEvent(pEvent);
        return;
    }
    if (m_bResizing) {
        endResize();
        return;
    }
    if (m_bScrubbing) {
        endScrub();
        return;
    }
    if (m_bPressed) {
        // Let go without having dragged: a click.
        m_bPressed = false;
        handleLeftClick(m_pressed, Qt::NoModifier);
        update();
    }
}

void WPhraseTimeline::mouseDoubleClickEvent(QMouseEvent* pEvent) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPointF pos = pEvent->position();
#else
    const QPointF pos = pEvent->localPos();
#endif
    // A double click with the wheel, or on the bar along the bottom, puts the
    // play marker back below that of the waveforms. The first click of it
    // has started a drag of the marker that did not move it.
    if (pEvent->button() == Qt::MiddleButton ||
            (pEvent->button() == Qt::LeftButton && isOnPanBar(pos))) {
        resetPan();
        return;
    }
    // Anything else counts as a second press, as before: a double click on a
    // block jumps there twice.
    mousePressEvent(pEvent);
}

void WPhraseTimeline::wheelEvent(QWheelEvent* pEvent) {
    pEvent->accept();
    if (m_bResizing || m_bScrubbing || m_bPanning) {
        return;
    }
    // Up shows less time, larger, as on the waveforms. Wheels and touchpads
    // that scroll finer than a notch at a time zoom by a part of a step.
    const int delta = pEvent->angleDelta().y();
    if (delta != 0) {
        zoomBy(delta / 120.0);
    }
}

void WPhraseTimeline::leaveEvent(QEvent* pEvent) {
    m_bHovered = false;
    if (!m_bResizing && !m_bPanning) {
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

    const QFont font = labelFont(painter.font(), rowHeight);
    painter.setFont(font);
    const QFontMetricsF metrics(font);
    const bool labelsFit = rowHeight >= 9.0;

    const float pulse = PhraseAlignmentSnapshot::pulse();

    // The programme steps: their pennants, and the two phrases of the step
    // that fires next, which pulse - unless nothing can fire at the moment.
    PhraseProgramSteps& program = PhraseProgramSteps::instance();
    const QList<PhraseProgramSteps::Step>& steps = program.steps();
    const Phrase* pNextTrigger = nullptr;
    const Phrase* pNextTarget = nullptr;
    if (!steps.isEmpty() && program.isFirstArmed()) {
        pNextTrigger = steps.first().pTrigger.get();
        pNextTarget = steps.first().pTarget.get();
    }
    // The block under the pointer glows while Shift or Ctrl is held:
    // programming a step, or lining two phrases up. With Ctrl a hotcue does
    // instead, if there is one. Only what a click would pick glows.
    const Phrase* pHovered = nullptr;
    const Cue* pHoveredHotcue = nullptr;
    if ((m_bShiftHeld || m_bCtrlHeld) && m_bHovered) {
        const Hit hovered = hitTest(m_hoverPos);
        if (m_bShiftHeld) {
            pHovered = hovered.pPhrase.get();
        } else if (hovered.pHotcue) {
            pHoveredHotcue = m_pAlignEnd ? nullptr : hovered.pHotcue.get();
        } else if (!m_pAlignHotcue) {
            pHovered = hovered.pPhrase.get();
        }
    }
    const bool blinkOn =
            (QDateTime::currentMSecsSinceEpoch() / kBlinkHalfPeriodMs) % 2 == 0;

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

        const QList<HotcueBox> hotcues = hotcueBoxes(deckState, layout, y);
        QList<PhraseTimelineMarkers::Taken> taken;
        taken.reserve(hotcues.size());
        for (const HotcueBox& hotcue : hotcues) {
            taken.append({hotcue.rect.left(), hotcue.rect.right()});
        }
        // Drawn at the end, on top of the hotcues.
        QList<Pennant> pennants;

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

            const bool firesNext =
                    pPhrase.get() == pNextTrigger || pPhrase.get() == pNextTarget;

            QColor fill = color;
            if (firesNext) {
                // The fill itself lights up and dims, also on a phrase that
                // has been played already: it may be jumped back to.
                // It stays the colour of its type, so the label on it can
                // be read at any moment.
                fill = color.lighter(100 + static_cast<int>(35 * pulse));
                fill.setAlphaF(0.35 + 0.65 * pulse);
            } else {
                fill.setAlphaF(played ? kPlayedAlpha : kUpcomingAlpha);
            }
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

            if (pPhrase.get() == pHovered) {
                // A steady glow, not a pulsing one like that of a coincidence.
                const QColor glowColor = color.lighter(170);
                painter.setBrush(Qt::NoBrush);
                for (int ring = 3; ring >= 1; --ring) {
                    QColor ringColor = glowColor;
                    ringColor.setAlphaF(0.75 / ring);
                    painter.setPen(QPen(ringColor, 1.0));
                    painter.drawRect(block.adjusted(
                            -ring + 0.5, -ring + 0.5, ring - 0.5, ring - 0.5));
                }
                painter.setPen(QPen(QColor(Qt::white), 1.0));
                painter.drawRect(block.adjusted(0.5, 0.5, -0.5, -0.5));
            }

            if (pPhrase == m_pAlignEnd && blinkOn) {
                // Picked to be lined up against: its end blinks, the edge the
                // phrase picked next will start at.
                const qreal edge = std::min<qreal>(3.0, block.width());
                painter.fillRect(QRectF(block.right() - edge, block.top(), edge, block.height()),
                        QColor(Qt::white));
                painter.setPen(QPen(QColor(Qt::white), 1.0));
                painter.setBrush(Qt::NoBrush);
                painter.drawRect(block.adjusted(0.5, 0.5, -0.5, -0.5));
            }

            // That of a half-made step blinks.
            const Pennants ownPennants = pennantsOf(pPhrase, block, blinkOn);
            pennants.append(ownPennants.list);

            if (labelsFit) {
                // The full name with the beat count if the block is wide
                // enough, else the abbreviation. The label sticks to the left
                // edge of the strip while its block reaches beyond it, and
                // keeps clear of the pennants.
                // It moves aside for the hotcues, too, and rather gets shorter
                // than covered. If there is no room at all it stays where it
                // is and the hotcue covers it.
                const int beats = PhraseStyle::beatCount(deckState.pBeats, *pPhrase);
                const qreal textLeft =
                        std::max(ownPennants.left - 1.0, layout.plotLeft) + 2.0;
                const qreal textRight = ownPennants.right - 1.0;
                const QString candidates[] = {PhraseStyle::label(type, beats),
                        PhraseStyle::shortLabel(type, beats),
                        mixxx::phraseTypeShortName(type)};
                QString text;
                qreal x = textLeft;
                for (const QString& candidate : candidates) {
                    const std::optional<qreal> room =
                            PhraseTimelineMarkers::roomForLabel(textLeft,
                                    textRight,
                                    metrics.horizontalAdvance(candidate),
                                    taken);
                    if (room) {
                        text = candidate;
                        x = *room;
                        break;
                    }
                }
                if (text.isEmpty()) {
                    for (const QString& candidate : candidates) {
                        if (metrics.horizontalAdvance(candidate) <= textRight - textLeft) {
                            text = candidate;
                            break;
                        }
                    }
                }
                if (!text.isEmpty()) {
                    painter.setPen(played ? m_textColor : QColor(Qt::white));
                    painter.drawText(QRectF(x, y, textRight - x, rowHeight),
                            Qt::AlignLeft | Qt::AlignVCenter,
                            text);
                }
            }
        }

        // What the recommendations refer to: a white frame, dashed for the
        // selected candidate, solid for one that has been loaded.
        const TrackId trackId = deckState.pTrack ? deckState.pTrack->getId() : TrackId();
        const auto drawMark = [&](auto&& isMarked, const QColor& color, Qt::PenStyle style) {
            // One frame around all phrases of the part, from the first start
            // to the last end.
            qreal left = 0.0;
            qreal right = 0.0;
            bool found = false;
            for (const auto& pPhrase : deckState.deck.phrases) {
                const mixxx::audio::FramePos start = pPhrase->getStartPosition();
                const mixxx::audio::FramePos end = pPhrase->getEndPosition();
                if (!isMarked(*pPhrase)) {
                    continue;
                }
                const qreal x1 = layout.xOfSecond(deckState.deck.secondsUntil(start));
                const qreal x2 = layout.xOfSecond(deckState.deck.secondsUntil(end));
                left = found ? std::min(left, x1) : x1;
                right = found ? std::max(right, x2) : x2;
                found = true;
            }
            if (!found) {
                return;
            }
            const QRectF frame = QRectF(left, y, std::max<qreal>(right - left, 4.0), rowHeight)
                                         .adjusted(1.0, 1.0, -1.0, -1.0);
            painter.setBrush(Qt::NoBrush);
            // Dark below, so it stands out on light and on dimmed blocks.
            painter.setPen(QPen(QColor(0, 0, 0, 160), 4.0));
            painter.drawRect(frame);
            QPen pen(color, 2.0, style);
            pen.setCapStyle(Qt::FlatCap);
            painter.setPen(pen);
            painter.drawRect(frame);
        };
        const auto loadedMark = PhraseMatchMarks::loaded(trackId);
        const auto selectedMark = PhraseMatchMarks::selected(trackId);
        const auto coveredBy = [](const PhraseMatchMarks::Mark& mark) {
            return [&mark](const Phrase& phrase) {
                return mark.covers(phrase.getStartPosition().value(),
                        phrase.getEndPosition().value());
            };
        };
        if (loadedMark) {
            drawMark(coveredBy(*loadedMark), Qt::white, Qt::SolidLine);
        }
        if (selectedMark &&
                (!loadedMark || loadedMark->startFrame != selectedMark->startFrame)) {
            drawMark(coveredBy(*selectedMark), Qt::white, Qt::DashLine);
        }
        // On top: it is always also the one that is selected.
        drawMark(
                [&](const Phrase& phrase) {
                    return PhraseMatchMarks::isChosen(deckState.group, &phrase);
                },
                QColor::fromRgb(kChosenColor),
                Qt::SolidLine);

        for (const HotcueBox& hotcue : hotcues) {
            const QRectF& rect = hotcue.rect;
            if (rect.right() < layout.plotLeft - 4.0 || rect.left() > layout.plotRight + 4.0) {
                continue;
            }
            const QColor color = mixxx::RgbColor::toQColor(hotcue.pCue->getColor());
            const QString text = QString::number(hotcue.pCue->getHotCue() + 1);
            if (hotcue.pCue->getType() == mixxx::CueType::Loop) {
                drawLoopHotcue(&painter, rect, color, text);
            } else {
                drawHotcue(&painter, rect, color, text);
            }
        }
        // On top of all of them, so a neighbour does not cut it off.
        for (const HotcueBox& hotcue : hotcues) {
            const bool isPicked = hotcue.pCue == m_pAlignHotcue && blinkOn;
            if (!isPicked && hotcue.pCue.get() != pHoveredHotcue) {
                continue;
            }
            // Around the square, to leave the number alone, and dark on either
            // side: many hotcues are white themselves.
            const qreal width = isPicked ? 2.0 : 1.0;
            const QRectF frame = hotcue.rect.adjusted(-width, -width, width, width);
            painter.setBrush(Qt::NoBrush);
            painter.setPen(QPen(QColor(Qt::black), width + 2.0));
            painter.drawRect(frame);
            painter.setPen(QPen(QColor(Qt::white), width));
            painter.drawRect(frame);
        }

        if (!pennants.isEmpty()) {
            painter.setFont(pennantFont(font, rowHeight));
            for (const Pennant& pennant : std::as_const(pennants)) {
                // Black with a white number where the step is triggered, white
                // with a black number where it lands.
                drawPennant(&painter,
                        pennant.rect.left(),
                        pennant.rect.top(),
                        pennant.rect.width(),
                        pennant.rect.height(),
                        pennant.text,
                        pennant.trigger ? QColor(Qt::black) : QColor(Qt::white),
                        pennant.trigger ? QColor(Qt::white) : QColor(Qt::black));
            }
            painter.setFont(font);
        }

        // The number of the deck, in front of the plot.
        painter.setClipping(false);
        painter.setPen(m_textColor);
        painter.drawText(QRectF(0.0, y, kDeckLabelWidth - 2.0, rowHeight),
                Qt::AlignRight | Qt::AlignVCenter,
                QString::number(deckState.number));
    }

    // The bar along the bottom that moves the play marker, with its grip
    // below the marker. Once the marker has been moved, a notch shows where
    // it came from: below the marker of the waveforms.
    const QRectF bar(layout.plotLeft,
            layout.barTop,
            layout.plotRight - layout.plotLeft,
            kPanBarHeight);
    QColor barColor = m_textColor;
    barColor.setAlphaF(0.10f);
    painter.fillRect(bar, barColor);
    if (layout.nowX != std::round(layout.referenceX)) {
        QColor notchColor = m_textColor;
        notchColor.setAlphaF(0.6f);
        painter.fillRect(QRectF(std::round(layout.referenceX) - 1.0,
                                 layout.barTop + 1.0,
                                 3.0,
                                 kPanBarHeight - 2.0),
                notchColor);
    }
    const bool gripActive = m_bPanning || (m_bHovered && isOnPanBar(m_hoverPos));
    QColor gripColor = m_nowColor;
    gripColor.setAlphaF(gripActive ? 0.75f : 0.40f);
    const QRectF grip(layout.nowX - kPanGripHalfWidth,
            layout.barTop + 1.0,
            2.0 * kPanGripHalfWidth + 1.0,
            kPanBarHeight - 1.0);
    painter.setClipRect(bar);
    painter.fillRect(grip, gripColor);
    // Two short grooves on either side of the marker line mark the grip as
    // something to take hold of.
    QColor grooveColor = m_backgroundColor;
    grooveColor.setAlphaF(0.8f);
    for (const qreal dx : {-6.0, -3.0, 3.0, 6.0}) {
        painter.fillRect(QRectF(layout.nowX + dx, layout.barTop + 2.0, 1.0, kPanBarHeight - 3.0),
                grooveColor);
    }
    painter.setClipping(false);

    // The play marker: across all rows, ending right where the grip begins.
    painter.fillRect(QRectF(layout.nowX, 0.0, 1.0, grip.top()), m_nowColor);
}
