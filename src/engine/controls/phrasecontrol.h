#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <array>
#include <atomic>
#include <memory>

#include "control/controlvalue.h"
#include "engine/controls/enginecontrol.h"
#include "engine/programjumploop.h"
#include "preferences/usersettings.h"
#include "track/phrase.h"

class ControlObject;
class ControlProxy;

/// Deck controls that act on the phrases of the loaded track (see
/// src/track/phrase.h) and involve seeking. Looping a phrase is part of
/// LoopingControl (`phrase_loop`), which owns everything about loops.
class PhraseControl : public EngineControl {
    Q_OBJECT
  public:
    PhraseControl(const QString& group, UserSettingsPointer pConfig);
    ~PhraseControl() override;

    /// One step of the phrase snap, normally driven by a timer while the snap
    /// mode is on. Public so tests can step it themselves. `nowMs` is a
    /// monotonic time in milliseconds.
    void updateSnap(qint64 nowMs);

    /// How close, in seconds, a phrase start has to come to a phrase end of
    /// another deck to be pulled onto it.
    void setSnapWindowSeconds(double seconds) {
        m_snapWindowSeconds = seconds;
    }

    // What PhraseProgram needs from a deck (see engine/phraseprogram.h).
    // Engine thread, between two audio callbacks.

    /// Where the deck is and how it moves.
    struct ProgramTransport {
        /// False without a track.
        bool valid{false};
        /// The position the next buffer starts at, in frames.
        double position{0.0};
        /// How many frames of the track a second of real time took in the
        /// last buffer, tempo and jog wheel included. 0 if it stood still,
        /// negative in reverse.
        double framesPerSecond{0.0};
        /// The same for a deck that plays at its tempo setting: what it will
        /// do once started.
        double idleFramesPerSecond{0.0};
        bool playing{false};
        /// Also as soon as a scratch control is switched on, before the
        /// engine has processed a buffer with it.
        bool scratching{false};
        bool reverse{false};
        /// A loop is active, from `loopStart` to `loopEnd` - on the deck or
        /// somewhere else in the track.
        bool loopEnabled{false};
        double loopStart{0.0};
        double loopEnd{0.0};
        /// Changes with every jump. Not with the small corrections that
        /// line up beats, nor when slip mode puts the deck where it would
        /// have played to anyway.
        quint32 seekSerial{0};
        /// Where a jump put the deck last, while the deck is still close to
        /// that place; invalid (NaN) otherwise. See isInQuietZone().
        double quietFrom{0.0};
        double quietLength{0.0};

        /// Whether `point` lies shortly behind the place a jump put the deck.
        /// Then the deck has not really played up to that point.
        bool isInQuietZone(double point) const {
            return quietFrom <= position && point > quietFrom &&
                    point <= quietFrom + quietLength;
        }

        /// Whether the active loop keeps the deck from playing over `point`:
        /// it has the deck, or will catch it before.
        bool isHeldByLoop(double from, double point) const {
            return loopEnabled &&
                    !ProgramJumpLoop::reachesTrigger(from, point, loopStart, loopEnd);
        }
    };
    ProgramTransport programTransport(double engineSampleRate);
    /// Jumps exactly to `position` (in frames) and starts the deck if it is
    /// not playing, without lining anything up. `position` is a moment off
    /// the `target` the jump is about; what becomes of an active loop depends
    /// on the target.
    void programJump(double position, double target);
    /// The same for a deck that stands still, and it stays silent until it
    /// has played up to the target `audibleFrom`, a moment behind `position`.
    void programStartMuted(double position, double audibleFrom);
    /// Arms a single seamless jump: when the deck, playing forward, reaches
    /// `trigger`, it continues at `target` like at the end of a loop. Not
    /// taken while the deck is in a loop.
    void programArmJump(double trigger, double target);
    void programDisarmJump();
    /// True once after the armed jump was taken.
    bool programTakeJumpTaken();
    /// Makes isInQuietZone() true for points shortly behind `position`, as
    /// if the deck had jumped there.
    void programSetQuietZone(double position);
    /// The positions this deck may be made to jump to soon. They are kept
    /// ready in the read cache like hotcues are; a jump to a place that is
    /// not in the cache is followed by a moment of silence.
    static constexpr int kMaxProgramTargets = 4;
    void programSetTargets(const double* pPositions, int count);

