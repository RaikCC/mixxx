#include "widget/wwaveformviewer.h"

#include <QApplication>
#include <QDragEnterEvent>
#include <QEvent>
#include <QHash>
#include <QIcon>
#include <QMenu>
#ifdef MIXXX_USE_QOPENGL
#include <QOpenGLWindow>
#endif
#include <QPixmap>
#include <algorithm>

#include "control/controlproxy.h"
#include "mixer/basetrackplayer.h"
#include "mixer/playermanager.h"
#include "moc_wwaveformviewer.cpp"
#include "track/beats.h"
#include "track/track.h"
#include "util/dnd.h"
#include "util/math.h"
#include "waveform/phrasestyle.h"
#include "waveform/waveformwidgetfactory.h"
#include "waveform/widgets/waveformwidgetabstract.h"
#include "widget/wcuemenupopup.h"
#include "widget/wglwidget.h"
#include "widget/wnotemenupopup.h"

// The type that was chosen last, on any deck: the type of the phrase placed
// last, or the one picked last in the menu. The next new phrase starts from
// it (see mixxx::phraseTypeForNewPhrase). Intro after a start.
mixxx::PhraseType WWaveformViewer::s_lastPhraseType = mixxx::PhraseType::Intro;

WWaveformViewer::WWaveformViewer(
        const QString& group,
        UserSettingsPointer pConfig,
        PlayerManager* pPlayerManager,
        QWidget* parent)
        : WWidget(parent),
          m_group(group),
          m_pConfig(pConfig),
          m_zoomZoneWidth(20),
          m_bScratching(false),
          m_bBending(false),
          m_pCueMenuPopup(make_parented<WCueMenuPopup>(pConfig, this)),
          m_pNoteMenuPopup(make_parented<WNoteMenuPopup>(this)),
          m_pPlayerManager(pPlayerManager),
          m_waveformWidget(nullptr) {
    setMouseTracking(true);
    setAcceptDrops(true);
    m_pZoom = new ControlProxy(group, "waveform_zoom", this, ControlFlag::NoAssertIfMissing);
    m_pZoom->connectValueChanged(this, &WWaveformViewer::onZoomChange);

    m_pQuantizeEnabled = new ControlProxy(
            group, "quantize", this, ControlFlag::NoAssertIfMissing);

    m_pShowPhrases = new ControlProxy(PhraseStyle::kControlGroup,
            PhraseStyle::kShowControl,
            this,
            ControlFlag::NoAssertIfMissing);
    m_pEditPhrases = new ControlProxy(PhraseStyle::kControlGroup,
            PhraseStyle::kEditControl,
            this,
            ControlFlag::NoAssertIfMissing);

    connect(m_pNoteMenuPopup.get(),
            &WNoteMenuPopup::noteRemoved,
            this,
            &WWaveformViewer::slotRemoveNote);

    m_pScratchPositionEnable = new ControlProxy(
            group, "scratch_position_enable", this, ControlFlag::NoAssertIfMissing);
    m_pScratchPosition = new ControlProxy(
            group, "scratch_position", this, ControlFlag::NoAssertIfMissing);
    m_pWheel = new ControlProxy(
            group, "wheel", this, ControlFlag::NoAssertIfMissing);
    m_pPlayEnabled = new ControlProxy(group, "play", this, ControlFlag::NoAssertIfMissing);
    m_pPassthroughEnabled = make_parented<ControlProxy>(group, "passthrough", this);
    m_pPassthroughEnabled->connectValueChanged(this, &WWaveformViewer::passthroughChanged);

    setAttribute(Qt::WA_OpaquePaintEvent);
    setFocusPolicy(Qt::NoFocus);
}

WWaveformViewer::~WWaveformViewer() {
    //qDebug() << "~WWaveformViewer";
}

void WWaveformViewer::setup(const QDomNode& node, const SkinContext& context) {
    if (m_waveformWidget) {
        m_waveformWidget->setup(node, context);
        m_dimBrightThreshold = m_waveformWidget->getDimBrightThreshold();
    }
}

void WWaveformViewer::resizeEvent(QResizeEvent* event) {
    Q_UNUSED(event);
    if (m_waveformWidget) {
        // Note m_waveformWidget is a WaveformWidgetAbstract,
        // so this calls the method of WaveformWidgetAbstract,
        // note of the derived waveform widgets which are also
        // a QWidget, though that will be called directly.
        m_waveformWidget->resize(width(), height());
    }
}

void WWaveformViewer::showEvent(QShowEvent* event) {
    Q_UNUSED(event);
    if (m_waveformWidget) {
        // We leave it up to Qt to set the size of the derived
        // waveform widget, but we still need to set the size
        // of the renderer.
        m_waveformWidget->resizeRenderer(
                width(), height(), static_cast<float>(devicePixelRatioF()));
    }
}

