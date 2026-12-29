#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QList>
#include <QPointer>
#include <QTimer>

#include "preferences/usersettings.h"
#include "track/cue.h"
#include "track/phrase.h"
#include "track/track_decl.h"
#include "waveform/phrasealignmentsnapshot.h"
#include "widget/wwidget.h"

class QDomNode;
class SkinContext;
class WWaveformViewer;

/// A narrow strip that shows the phrases of all decks at once (see
/// src/track/phrase.h): one row per deck that has a track, stacked, each with
/// the phrases of its track as blocks in the colour of their type.
///
/// The play marker is a fixed line, as on the scrolling waveforms; the blocks
/// move past it. It stands exactly below the play marker of the waveforms
/// above, wherever the skin puts them (the controls beside the waveforms can
/// be folded out, which moves them), see referenceNowX(). The scale is in
/// real time: every second of playing time is the same number of pixels wide
/// (a setting), at the current tempo of each deck. A block is as wide as its
/// phrase takes to play right now. How much of the tracks fits on the strip
/// follows from that width; it does not always show everything. Edges of
/// blocks in different rows that sit above each other are reached at the same
/// moment, whatever the tempos of the tracks.
///
/// The view can be changed with the mouse:
///  - The wheel zooms, around the play marker: up shows less time, larger,
///    as on the waveforms. The width of a second is stored as the setting at
///    once. Between kMinVisibleSeconds and kMaxVisibleSeconds stay in view.
///  - The play marker can be moved sideways, to see more of what comes or of
///    what has been: by dragging the bar along the bottom of the strip (its
///    grip sits below the marker), or by dragging anywhere with the wheel
///    pressed. A double click on the bar, or with the wheel, puts it back
///    below the marker of the waveforms. The move is not stored.
///
/// Phrases that take part in a coincidence - the end of a phrase on one deck
/// falls on the start of a phrase on another, in time - get a pulsing, glowing
/// frame.
///
/// The mouse on the strip:
///  - A click on a block makes its deck jump to the start of that phrase, like
///    a jump to a hotcue (`phrase_goto`, see PhraseControl).
///  - Dragging a row sideways moves its deck along, like dragging a scrolling
///    waveform does, only much faster: the strip shows minutes.
///  - Ctrl + click lines two phrases up: the first click picks a phrase on one
///    deck, the second a phrase on another deck. The deck of the second click
///    is moved at once so that its phrase starts at the moment the first
///    phrase ends (`phrase_align`, see PhraseControl), and starts playing if
///    the other deck is. Programme steps that would fire on the way are
///    removed (PhraseProgramSteps::removeForAlign()). Letting go of Ctrl in
///    between drops the pick; while Ctrl is held the block under the pointer
///    glows, and the picked block blinks.
///  - Shift + click programmes a step (see engine/phraseprogram.h): the first
///    click picks the phrase whose end triggers it, the second the phrase
///    whose start is jumped to. Letting go of Shift in between drops the
///    half-made step. While Shift is held the block under the pointer glows.
///  - A right click on a block chooses its phrase as the one to recommend
///    something for (RecommendationService), or ends that.
///  - Shift + right click on a block removes a step, see
///    PhraseProgramSteps::removeOneAt(). Ctrl + Shift + right click anywhere
///    removes them all.
///
/// Programme steps are shown as pennants with the number of the step: a black
/// one at the right end of the phrase that triggers it, pointing out of the
/// block, and a white one at the left end of the phrase that is jumped to,
/// pointing into it. The two phrases of the step that fires next pulse in
/// their fill colour.
///
/// The hotcues the deck works with at the moment - its own or the reference
/// hotcues, see ReferenceHotcues - are squares in their colour with their
/// number, at the top of the row. Their left edge is where the hotcue is. A
/// loop is a ring with an arrow instead. They lie on top of the blocks, below
/// the pennants; PhraseTimelineMarkers says where each goes if they get in each
/// other's way. The names of the phrases make room for them if they can. Both
/// whether they are shown and their least size are settings.
///
/// To the mouse the hotcues are not there, so that short phrases can still be
/// hit - except for Ctrl + click: that lines two hotcues of different decks up
/// just like two phrases, but one on top of the other, and also if the first
/// has been passed already (`hotcue_align`, see PhraseControl). The hotcue that
/// was picked first blinks. A hotcue and a phrase cannot be combined: while one
/// is picked, clicks on the other kind do nothing.
///
/// A white frame marks the part of a track the recommendations refer to (see
/// PhraseMatchMarks): dashed for the candidate that is selected in the list,
/// solid once it has been loaded. A pink frame marks the phrase the user has
/// chosen.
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

    /// Sees the mouse events of the whole application while the top edge or
    /// a row is being dragged, see beginResize().
    bool eventFilter(QObject* pObject, QEvent* pEvent) override;

    void setup(const QDomNode& node, const SkinContext& context);

  signals:
    void phraseChosen(const QString& group, const PhrasePointer& pPhrase);

  protected:
    void paintEvent(QPaintEvent* pEvent) override;
    void showEvent(QShowEvent* pEvent) override;
    void hideEvent(QHideEvent* pEvent) override;
    void mousePressEvent(QMouseEvent* pEvent) override;
    void mouseMoveEvent(QMouseEvent* pEvent) override;
    void mouseReleaseEvent(QMouseEvent* pEvent) override;
    void mouseDoubleClickEvent(QMouseEvent* pEvent) override;
    void wheelEvent(QWheelEvent* pEvent) override;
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
        /// x of the play marker of the waveforms, where nowX returns to.
        qreal referenceX{0.0};
        qreal secondWidth{0.0};
        qreal rowHeight{0.0};
        qreal top{0.0};
        /// Top of the bar along the bottom that moves the play marker.
        qreal barTop{0.0};
        int rowCount{0};

        qreal xOfSecond(double secondsFromNow) const {
            return nowX + secondsFromNow * secondWidth;
        }
        qreal yOfRow(int row) const;
    };
    Layout computeLayout(const PhraseAlignmentSnapshot::Snapshot& snapshot) const;

    /// What is under a point of the strip.
    struct Hit {
        /// The deck of the row; empty outside of the rows.
        QString group;
        TrackPointer pTrack;
        /// Null between phrases.
        PhrasePointer pPhrase;
        /// The hotcue that is drawn there, if any and if no pennant covers it.
        CuePointer pHotcue;
        /// Frames of the track a pixel stands for, at the tempo of the deck.
        double framesPerPixel{0.0};
    };
    Hit hitTest(const QPointF& pos) const;

    /// A hotcue as it is drawn.
    struct HotcueBox {
        CuePointer pCue;
        QRectF rect;
    };
    /// The hotcues of a row from left to right, also those that are not in
    /// view. Empty if they are switched off.
    QList<HotcueBox> hotcueBoxes(const PhraseAlignmentSnapshot::DeckState& deckState,
            const Layout& layout,
            qreal y) const;

    /// The numbered flags of the programme steps on a block.
    struct Pennant {
        QRectF rect;
        QString text;
        bool trigger{false};
    };
    struct Pennants {
        QList<Pennant> list;
        /// What they leave free of the block.
        qreal left{0.0};
        qreal right{0.0};
    };
    /// `withPending`: with the one of a half-made step.
    Pennants pennantsOf(
            const PhrasePointer& pPhrase, const QRectF& block, bool withPending) const;

    /// Where the play marker of the waveforms is, in the coordinates of the
    /// strip; the middle of the plot if there is no waveform to go by.
    qreal referenceNowX(qreal plotLeft, qreal plotRight) const;

    /// Takes the height from the settings.
    void applyHeight();

    /// Zooms by `notches` turns of the wheel, positive to show less time.
    void zoomBy(double notches);

    /// Whether `pos` is on the bar along the bottom that moves the marker.
    bool isOnPanBar(const QPointF& pos) const;
    // Moving the play marker sideways, by the bar or with the wheel pressed.
    void beginPan(int globalX, Qt::MouseButton button);
    void panTo(int globalX);
    void endPan();
    /// Puts the play marker back below that of the waveforms.
    void resetPan();

    /// Whether `pos` is on the top edge, which resizes the strip when dragged.
    bool isOnResizeEdge(const QPointF& pos) const;
    void beginResize(int globalY);
    void resizeTo(int globalY);
    void endResize();

    // Dragging a row: the deck follows the pointer. It is moved the way the
    // scrolling waveforms do it, with the controls for scratching by mouse.
    void beginScrub(int globalX);
    void scrubTo(int globalX);
    void endScrub();
    /// Tells the engine where the pointer has dragged the deck to.
    void passOnScrubValue();
    /// After a drag: hands the deck back once it has arrived where the
    /// pointer let go. Called with every refresh.
    void settleScrub();
    /// Stops moving the deck of the last drag for good.
    void releaseScrub();

    void handleLeftClick(const Hit& hit, Qt::KeyboardModifiers modifiers);
    /// The second Ctrl + click: lines the deck of `hit` up against the phrase
    /// picked by the first.
    void alignToPending(const Hit& hit);
    /// The same for the hotcue of `hit` and the hotcue picked by the first.
    void alignHotcueToPending(const Hit& hit);
    void pickForAlign(const Hit& hit, bool isHotcue);
    void dropPendingTrigger();
    void dropPendingAlign();
    void handleRightClick(const Hit& hit, Qt::KeyboardModifiers modifiers);

    UserSettingsPointer m_pConfig;
    QTimer m_refreshTimer;

    // A left press that may become a click or a drag.
    bool m_bPressed{false};
    Hit m_pressed;
    int m_pressGlobalX{0};
    bool m_bScrubbing{false};
    /// The deck that is being dragged, or was until a moment ago and is still
    /// being brought to the place the pointer let go at.
    QString m_scrubGroup;
    double m_scrubSamplesPerPixel{0.0};
    /// The value of the scratch position control at the start of the drag.
    double m_scrubStartValue{0.0};
    double m_scrubValue{0.0};
    // The first movement of a drag is held back for a moment, see
    // passOnScrubValue().
    QElapsedTimer m_scrubLatchTimer;
    qint64 m_scrubLatchMs{0};
    // Settling after the drag, see settleScrub().
    int m_scrubSettleTicks{0};
    int m_scrubStillTicks{0};
    mixxx::audio::FramePos m_scrubLastPosition;

    // Programming a step: the phrase picked as trigger while the target has
    // not been picked yet.
    QString m_pendingGroup;
    TrackWeakPointer m_pPendingTrack;
    PhrasePointer m_pPendingTrigger;

    // Lining two phrases up: the phrase picked first, whose end the phrase
    // picked next is going to start at. Or two hotcues: the hotcue picked
    // first. Never both.
    QString m_alignGroup;
    TrackWeakPointer m_pAlignTrack;
    PhrasePointer m_pAlignEnd;
    CuePointer m_pAlignHotcue;

    // Where the pointer is, for the glow under it while Shift or Ctrl is held.
    bool m_bHovered{false};
    QPointF m_hoverPos;
    bool m_bShiftHeld{false};
    bool m_bCtrlHeld{false};
    // Dragging the top edge: the height and the pointer position (global y)
    // at the press.
    bool m_bResizing{false};
    int m_resizeStartHeight{0};
    int m_resizeStartGlobalY{0};

    /// How far the play marker has been moved from below that of the
    /// waveforms, in pixels.
    qreal m_nowOffset{0.0};
    // Moving the marker: the button that does it, and the pointer position
    // (global x) and the offset at the press.
    bool m_bPanning{false};
    Qt::MouseButton m_panButton{Qt::NoButton};
    int m_panStartGlobalX{0};
    qreal m_panStartOffset{0.0};

    /// The waveforms whose play marker the strip lines up with. Looked up
    /// once, and again when one of them is gone.
    mutable QList<QPointer<WWaveformViewer>> m_waveformViewers;
    QColor m_backgroundColor;
    QColor m_nowColor;
    QColor m_textColor;
};