    /// Carries out the last alignment that was asked for, if any. Engine
    /// thread, before the decks are processed.
    void processAlignRequest();

    void hintReader(gsl::not_null<HintVector*> pHintList) override;

    void process(const double rate,
            mixxx::audio::FramePos currentPosition,
            const std::size_t bufferSize) override;
    void notifySeek(mixxx::audio::FramePos position) override;
    void trackLoaded(TrackPointer pNewTrack) override;

  private slots:
    /// `phrase_prealign`: set to an engine sample position inside a phrase of
    /// this deck. The deck seeks so that this phrase starts at the moment the
    /// arrangement of the other deck changes next, i.e. when the phrase
    /// playing there ends or the next one starts.
    ///
    /// The distance is measured in time at the current speed of each deck, so
    /// it also works across different tempos (see phrasePreAlignPosition()).
    ///
    /// "The other deck" is the one a press on sync would follow. If it is
    /// playing and this deck is not, this deck starts playing as well:
    /// lining up against a moving deck only holds while both are moving.
    void slotPreAlign(double enginePosition);

    /// `phrase_goto`: set to an engine sample position inside a phrase of this
    /// deck. The deck jumps to the start of that phrase, exactly like a jump
    /// to a hotcue at that position: whether it is playing or not, and with
    /// quantize the jump keeps the beats in phase as every quantized seek of
    /// a playing deck does.
    void slotGoto(double enginePosition);

    /// `phrase_align`: set to an engine sample position of this deck, usually
    /// the start of one of its phrases. The deck seeks so that it reaches that
    /// position at the moment the deck `phrase_align_deck` (its number, from
    /// 1) reaches its position `phrase_align_end` (engine samples), usually
    /// the end of one of its phrases. Both have to be set before.
    ///
    /// The general form of `phrase_prealign`, which always takes the next
    /// phrase change of the deck sync would follow: here both ends of the
    /// alignment are picked. Measured in time like there, without sync; if
    /// the other deck is playing and this one is not, this one is started.
    /// Nothing happens if the other deck has passed its position already.
    void slotAlign(double enginePosition);

    /// `hotcue_align`: the same for two hotcues, with the same two controls set
    /// before. Here it does not matter whether the other deck has passed its
    /// hotcue: then this deck goes just as far behind its own, and the two play
    /// as if they had been lined up in time. Nothing happens if this track is
    /// over by then.
    void slotHotcueAlign(double enginePosition);

    /// `phrase_next` and `phrase_previous`: the deck jumps to the start of
    /// the next phrase, or back to the start of the phrase it is in (in a gap:
    /// of the one in front of it). The same seek as `phrase_goto`.
    ///
    /// Steps in quick succession count from the phrase the last one went to,
    /// not from where the deck has got to meanwhile. So on a playing deck
    /// "previous" twice goes back one phrase further, and several steps of an
    /// encoder add up although the first jump has not been carried out yet.
    void slotNext(double pressed);
    void slotPrevious(double pressed);

    void slotSnapTimer();
    void slotSnapModeChanged(double enabled);

  private:
    /// This deck and how fast it plays, for mixxx::PhraseAlignment.
    static mixxx::PhraseAlignment::Deck alignmentDeck(EngineBuffer* pBuffer);

    /// The phrase of this deck at the given engine sample position, or null.
    PhrasePointer phraseAtEnginePosition(double enginePosition);

    /// Whether a deck can be lined up against a point it has passed.
    enum class PassedPoint {
        Ignore,
        Allow,
    };

    /// The effect of the jog wheel fades out over more than a second. What is
    /// left of it would move the deck off the place it was just put. Only while
    /// a deck is being nudged on purpose, by the snap, it is left alone.
    enum class AfterNudge {
        End,
        FadeOut,
    };