void WWaveformViewer::mousePressEvent(QMouseEvent* event) {
    if (!m_waveformWidget || m_waveformWidget->getType() == WaveformWidgetType::Empty) {
        return;
    }

    m_mouseAnchor = event->pos();

    if (event->button() == Qt::LeftButton) {
        // Pressing a standing note arms a move/edit gesture instead of scratching
        // (concept section 6): dragging past a threshold moves the note, a click
        // without dragging opens its editor (decided on release). Only in the
        // standing view, where the labels are shown.
        if (!isPlaying()) {
            NotePointer pNote = m_waveformWidget->getNoteLabelAtPoint(event->pos());
            if (pNote) {
                m_pPressedNote = pNote;
                m_bDraggingNote = false;
                setCursor(Qt::ClosedHandCursor);
                return;
            }
        }
        // In phrase edit mode a press on a phrase arms moving it, over its
        // whole height, or resizing it at one of its two ends. Outside of
        // phrases the waveform does nothing in edit mode: the mouse edits
        // phrases there and must not move the track by accident.
        if (isPhraseEditingActive()) {
            const PhraseHit hit = phraseAtPoint(event->pos());
            if (hit.pPhrase) {
                m_pPressedPhrase = hit.pPhrase;
                m_pressedPhraseZone = hit.zone;
                m_bDraggingPhrase = false;
                const mixxx::audio::FramePos pressed = rawFramePosFromMouse(event->pos());
                m_phraseGrabOffset = pressed.isValid()
                        ? pressed - hit.pPhrase->getStartPosition()
                        : 0;
                setPhraseCursor(cursorForPhraseZone(hit.zone));
            }
            return;
        }
        // If we are pitch-bending then disable and reset because the two
        // shouldn't be used at once.
        if (m_bBending) {
            m_pWheel->setParameter(0.5);
            m_bBending = false;
        }
        m_bScratching = true;
        int eventPosValue = m_waveformWidget->getOrientation() == Qt::Horizontal ?
                    event->pos().x() : event->pos().y();
        double audioSamplePerPixel = m_waveformWidget->getAudioSamplePerPixel();
        double targetPosition = -1.0 * eventPosValue * audioSamplePerPixel * 2;
        m_pScratchPosition->set(targetPosition);
        m_pScratchPositionEnable->set(1.0);
    } else if (event->button() == Qt::RightButton) {
        const auto currentTrack = m_waveformWidget->getTrackInfo();
        if (!isPlaying() && m_pHoveredMark) {
            auto cueAtClickPos = getCuePointerFromCueMark(m_pHoveredMark);
            if (cueAtClickPos) {
                m_pCueMenuPopup->setTrackCueGroup(currentTrack, cueAtClickPos, m_group);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
                m_pCueMenuPopup->popup(event->globalPosition().toPoint());
#else
                m_pCueMenuPopup->popup(event->globalPos());
#endif
            }
        } else if (isPhraseEditingActive()) {
            // No pitch bend by dragging either; a right-click still opens the
            // menu of a phrase (on release).
            return;
        } else {
            // If we are scratching then disable and reset because the two shouldn't
            // be used at once.
            if (m_bScratching) {
                m_pScratchPositionEnable->set(0.0);
                m_bScratching = false;
            }
            m_pWheel->setParameter(0.5);
            m_bBending = true;
        }
    }

    // Set the cursor to a hand while the mouse is down (when cue menu is not open).
    if (!m_pCueMenuPopup->isVisible()) {
        setCursor(Qt::ClosedHandCursor);
    }
}

void WWaveformViewer::mouseDoubleClickEvent(QMouseEvent* event) {
    if (!m_waveformWidget || m_waveformWidget->getType() == WaveformWidgetType::Empty) {
        return;
    }
    if (event->button() != Qt::LeftButton) {
        return;
    }
    // The single click preceding this double-click already opened the editor for
    // a note under the cursor (a click on a note edits it). Don't act again on
    // top of the open popup.
    if (m_pNoteMenuPopup->isVisible()) {
        return;
    }
    // A double-click is meant for authoring a note, not scratching: undo the
    // scratch the preceding single press started.
    if (m_bScratching) {
        m_pScratchPositionEnable->set(0.0);
        m_bScratching = false;
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    const QPoint globalPos = event->globalPosition().toPoint();
#else
    const QPoint globalPos = event->globalPos();
#endif
    // In phrase edit mode a double click belongs to the phrases: on a phrase
    // it opens the menu (type, delete), on free waveform it places a new
    // phrase. This also works while the deck is playing.
    if (isPhraseEditingActive()) {
        const PhraseHit hit = phraseAtPoint(event->pos());
        if (hit.pPhrase) {
            showPhraseMenu(hit.pPhrase, globalPos);
        } else {
            createPhraseAt(event->pos());
        }
        return;
    }
    // Notes are authored in the standing view; while playing the labels are
    // hidden and replaced by the live-ETA preview.
    if (isPlaying()) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }
    // Double-clicking an existing note edits it rather than stacking a new one
    // on top of it.
    NotePointer pExisting = m_waveformWidget->getNoteLabelAtPoint(event->pos());
    if (pExisting) {
        openNoteEditor(pExisting, false, globalPos);
        return;
    }
    createNoteAt(event->pos(), globalPos);
}

