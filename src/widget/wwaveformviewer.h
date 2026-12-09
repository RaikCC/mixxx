#pragma once

#include "audio/frame.h"
#include "track/note.h"
#include "track/phrase.h"
#include "track/track_decl.h"
#include "util/parented_ptr.h"
#include "waveform/renderers/waveformmark.h"
#include "widget/trackdroptarget.h"
#include "widget/wwidget.h"

class ControlProxy;
class PlayerManager;
class WaveformWidgetAbstract;
class WCueMenuPopup;
class WNoteMenuPopup;
class QDomNode;
class SkinContext;

class WWaveformViewer : public WWidget, public TrackDropTarget {
    Q_OBJECT
  public:
    WWaveformViewer(
            const QString& group,
            UserSettingsPointer pConfig,
            PlayerManager* pPlayerManager = nullptr,
            QWidget* parent = nullptr);
    ~WWaveformViewer() override;

    const QString& getGroup() const {
        return m_group;
    }
    void setup(const QDomNode& node, const SkinContext& context);

    bool handleDragAndDropEventFromWindow(QEvent* pEvent) override;

    void dragEnterEvent(QDragEnterEvent *event) override;
    void dropEvent(QDropEvent *event) override;

    void mousePressEvent(QMouseEvent * /*unused*/) override;
    void mouseDoubleClickEvent(QMouseEvent* /*unused*/) override;
    void mouseMoveEvent(QMouseEvent * /*unused*/) override;
    void mouseReleaseEvent(QMouseEvent * /*unused*/) override;
    void leaveEvent(QEvent* /*unused*/) override;

  signals:
    void trackDropped(const QString& filename, const QString& group) override;
    void cloneDeck(const QString& sourceGroup, const QString& targetGroup) override;
    void passthroughChanged(double value);

  public slots:
    void slotTrackLoaded(TrackPointer track);
    void slotTrackUnloaded(TrackPointer pOldTrack);
    void slotLoadingTrack(TrackPointer pNewTrack, TrackPointer pOldTrack);
#ifdef __STEM__
    void slotSelectStem(mixxx::StemChannelSelection stemMask);
#endif