    /// Moves this deck to where it has to be to reach `ownTarget` at the
    /// moment the deck of `pOtherBuffer` reaches `otherBoundary`.
    ///
    /// Not at once: the engine works it out at the start of the next buffer,
    /// see processAlignRequest(). Here, on the GUI thread, a buffer may be
    /// processed at any time between looking where the other deck is and moving
    /// this one, and then this deck would end up one buffer off.
    void alignTo(EngineBuffer* pOtherBuffer,
            mixxx::audio::FramePos otherBoundary,
            mixxx::audio::FramePos ownTarget,
            PassedPoint passedPoint = PassedPoint::Ignore,
            AfterNudge afterNudge = AfterNudge::End);

    /// What `phrase_align` and `hotcue_align` have in common: the other deck
    /// and its position come from `phrase_align_deck` and `phrase_align_end`.
    void alignToPicked(double enginePosition, PassedPoint passedPoint);

    struct AlignRequest {
        EngineBuffer* pOtherBuffer{nullptr};
        mixxx::audio::FramePos otherBoundary;
        mixxx::audio::FramePos ownTarget;
        double otherSampleRate{0.0};
        PassedPoint passedPoint{PassedPoint::Ignore};
        AfterNudge afterNudge{AfterNudge::End};
    };
    ControlValueAtomic<AlignRequest> m_alignRequest;
    std::atomic<bool> m_bAlignRequested{false};

    void stepPhrase(int direction);

    std::unique_ptr<ControlObject> m_pCOPreAlign;
    std::unique_ptr<ControlObject> m_pCOGoto;
    std::unique_ptr<ControlObject> m_pCOAlign;
    std::unique_ptr<ControlObject> m_pCOHotcueAlign;
    std::unique_ptr<ControlObject> m_pCOAlignDeck;
    std::unique_ptr<ControlObject> m_pCOAlignEnd;
    std::unique_ptr<ControlObject> m_pCONext;
    std::unique_ptr<ControlObject> m_pCOPrevious;
    /// Where the last step of phrase_next/phrase_previous went and when.
    mixxx::audio::FramePos m_lastStepTarget;
    QElapsedTimer m_lastStepTimer;
    std::unique_ptr<ControlProxy> m_pPlay;
    std::unique_ptr<ControlProxy> m_pSlipEnabled;
    /// Slip mode at the end of the last buffer.
    bool m_bSlipWasEnabled{false};

    // For PhraseProgram. The number of the deck from 0, -1 for players that
    // take no part (samplers, preview deck).
    int m_programDeck{-1};
    /// Track frames per output frame in the last buffer.
    double m_lastRate{0.0};
    quint32 m_seekSerial{0};
    double m_quietFrom;
    std::array<double, kMaxProgramTargets> m_programTargets{};
    int m_programTargetCount{0};
    std::unique_ptr<ControlProxy> m_pScratch2Enable;
    std::unique_ptr<ControlProxy> m_pScratchPositionEnable;
    std::unique_ptr<ControlProxy> m_pReverse;

    // Phrase snap. The mode is switched by `[Skin],snap_phrases`, for all
    // decks at once. While it is on and this deck is playing, moving the deck
    // (jog wheel, scratching, dragging the waveform) pulls the start of one
    // of its phrases onto the end of a phrase of another playing deck once
    // the two come within the snap window:
    //  - nudged into the window: it snaps at once, and once more, exactly,
    //    when the hand has left the wheel;
    //  - scratched: it snaps when the platter is let go inside the window.
    // Only the deck that is being moved ever jumps. A deck that just plays
    // keeps its distance to every other deck and so never enters a window on
    // its own.
    std::unique_ptr<ControlProxy> m_pSnapMode;
    QTimer m_snapTimer;
    QElapsedTimer m_snapClock;
    double m_snapWindowSeconds;
    /// True while the deck is outside every snap window; entering one while
    /// armed snaps and disarms.
    bool m_bSnapArmed{true};
    /// The deck was moved inside a window and still owes the exact snap that
    /// follows when the movement has ended.
    bool m_bSnapSettlePending{false};
    qint64 m_lastMovedMs{-1};
};
