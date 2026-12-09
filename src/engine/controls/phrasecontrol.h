#pragma once

#include <QElapsedTimer>
#include <QTimer>
#include <memory>

#include "engine/controls/enginecontrol.h"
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

    void slotSnapTimer();
    void slotSnapModeChanged(double enabled);

  private:
    /// This deck and how fast it plays, for mixxx::PhraseAlignment.
    static mixxx::PhraseAlignment::Deck alignmentDeck(EngineBuffer* pBuffer);
    void snapTo(const mixxx::PhraseAlignment::Deck& own,
            const mixxx::PhraseAlignment::Deck& other,
            const mixxx::PhraseAlignment::Match& match);

    /// The phrase of this deck at the given engine sample position, or null.
    PhrasePointer phraseAtEnginePosition(double enginePosition);

    std::unique_ptr<ControlObject> m_pCOPreAlign;
    std::unique_ptr<ControlObject> m_pCOGoto;
    std::unique_ptr<ControlProxy> m_pPlay;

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