void WWaveformViewer::mouseMoveEvent(QMouseEvent* event) {
    if (!m_waveformWidget || m_waveformWidget->getType() == WaveformWidgetType::Empty) {
        return;
    }

    // Dragging an armed standing note moves it (concept section 6). A small
    // movement is still treated as a click (handled on release); past the
    // threshold the note follows the cursor live.
    if (m_pPressedNote) {
        if (!m_bDraggingNote &&
                (event->pos() - m_mouseAnchor).manhattanLength() >=
                        QApplication::startDragDistance()) {
            m_bDraggingNote = true;
        }
        if (m_bDraggingNote) {
            const mixxx::audio::FramePos position = framePosFromMouse(event->pos());
            if (position.isValid()) {
                // The note is connected to the track, so this marks it dirty and
                // re-renders immediately. framePosFromMouse snaps to the nearest
                // beat when the deck's quantize is on, exactly like authoring.
                m_pPressedNote->setPosition(position);
            }
        }
        return;
    }

    // Dragging an armed phrase handle moves or resizes the phrase live, past
    // the same threshold as for notes.
    if (m_pPressedPhrase) {
        if (!m_bDraggingPhrase &&
                (event->pos() - m_mouseAnchor).manhattanLength() >=
                        QApplication::startDragDistance()) {
            m_bDraggingPhrase = true;
        }
        if (m_bDraggingPhrase) {
            dragPressedPhraseTo(event->pos());
        }
        return;
    }

    // Only send signals for mouse moving if the left button is pressed
    if (m_bScratching) {
        int eventPosValue = m_waveformWidget->getOrientation() == Qt::Horizontal ?
                    event->pos().x() : event->pos().y();
        // Adjusts for one-to-one movement.
        double audioSamplePerPixel = m_waveformWidget->getAudioSamplePerPixel();
        double targetPosition = -1.0 * eventPosValue * audioSamplePerPixel * 2;
        //qDebug() << "Target:" << targetPosition;
        m_pScratchPosition->set(targetPosition);
    } else if (m_bBending) {
        QPoint diff = event->pos() - m_mouseAnchor;
        int diffValue = m_waveformWidget->getOrientation() == Qt::Horizontal ?
                    diff.x() : diff.y();
        // Start at the middle of [0.0, 1.0], and emit values based on how far
        // the mouse has traveled horizontally. Note, for legacy (MIDI) reasons,
        // this is tuned to 127.
        // NOTE(rryan): This is basically a direct connection to the "wheel"
        // control since we manually connect it in LegacySkinParser regardless
        // of whether the skin specifies it. See ControlTTRotaryBehavior to see
        // where this value is handled.
        double v = 0.5 + (diffValue / 1270.0);
        // clamp to [0.0, 1.0]
        v = math_clamp(v, 0.0, 1.0);
        m_pWheel->setParameter(v);
    } else if (isPlaying()) {
        updatePhraseHoverCursor(event->pos());
    } else {
        // Hint that a standing note's label is clickable to edit it.
        if (m_waveformWidget->getNoteLabelAtPoint(event->pos())) {
            setPhraseCursor(Qt::ArrowCursor);
            setCursor(Qt::PointingHandCursor);
        } else {
            if (cursor().shape() == Qt::PointingHandCursor) {
                setCursor(Qt::ArrowCursor);
            }
            updatePhraseHoverCursor(event->pos());
        }
        WaveformMarkPointer pMark;
        pMark = m_waveformWidget->getCueMarkAtPoint(event->pos());
        if (pMark && getCuePointerFromCueMark(pMark)) {
            if (!m_pHoveredMark) {
                m_pHoveredMark = pMark;
                highlightMark(pMark);
            } else if (pMark != m_pHoveredMark) {
                unhighlightMark(m_pHoveredMark);
                m_pHoveredMark = pMark;
                highlightMark(pMark);
            }
        } else {
            if (m_pHoveredMark) {
                unhighlightMark(m_pHoveredMark);
                m_pHoveredMark = nullptr;
            }
        }
    }
}