  protected:
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent *event) override;
    void wheelEvent(QWheelEvent *event) override;

  private slots:
    void onZoomChange(double zoom);
    // The note editor asks us to remove a note (user deleted it, or discarded a
    // new empty one); we rewrite the track's note list.
    void slotRemoveNote(NotePointer pNote);

  private:
    void setWaveformWidget(WaveformWidgetAbstract* waveformWidget);
    WaveformWidgetAbstract* getWaveformWidget() {
        return m_waveformWidget;
    }
    //direct access to let factory sync/set default zoom
    void setZoom(double zoom);
    void setDisplayBeatGridAlpha(int alpha);
    void setPlayMarkerPosition(double position);

  private:
    const QString m_group;
    UserSettingsPointer m_pConfig;
    int m_zoomZoneWidth;
    ControlProxy* m_pZoom;
    ControlProxy* m_pScratchPositionEnable;
    ControlProxy* m_pScratchPosition;
    ControlProxy* m_pWheel;
    ControlProxy* m_pPlayEnabled;
    parented_ptr<ControlProxy> m_pPassthroughEnabled;
    bool m_bScratching;
    bool m_bBending;
    QPoint m_mouseAnchor;
    parented_ptr<WCueMenuPopup> m_pCueMenuPopup;
    parented_ptr<WNoteMenuPopup> m_pNoteMenuPopup;
    PlayerManager* m_pPlayerManager;
    ControlProxy* m_pQuantizeEnabled;
    WaveformMarkPointer m_pHoveredMark;

    // ETA Notes drag-to-move (phase 2c-v2). A left press on a standing note's
    // label arms this gesture: dragging past a threshold moves the note (live,
    // quantized like authoring); a click without dragging opens the editor on
    // release. Null while no note interaction is in progress.
    NotePointer m_pPressedNote;
    bool m_bDraggingNote{false};

    // Phrases (src/track/phrase.h). Both switches are global: they apply to
    // the waveforms of all decks. While the edit mode is on, the mouse only
    // edits phrases on the waveform: a double click places a phrase (instead
    // of an ETA note), dragging a phrase moves it - anywhere on it, over its
    // whole height - and dragging one of its two ends resizes it. The mouse
    // no longer scratches or bends the track, so a slip of the hand cannot
    // move it.
    enum class PhraseZone {
        None,
        Body, // moves the phrase
        StartEdge,
        EndEdge,
    };
    struct PhraseHit {
        PhrasePointer pPhrase;
        PhraseZone zone{PhraseZone::None};
    };
    ControlProxy* m_pShowPhrases;
    ControlProxy* m_pEditPhrases;
    // Pre-align: Ctrl + click on a phrase, with or without edit mode. The
    // deck seeks so that this phrase starts together with the next phrase
    // change on the other deck (see PhraseControl).
    ControlProxy* m_pPhrasePreAlign;
    // The phrase a left press grabbed and where. Null while no phrase is
    // being moved or resized.
    PhrasePointer m_pPressedPhrase;
    PhraseZone m_pressedPhraseZone{PhraseZone::None};
    bool m_bDraggingPhrase{false};
    // Distance from the start of the phrase to the point it was grabbed at,
    // so the phrase does not jump under the cursor.
    mixxx::audio::FrameDiff_t m_phraseGrabOffset{0};
    static mixxx::PhraseType s_lastPhraseType;
    Qt::CursorShape m_phraseCursor{Qt::ArrowCursor};

    WaveformWidgetAbstract* m_waveformWidget;

    int m_dimBrightThreshold;

    friend class WaveformWidgetFactory;

    CuePointer getCuePointerFromCueMark(WaveformMarkPointer pMark) const;
    void highlightMark(WaveformMarkPointer pMark);
    void unhighlightMark(WaveformMarkPointer pMark);
    bool isPlaying() const;

    // ETA Notes editing (phase 2c). Maps a mouse position to a track position
    // (quantized to the nearest beat when the deck's quantize is on), creates a
    // note there and opens the editor, or opens the editor for an existing note.
    mixxx::audio::FramePos framePosFromMouse(const QPoint& pos) const;
    void createNoteAt(const QPoint& widgetPos, const QPoint& globalPos);
    void openNoteEditor(const NotePointer& pNote, bool isNew, const QPoint& globalPos);
    void showNoteContextMenu(const QPoint& widgetPos, const QPoint& globalPos);

    // Phrase editing.
    bool arePhrasesShown() const;
    bool isPhraseEditingActive() const;
    // Mouse position -> track position, neither clamped nor quantized.
    mixxx::audio::FramePos rawFramePosFromMouse(const QPoint& pos) const;
    // Snaps to the closest beat if the deck's quantize is on.
    mixxx::audio::FramePos quantizedFramePos(mixxx::audio::FramePos position) const;
    double pixelFromFramePos(mixxx::audio::FramePos position) const;
    PhraseHit phraseAtPoint(const QPoint& pos) const;
    // The shortest a phrase at `position` may get: one beat, or half a
    // second if the track has no beatgrid.
    mixxx::audio::FrameDiff_t minPhraseLengthFrames(
            const TrackPointer& pTrack, mixxx::audio::FramePos position) const;
    void createPhraseAt(const QPoint& widgetPos);
    void dragPressedPhraseTo(const QPoint& widgetPos);
    // The menu of an existing phrase: the 14 types and "Delete".
    void showPhraseMenu(const PhrasePointer& pPhrase, const QPoint& globalPos);
    // Sets the move or resize cursor while hovering a phrase in edit mode.
    void updatePhraseHoverCursor(const QPoint& pos);
    static Qt::CursorShape cursorForPhraseZone(PhraseZone zone);
    // Shows `shape` over the waveform; Qt::ArrowCursor restores the normal
    // pointer. Also sets it on the embedded OpenGL window (see the .cpp).
    void setPhraseCursor(Qt::CursorShape shape);
};
