#pragma once

#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include "track/phrase.h"
#include "track/track_decl.h"

/// The programme steps as the GUI knows them: which phrase of which deck
/// triggers a jump to which phrase of which deck (see engine/phraseprogram.h
/// for what a step does and when it fires).
///
/// The engine only knows positions. This class keeps the phrases behind them,
/// hands new steps to the engine, follows phrases that are moved, and drops
/// steps whose phrase or track is gone or that the engine has fired.
///
/// The steps are numbered from 1 in the order they were programmed; only
/// number 1 is armed. They are never stored.
///
/// GUI thread only.
class PhraseProgramSteps : public QObject {
    Q_OBJECT
  public:
    struct Step {
        quint32 id{0};
        /// The phrase whose end triggers the step.
        QString triggerGroup;
        /// Not kept alive by a step: a track that left its deck takes its
        /// steps with it.
        TrackWeakPointer pTriggerTrack;
        PhrasePointer pTrigger;
        /// The phrase whose start the target deck jumps to.
        QString targetGroup;
        TrackWeakPointer pTargetTrack;
        PhrasePointer pTarget;
        /// What the engine was told last, in frames.
        double sentTriggerEnd{0.0};
        double sentTargetStart{0.0};
    };

    static PhraseProgramSteps& instance();

    /// The steps in the order they fire, brought up to date first.
    const QList<Step>& steps();

    /// Appends a step. Returns false if it could not be added: a group is
    /// not a deck, a phrase is missing, or the programme is full.
    bool add(const QString& triggerGroup,
            const TrackPointer& pTriggerTrack,
            const PhrasePointer& pTrigger,
            const QString& targetGroup,
            const TrackPointer& pTargetTrack,
            const PhrasePointer& pTarget);

    /// Removes one step that involves `pPhrase`: the first one that is
    /// triggered by its end; if there is none, the first one that jumps to
    /// its start. Returns false if the phrase is part of no step.
    bool removeOneAt(const Phrase* pPhrase);

    /// Removes the steps that would get in the way when two phrases are lined
    /// up against each other (WPhraseTimeline, Ctrl + click): the deck
    /// `endGroup` is at `endDeckPosition` and plays on to the end of
    /// `pEndPhrase`; the deck `startGroup` has been put at
    /// `startDeckPosition` and plays on to the start of `pStartPhrase`, which
    /// it reaches at the same moment. Positions in frames.
    ///
    /// A step that fires on the way moves one of the decks and the two would
    /// not land as lined up. So every step is removed whose trigger lies on
    /// one of the two decks between where it is and the point it is heading
    /// for. A trigger exactly on that point only goes if the step jumps on
    /// the deck that was lined up (`startGroup`): that one has to play its
    /// phrase now. A step that at this moment sends another deck somewhere
    /// else stays - it is what was programmed.
    ///
    /// Returns the number of steps removed.
    int removeForAlign(const QString& endGroup,
            const Phrase* pEndPhrase,
            double endDeckPosition,
            const QString& startGroup,
            const Phrase* pStartPhrase,
            double startDeckPosition);

    /// The same for any two points that are lined up, like two hotcues. If the
    /// decks have passed them already nothing is on the way.
    int removeForAlign(const QString& endGroup,
            double endPoint,
            double endDeckPosition,
            const QString& startGroup,
            double startPoint,
            double startDeckPosition);

    void clear();

    /// The numbers (from 1) of the steps triggered by the end of `pPhrase`.
    QList<int> triggerNumbers(const Phrase* pPhrase);
    /// The numbers (from 1) of the steps that jump to the start of `pPhrase`.
    QList<int> targetNumbers(const Phrase* pPhrase);

    /// Whether the first step is waiting for its trigger. False without
    /// steps, and while a loop is active on its trigger deck: nothing fires
    /// then.
    bool isFirstArmed();

  private slots:
    void slotSync();

  private:
    explicit PhraseProgramSteps(QObject* pParent);
    void sync();
    void removeAt(int index, bool tellEngine);

    QList<Step> m_steps;
    quint32 m_lastId{0};
    QTimer m_syncTimer;
};