void WWaveformViewer::mouseReleaseEvent(QMouseEvent* event) {
    const QPoint pressPos = m_mouseAnchor;

    // Finish an armed ETA-note gesture (concept section 6). If the press never
    // became a drag it was a click: open the editor. Otherwise the note was
    // already moved live, so just clean up.
    if (m_pPressedNote) {
        const NotePointer pNote = m_pPressedNote;
        const bool wasDragging = m_bDraggingNote;
        m_pPressedNote.reset();
        m_bDraggingNote = false;
        m_mouseAnchor = QPoint();
        setCursor(Qt::ArrowCursor);
        if (!wasDragging && event && event->button() == Qt::LeftButton) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            openNoteEditor(pNote, false, event->globalPosition().toPoint());
#else
            openNoteEditor(pNote, false, event->globalPos());
#endif
        }
        return;
    }

    // Finish moving or resizing a phrase. The phrase already followed the
    // cursor, so there is nothing left to apply.
    if (m_pPressedPhrase) {
        m_pPressedPhrase.reset();
        m_pressedPhraseZone = PhraseZone::None;
        m_bDraggingPhrase = false;
        m_mouseAnchor = QPoint();
        if (event) {
            updatePhraseHoverCursor(event->pos());
        } else {
            setPhraseCursor(Qt::ArrowCursor);
        }
        return;
    }

    if (m_bScratching) {
        m_pScratchPositionEnable->set(0.0);
        m_bScratching = false;
    }
    if (m_bBending) {
        m_pWheel->setParameter(0.5);
        m_bBending = false;
    }
    m_mouseAnchor = QPoint();

    // Set the cursor back to an arrow.
    setCursor(Qt::ArrowCursor);

    // In phrase edit mode a right-click without dragging on a phrase opens its
    // menu (type, delete), also while the deck is playing. A cue mark or an
    // ETA note under the cursor keeps its own menu.
    if (event && event->button() == Qt::RightButton && isPhraseEditingActive() &&
            !m_pCueMenuPopup->isVisible() &&
            (event->pos() - pressPos).manhattanLength() <= 2 &&
            (isPlaying() ||
                    (!m_pHoveredMark &&
                            !m_waveformWidget->getNoteLabelAtPoint(event->pos())))) {
        const PhraseHit hit = phraseAtPoint(event->pos());
        if (hit.pPhrase) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
            showPhraseMenu(hit.pPhrase, event->globalPosition().toPoint());
#else
            showPhraseMenu(hit.pPhrase, event->globalPos());
#endif
            return;
        }
    }

    // A right-click without dragging (so the pitch-bend above was a no-op) on the
    // standing waveform opens the note context menu (concept section 6: create a
    // note via right-click; existing notes also offer "edit" there).
    if (event && event->button() == Qt::RightButton && m_waveformWidget &&
            m_waveformWidget->getType() != WaveformWidgetType::Empty &&
            !isPlaying() && !m_pHoveredMark && !m_pCueMenuPopup->isVisible() &&
            (event->pos() - pressPos).manhattanLength() <= 2 &&
            m_waveformWidget->getTrackInfo() &&
            m_waveformWidget->getTrackSamples() > 0.0) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        showNoteContextMenu(event->pos(), event->globalPosition().toPoint());
#else
        showNoteContextMenu(event->pos(), event->globalPos());
#endif
    }
}

void WWaveformViewer::wheelEvent(QWheelEvent* event) {
    if (m_waveformWidget) {
        if (event->angleDelta().y() > 0) {
            onZoomChange(m_waveformWidget->getZoom() / 1.05);
        } else if (event->angleDelta().y() < 0) {
            onZoomChange(m_waveformWidget->getZoom() * 1.05);
        }
    }
}

void WWaveformViewer::dragEnterEvent(QDragEnterEvent* pEvent) {
    DragAndDropHelper::handleTrackDragEnterEvent(pEvent, m_group, m_pConfig);
}

void WWaveformViewer::dropEvent(QDropEvent* pEvent) {
    DragAndDropHelper::handleTrackDropEvent(pEvent, *this, m_group, m_pConfig);
}

bool WWaveformViewer::handleDragAndDropEventFromWindow(QEvent* pEvent) {
    return event(pEvent);
}

void WWaveformViewer::leaveEvent(QEvent*) {
    setPhraseCursor(Qt::ArrowCursor);
    if (m_pHoveredMark) {
        unhighlightMark(m_pHoveredMark);
        m_pHoveredMark = nullptr;
    }
}

void WWaveformViewer::slotTrackLoaded(TrackPointer track) {
    if (m_waveformWidget) {
        m_waveformWidget->setTrack(track);
    }
}

#ifdef __STEM__
void WWaveformViewer::slotSelectStem(mixxx::StemChannelSelection stemMask) {
    if (m_waveformWidget) {
        m_waveformWidget->selectStem(stemMask);
        update();
    }
}
#endif

void WWaveformViewer::slotTrackUnloaded(TrackPointer pOldTrack) {
    slotLoadingTrack(pOldTrack, TrackPointer());
}

void WWaveformViewer::slotLoadingTrack(TrackPointer pNewTrack, TrackPointer pOldTrack) {
    Q_UNUSED(pNewTrack);
    Q_UNUSED(pOldTrack);
    if (m_waveformWidget) {
        m_waveformWidget->setTrack(TrackPointer());
    }
}

void WWaveformViewer::onZoomChange(double zoom) {
    //qDebug() << "WaveformWidgetRenderer::onZoomChange" << this << zoom;
    setZoom(zoom);
    // notify back the factory to sync zoom if needed
    WaveformWidgetFactory::instance()->notifyZoomChange(this);
}

void WWaveformViewer::setZoom(double zoom) {
    //qDebug() << "WaveformWidgetRenderer::setZoom" << zoom;
    if (m_waveformWidget) {
        m_waveformWidget->setZoom(zoom);
    }

    // If multiple waveform widgets for the same group are created then it's
    // possible that this setZoom() is coming from another waveform with the
    // same group. That means that if we set the zoom control here, that
    // waveform will receive the update as a call to onZoomChange which will in
    // turn notify the WaveformWidgetFactory that zoom changed which will
    // infinite loop because we will receive another setZoom() from
    // WaveformWidgetFactory. To prevent this recursion, check for no-ops.
    if (m_pZoom->get() != zoom) {
        m_pZoom->set(zoom);
    }
}

