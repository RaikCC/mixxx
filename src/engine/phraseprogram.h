#pragma once

#include <QtGlobal>
#include <array>
#include <atomic>

#include "util/fifo.h"

class PhraseControl;

/// Programmed jumps between phrases ("programme steps"), see
/// fork-docs/FORK.md.
///
/// A step has a trigger and a target: the trigger is the end of a phrase on
/// one deck, the target the start of a phrase on any deck - another one, the
/// same one, even the same phrase. When the trigger deck plays over the end
/// of the trigger phrase, the target deck jumps to the start of the target
/// phrase, and starts playing if it was stopped. Programming a step changes
/// neither position nor play state of any deck.
///
/// The steps form a queue. Only the first one is armed; later steps do not
/// fire, even if their trigger is played over. A step that has fired is
/// removed and the next one becomes the first.
///
/// What counts as playing over the end:
///  - Only playing forward does, also with the tempo bent on the jog wheel.
///    Scratching, dragging with the mouse, reverse play and jumps across the
///    end do not.
///  - While the trigger deck plays in a loop nothing fires, also if the end
///    lies inside the loop. An active loop that is still ahead of the deck, or
///    lies behind it, changes nothing (engine/programjumploop.h).
///  - A deck that was put shortly in front of the end by a jump has not played
///    the phrase: the step does not fire then. This is what happens when a
///    deck jumps to the start of the phrase that follows the trigger phrase.
///  - One pass over an end fires at most one step.
///
/// How the jump is carried out depends on what the target deck is doing. In
/// all cases the start of the target phrase is heard at the moment the end of
/// the trigger phrase is reached, at any two tempos, and sync and quantize are
/// neither used nor changed.
///  - The target deck is playing (this includes the trigger deck itself): it
///    is told to continue at the target when it reaches a certain position,
///    see LoopingControl::setProgramJump(). That is the mechanism of a loop
///    and just as seamless: the deck plays what it is playing up to the last
///    sample, nothing of the time stretcher is reset. On the trigger deck the
///    position is the end of the trigger phrase. On another deck it is the
///    place that deck will have got to by then.
///  - The target deck stands still: it is started a moment early, a little in
///    front of the target, and kept silent up to the target, see
///    EngineBuffer::seekExactAndPlayMutedUntil(). The fade a starting deck
///    comes with and the warm-up of its time stretcher fall into that
///    silence, so the target phrase begins at full level.
///  - Left over: a target deck that is playing in a loop is moved by an
///    ordinary exact seek shortly before the moment, and so is any target
///    deck if the end was passed before it could be seen coming.
/// An active loop on the target deck stays on if the target lies in front of
/// the loop or in it, and is switched off if the deck jumps out of it or over
/// it, as with a hotcue.
/// The targets of the next steps are kept in the read cache of their decks
/// (PhraseControl::programSetTargets()), as hotcues are. Without that a jump
/// is followed by a moment of silence until the audio has been read.
///
/// Threads: the steps are owned by the engine thread, see process(). The GUI
/// thread sends commands through a lock-free queue and gets told through
/// another one which steps are gone. The GUI side that knows the phrases
/// behind the steps is PhraseProgramSteps.
class PhraseProgram {
  public:
    static constexpr int kMaxSteps = 16;
    static constexpr int kMaxDecks = 8;

    struct Step {
        /// Chosen by the caller, unique, not 0.
        quint32 id{0};
        /// Decks are numbered from 0.
        int triggerDeck{-1};
        /// The end of the trigger phrase, in frames.
        double triggerEnd{0.0};
        int targetDeck{-1};
        /// The start of the target phrase, in frames.
        double targetStart{0.0};
    };

    enum class EventType {
        /// The step has fired.
        Fired,
        /// The step was removed without firing: a track it refers to was
        /// replaced, or there was no room for it.
        Dropped,
    };
    struct Event {
        EventType type{EventType::Dropped};
        quint32 id{0};
    };

    static PhraseProgram& instance();

    // --- GUI thread ---

    /// Appends a step. Returns false if it could not be queued.
    bool addStep(const Step& step);
    /// A phrase of the step was moved or resized.
    void updateStep(quint32 id, double triggerEnd, double targetStart);
    void removeStep(quint32 id);
    void clear();
    /// The next step the engine got rid of since the last call. Returns false
    /// if there is none.
    bool takeEvent(Event* pEvent);

    // --- any thread ---

    /// Called by the PhraseControl of a deck when it comes and goes.
    void registerDeck(int deck, PhraseControl* pControl);
    void unregisterDeck(int deck, PhraseControl* pControl);
    /// Another track was loaded into the deck, or it was ejected: the steps
    /// that refer to this deck are meaningless now.
    void notifyTrackChanged(int deck);

    /// Whether a loop keeps the first step from firing at the moment, as of
    /// the last audio callback.
    bool isHeldByLoop() const {
        return m_heldByLoop.load();
    }

    // --- engine thread ---

    /// Once per audio callback, before the decks are processed.
    /// `bufferSeconds` is the duration of the buffer about to be processed.
    void process(double bufferSeconds, double engineSampleRate);

    /// The number of steps, for tests. Engine thread.
    int stepCountForTest() const {
        return m_stepCount;
    }
    /// Forgets everything. For tests, while no engine is running.
    void resetForTest();

  private:
    PhraseProgram();

    enum class CommandType {
        Add,
        Update,
        Remove,
        Clear,
    };
    struct Command {
        CommandType type{CommandType::Clear};
        Step step;
    };

    void applyCommands();
    void dropStepsOfChangedDecks();
    void removeStepAt(int index, EventType reason);
    /// The first step has fired: it is removed, and its end is used up.
    void finishFirstStep(double engineSampleRate);
    void arm(const Step& step, int deck, double trigger, double target);
    void disarm();
    void updateTargets();

    FIFO<Command> m_commands;
    FIFO<Event> m_events;

    std::array<std::atomic<PhraseControl*>, kMaxDecks> m_decks;
    std::array<std::atomic<bool>, kMaxDecks> m_trackChanged;
    std::atomic<bool> m_heldByLoop{false};

    // Engine thread only from here on.
    std::array<Step, kMaxSteps> m_steps;
    int m_stepCount{0};
    // The seamless jump that is armed on a deck for the first step, if any.
    quint32 m_armedId{0};
    int m_armedDeck{-1};
    double m_armedTrigger{0.0};
    double m_armedTarget{0.0};
    // The targets the decks keep in their read caches have to be renewed.
    bool m_targetsDirty{false};
    // Where the trigger deck of the first step was at the previous callback,
    // to notice an end that was passed without having been seen coming.
    quint32 m_previousStepId{0};
    double m_previousPosition{0.0};
    quint32 m_previousSeekSerial{0};
    bool m_previousValid{false};
};