void WWaveformViewer::setDisplayBeatGridAlpha(int alpha) {
    if (m_waveformWidget) {
        m_waveformWidget->setDisplayBeatGridAlpha(alpha);
    }
}

void WWaveformViewer::setPlayMarkerPosition(double position) {
    if (m_waveformWidget) {
        m_waveformWidget->setPlayMarkerPosition(position);
    }
}

void WWaveformViewer::setWaveformWidget(WaveformWidgetAbstract* waveformWidget) {
    if (m_waveformWidget) {
        QWidget* pWidget = m_waveformWidget->getWidget();
        disconnect(pWidget);
    }
    m_waveformWidget = waveformWidget;
    if (m_waveformWidget) {
        QWidget* pWidget = m_waveformWidget->getWidget();
        DEBUG_ASSERT(pWidget);
        connect(pWidget,
                &QWidget::destroyed,
                this,
                [this]() {
                    // The pointer must be considered as dangling!
                    m_waveformWidget = nullptr;
                });
        m_waveformWidget->getWidget()->setMouseTracking(true);
#ifdef MIXXX_USE_QOPENGL
        if (m_waveformWidget->getGLWidget()) {
            // The OpenGLWindow used to display the waveform widget interferes with the
            // normal Qt tooltip mechanism and uses it's own mechanism. We set the tooltip
            // of the waveform widget to the tooltip of its parent WWaveformViewer so the
            // OpenGLWindow will display it.
            m_waveformWidget->getGLWidget()->setToolTip(toolTip());

            // Tell the WGLWidget that this is its drag&drop target
            m_waveformWidget->getGLWidget()->setTrackDropTarget(this);
        }
#endif
        // Make connection to show "Passthrough" label on the waveform, except for
        // "Empty" waveform type
        if (m_waveformWidget->getType() == WaveformWidgetType::Empty) {
            return;
        }
        connect(this,
                &WWaveformViewer::passthroughChanged,
                this,
                [this](double value) {
                    m_waveformWidget->setPassThroughEnabled(value > 0);
                });
        // Make sure the label is shown after the waveform type was changed
        emit passthroughChanged(m_pPassthroughEnabled->toBool());
    }
}

CuePointer WWaveformViewer::getCuePointerFromCueMark(WaveformMarkPointer pMark) const {
    if (m_waveformWidget && pMark) {
        return m_waveformWidget->getCuePointerFromIndex(pMark->getHotCue());
    }
    return {};
}

void WWaveformViewer::highlightMark(WaveformMarkPointer pMark) {
    QColor highlightColor = Color::chooseContrastColor(pMark->fillColor(),
            m_dimBrightThreshold);
    pMark->setBaseColor(highlightColor, m_dimBrightThreshold);
}

void WWaveformViewer::unhighlightMark(WaveformMarkPointer pMark) {
    auto pCue = getCuePointerFromCueMark(pMark);
    if (pCue) {
        QColor originalColor = mixxx::RgbColor::toQColor(pCue->getColor());
        pMark->setBaseColor(originalColor, m_dimBrightThreshold);
    }
}

bool WWaveformViewer::isPlaying() const {
    return m_pPlayEnabled->toBool();
}

mixxx::audio::FramePos WWaveformViewer::framePosFromMouse(const QPoint& pos) const {
    if (!m_waveformWidget) {
        return {};
    }
    const double trackSamples = m_waveformWidget->getTrackSamples();
    if (trackSamples <= 0.0) {
        return {};
    }
    const int eventPosValue = m_waveformWidget->getOrientation() == Qt::Horizontal
            ? pos.x()
            : pos.y();
    // Inverse of WaveformWidgetRenderer::transformSamplePositionInRendererWorld:
    // pixel -> engine sample position of the displayed waveform.
    double samplePos = eventPosValue * 2.0 * m_waveformWidget->getAudioSamplePerPixel() +
            m_waveformWidget->getFirstDisplayedPosition() * trackSamples;
    samplePos = std::clamp(samplePos, 0.0, trackSamples);
    auto framePos = mixxx::audio::FramePos::fromEngineSamplePos(samplePos);

    // Snap to the nearest beat when quantize is enabled (concept section 6).
    return quantizedFramePos(framePos);
}

mixxx::audio::FramePos WWaveformViewer::quantizedFramePos(
        mixxx::audio::FramePos position) const {
    if (!position.isValid() || !m_waveformWidget ||
            !m_pQuantizeEnabled || !m_pQuantizeEnabled->toBool()) {
        return position;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return position;
    }
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (!pBeats) {
        return position;
    }
    const auto closest = pBeats->findClosestBeat(position);
    return closest.isValid() ? closest : position;
}

mixxx::audio::FramePos WWaveformViewer::rawFramePosFromMouse(const QPoint& pos) const {
    if (!m_waveformWidget) {
        return {};
    }
    const double trackSamples = m_waveformWidget->getTrackSamples();
    if (trackSamples <= 0.0) {
        return {};
    }
    // Same mapping as framePosFromMouse(), without clamping to the track: a
    // drag may leave the track and is limited by the phrase rules instead.
    const double samplePos = pos.x() * 2.0 * m_waveformWidget->getAudioSamplePerPixel() +
            m_waveformWidget->getFirstDisplayedPosition() * trackSamples;
    return mixxx::audio::FramePos::fromEngineSamplePos(samplePos);
}

double WWaveformViewer::pixelFromFramePos(mixxx::audio::FramePos position) const {
    // Inverse of rawFramePosFromMouse().
    const double trackSamples = m_waveformWidget->getTrackSamples();
    const double samplesPerPixel = 2.0 * m_waveformWidget->getAudioSamplePerPixel();
    if (samplesPerPixel <= 0.0) {
        return 0.0;
    }
    return (position.toEngineSamplePos() -
                   m_waveformWidget->getFirstDisplayedPosition() * trackSamples) /
            samplesPerPixel;
}

bool WWaveformViewer::arePhrasesShown() const {
    return m_pShowPhrases->toBool() &&
            m_waveformWidget &&
            m_waveformWidget->getType() != WaveformWidgetType::Empty &&
            m_waveformWidget->getOrientation() == Qt::Horizontal &&
            m_waveformWidget->getTrackInfo() &&
            m_waveformWidget->getTrackSamples() > 0.0;
}

bool WWaveformViewer::isPhraseEditingActive() const {
    return m_pEditPhrases->toBool() && arePhrasesShown();
}

WWaveformViewer::PhraseHit WWaveformViewer::phraseAtPoint(const QPoint& pos) const {
    const TrackPointer pTrack = m_waveformWidget ? m_waveformWidget->getTrackInfo() : TrackPointer();
    if (!pTrack) {
        return {};
    }
    const double x = pos.x();
    const QList<PhrasePointer> phrases = pTrack->getPhrases();
    for (const auto& pPhrase : phrases) {
        const double x0 = pixelFromFramePos(pPhrase->getStartPosition());
        const double x1 = pixelFromFramePos(pPhrase->getEndPosition());
        if (x < x0 || x >= x1) {
            continue;
        }
        // The resize zones lie inside the phrase, so at the border of two
        // adjoining phrases each side of the border resizes its own phrase.
        // On a very narrow phrase they shrink to leave a part that moves it.
        const double edge = std::min<double>(PhraseStyle::kEdgeGrabWidth, (x1 - x0) / 3.0);
        PhraseHit hit;
        hit.pPhrase = pPhrase;
        if (x < x0 + edge) {
            hit.zone = PhraseZone::StartEdge;
        } else if (x >= x1 - edge) {
            hit.zone = PhraseZone::EndEdge;
        } else {
            hit.zone = PhraseZone::Body;
        }
        return hit;
    }
    return {};
}

void WWaveformViewer::updatePhraseHoverCursor(const QPoint& pos) {
    PhraseZone zone = PhraseZone::None;
    if (isPhraseEditingActive()) {
        zone = phraseAtPoint(pos).zone;
    }
    setPhraseCursor(cursorForPhraseZone(zone));
}

void WWaveformViewer::setPhraseCursor(Qt::CursorShape shape) {
    if (shape == m_phraseCursor) {
        return;
    }
    m_phraseCursor = shape;
    const bool reset = shape == Qt::ArrowCursor;
    if (reset) {
        unsetCursor();
    } else {
        setCursor(shape);
    }
#ifdef MIXXX_USE_QOPENGL
    // The waveform is drawn into a window of its own that is embedded in this
    // widget. The pointer is over that window, which has its own cursor: what
    // is set on this widget never shows there. So set it on the window too.
    if (m_waveformWidget && m_waveformWidget->getGLWidget()) {
        if (QWindow* pWindow = m_waveformWidget->getGLWidget()->getOpenGLWindow()) {
            if (reset) {
                pWindow->unsetCursor();
            } else {
                pWindow->setCursor(shape);
            }
        }
    }
#endif
}

// static
Qt::CursorShape WWaveformViewer::cursorForPhraseZone(PhraseZone zone) {
    // The left-right double arrow only at the two ends of a phrase, where
    // dragging changes its length: it marks the edge that can be grabbed.
    // The middle moves the phrase when dragged but keeps the normal pointer;
    // a double arrow all over every phrase was too much.
    switch (zone) {
    case PhraseZone::StartEdge:
    case PhraseZone::EndEdge:
        return Qt::SizeHorCursor;
    default:
        return Qt::ArrowCursor;
    }
}

mixxx::audio::FrameDiff_t WWaveformViewer::minPhraseLengthFrames(
        const TrackPointer& pTrack, mixxx::audio::FramePos position) const {
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    if (pBeats && position.isValid()) {
        const mixxx::audio::FramePos nextBeat =
                pBeats->findNBeatsFromPosition(position, 1.0);
        if (nextBeat.isValid() && nextBeat > position) {
            return nextBeat - position;
        }
    }
    return pTrack->getSampleRate().value() * 0.5;
}

void WWaveformViewer::createPhraseAt(const QPoint& widgetPos) {
    if (!m_waveformWidget) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }
    // Not clamped to the start of the track: a phrase may begin in front of
    // it (the beatgrid continues there), PhraseLayout sets the limit.
    const mixxx::audio::FramePos clicked = rawFramePosFromMouse(widgetPos);
    if (!clicked.isValid()) {
        return;
    }
    const auto trackEnd = mixxx::audio::FramePos::fromEngineSamplePos(
            m_waveformWidget->getTrackSamples());
    QList<PhrasePointer> phrases = pTrack->getPhrases();
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    mixxx::PhraseLayout::Range range;
    if (pBeats) {
        // On the beats, whether quantize is on or not: a phrase is a whole
        // number of beats long. 32 of them, or as many as fit in front of the
        // next phrase and the end of the track.
        range = mixxx::PhraseLayout::placeNewOnBeats(
                phrases, pBeats, clicked, mixxx::kDefaultPhraseBeats, trackEnd);
    } else {
        // Without a beatgrid "32 beats" has no meaning; 16 s is 32 beats at
        // 120 BPM. Shortened if the next phrase or the end of the track is
        // closer.
        const mixxx::audio::FramePos desiredEnd = mixxx::phraseDefaultEnd(
                pBeats, clicked, pTrack->getSampleRate().value() * 16.0);
        range = mixxx::PhraseLayout::placeNew(phrases,
                clicked,
                desiredEnd,
                trackEnd,
                minPhraseLengthFrames(pTrack, clicked));
    }
    if (!range.isValid()) {
        return; // no room
    }
    // No menu: the phrase gets its type by rule (the type chosen last, a
    // groove after a drop, an intro for the first one after a start) and is
    // there at once. If the type is not right, it is changed afterwards.
    const mixxx::PhraseType type = mixxx::phraseTypeForNewPhrase(s_lastPhraseType);
    s_lastPhraseType = type;
    phrases.append(PhrasePointer(new Phrase(type, range.start, range.end)));
    pTrack->setPhrases(phrases);
}

void WWaveformViewer::dragPressedPhraseTo(const QPoint& widgetPos) {
    if (!m_waveformWidget || !m_pPressedPhrase) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    const mixxx::audio::FramePos mousePos = rawFramePosFromMouse(widgetPos);
    if (!pTrack || !mousePos.isValid()) {
        return;
    }
    const QList<PhrasePointer> phrases = pTrack->getPhrases();
    if (!phrases.contains(m_pPressedPhrase)) {
        return; // deleted meanwhile, e.g. the track was reloaded
    }
    const auto trackEnd = mixxx::audio::FramePos::fromEngineSamplePos(
            m_waveformWidget->getTrackSamples());
    const Phrase& phrase = *m_pPressedPhrase;

    // With a beatgrid the dragged edge (or, when moving, the start) goes to
    // the closest beat, whether quantize is on or not, and the phrase stops
    // at its neighbours on a beat as well: it stays a whole number of beats
    // long. Without a beatgrid it follows the pointer freely.
    const mixxx::BeatsPointer pBeats = pTrack->getBeats();
    mixxx::PhraseLayout::Range range;
    switch (m_pressedPhraseZone) {
    case PhraseZone::Body:
        range = pBeats
                ? mixxx::PhraseLayout::moveOnBeats(phrases,
                          pBeats,
                          phrase,
                          mousePos - m_phraseGrabOffset,
                          trackEnd)
                : mixxx::PhraseLayout::move(phrases,
                          phrase,
                          mousePos - m_phraseGrabOffset,
                          trackEnd);
        break;
    case PhraseZone::StartEdge:
        range = pBeats
                ? mixxx::PhraseLayout::resizeStartOnBeats(
                          phrases, pBeats, phrase, mousePos, trackEnd)
                : mixxx::PhraseLayout::resizeStart(phrases,
                          phrase,
                          mousePos,
                          trackEnd,
                          minPhraseLengthFrames(pTrack, phrase.getStartPosition()));
        break;
    case PhraseZone::EndEdge:
        range = pBeats
                ? mixxx::PhraseLayout::resizeEndOnBeats(
                          phrases, pBeats, phrase, mousePos, trackEnd)
                : mixxx::PhraseLayout::resizeEnd(phrases,
                          phrase,
                          mousePos,
                          trackEnd,
                          minPhraseLengthFrames(pTrack, phrase.getStartPosition()));
        break;
    default:
        return;
    }
    // The phrase is connected to the track, so this marks the track dirty and
    // the waveforms pick the new range up in their next frame.
    m_pPressedPhrase->setRange(range.start, range.end);
}

void WWaveformViewer::showPhraseMenu(
        const PhrasePointer& pPhrase, const QPoint& globalPos) {
    if (!m_waveformWidget || !pPhrase) {
        return;
    }
    // Keep the track alive and independent of the widget: the menu runs its
    // own event loop, during which the deck may load another track.
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }

    QMenu menu(this);
    QHash<QAction*, mixxx::PhraseType> typeActions;
    for (const mixxx::PhraseType type : mixxx::allPhraseTypes()) {
        QPixmap swatch(12, 12);
        swatch.fill(PhraseStyle::color(type));
        QAction* pAction = menu.addAction(QIcon(swatch), mixxx::phraseTypeName(type));
        if (type == pPhrase->getType()) {
            QFont font = pAction->font();
            font.setBold(true);
            pAction->setFont(font);
        }
        typeActions.insert(pAction, type);
    }
    menu.addSeparator();
    QAction* pDelete = menu.addAction(tr("Delete phrase"));

    QAction* pChosen = menu.exec(globalPos);

    if (pChosen && typeActions.contains(pChosen)) {
        const mixxx::PhraseType type = typeActions.value(pChosen);
        pPhrase->setType(type);
        // The type chosen here is the one the next new phrase starts from.
        s_lastPhraseType = type;
    } else if (pChosen && pChosen == pDelete) {
        QList<PhrasePointer> phrases = pTrack->getPhrases();
        if (phrases.removeAll(pPhrase) > 0) {
            pTrack->setPhrases(phrases);
        }
    }
}

void WWaveformViewer::createNoteAt(const QPoint& widgetPos, const QPoint& globalPos) {
    if (!m_waveformWidget) {
        return;
    }
    // Authoring is unavailable while the notes display is switched off entirely
    // (concept section 9 master switch); nothing would be visible.
    if (!WaveformWidgetFactory::instance()->getEtaNotesEnabled()) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }
    const mixxx::audio::FramePos position = framePosFromMouse(widgetPos);
    if (!position.isValid()) {
        return;
    }
    auto pNote = NotePointer(new Note(position, QString(), TrackId()));
    QList<NotePointer> notes = pTrack->getNotes();
    notes.append(pNote);
    pTrack->setNotes(notes);
    openNoteEditor(pNote, /*isNew=*/true, globalPos);
}

void WWaveformViewer::openNoteEditor(
        const NotePointer& pNote, bool isNew, const QPoint& globalPos) {
    if (!m_waveformWidget || !pNote) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }

    // Collect the tracks loaded on the *other* decks for the reference dropdown
    // (concept section 8). Decks without a track are skipped.
    QList<WNoteMenuPopup::DeckTrackInfo> otherDeckTracks;
    if (m_pPlayerManager) {
        const int numDecks = m_pPlayerManager->numberOfDecks();
        for (int i = 0; i < numDecks; ++i) {
            const QString group = PlayerManager::groupForDeck(i);
            if (group == m_group) {
                continue;
            }
            BaseTrackPlayer* pPlayer = m_pPlayerManager->getDeckBase(i);
            if (!pPlayer) {
                continue;
            }
            const TrackPointer pDeckTrack = pPlayer->getLoadedTrack();
            if (!pDeckTrack || !pDeckTrack->getId().isValid()) {
                continue;
            }
            QString desc = pDeckTrack->getTitle().trimmed();
            if (desc.isEmpty()) {
                desc = tr("(untitled)");
            }
            const QString artist = pDeckTrack->getArtist().trimmed();
            if (!artist.isEmpty()) {
                desc += QStringLiteral(" - ") + artist;
            }
            WNoteMenuPopup::DeckTrackInfo info;
            info.deckNumber = i + 1;
            info.trackId = pDeckTrack->getId();
            info.label = tr("Deck %1: %2").arg(QString::number(i + 1), desc);
            otherDeckTracks.append(info);
        }
    }

    m_pNoteMenuPopup->setNote(pTrack, pNote, isNew, otherDeckTracks);
    m_pNoteMenuPopup->popup(globalPos);
}

void WWaveformViewer::showNoteContextMenu(
        const QPoint& widgetPos, const QPoint& globalPos) {
    if (!m_waveformWidget) {
        return;
    }
    if (!WaveformWidgetFactory::instance()->getEtaNotesEnabled()) {
        return;
    }
    NotePointer pNote = m_waveformWidget->getNoteLabelAtPoint(widgetPos);
    QMenu menu(this);
    if (pNote) {
        QAction* pEdit = menu.addAction(tr("Edit ETA note"));
        if (menu.exec(globalPos) == pEdit) {
            openNoteEditor(pNote, false, globalPos);
        }
    } else {
        QAction* pAdd = menu.addAction(tr("Add ETA note here"));
        if (menu.exec(globalPos) == pAdd) {
            createNoteAt(widgetPos, globalPos);
        }
    }
}

void WWaveformViewer::slotRemoveNote(NotePointer pNote) {
    if (!m_waveformWidget || !pNote) {
        return;
    }
    const TrackPointer pTrack = m_waveformWidget->getTrackInfo();
    if (!pTrack) {
        return;
    }
    QList<NotePointer> notes = pTrack->getNotes();
    if (notes.removeAll(pNote) > 0) {
        pTrack->setNotes(notes);
    }
}
