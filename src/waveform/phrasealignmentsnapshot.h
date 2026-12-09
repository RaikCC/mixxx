#pragma once

#include <QList>
#include <QSet>
#include <QString>

#include "track/phrase.h"
#include "track/track_decl.h"

/// What the GUI needs to show how the phrases of the decks line up in time:
/// every deck with a track, where it is and how fast it plays, and the phrases
/// that currently take part in a coincidence (the end of a phrase on one deck
/// falls on the start of a phrase on another, see mixxx::PhraseAlignment).
///
/// Shared by the phrase timeline and the waveform renderers so they highlight
/// the same phrases. GUI thread only.
namespace PhraseAlignmentSnapshot {

struct DeckState {
    QString group;
    int number{0}; // 1-based
    TrackPointer pTrack;
    mixxx::PhraseAlignment::Deck deck;
    mixxx::audio::FramePos trackEnd;
    /// The beatgrid of the track, for the beat counts in labels; null if
    /// it has none.
    mixxx::BeatsPointer pBeats;
};

struct Snapshot {
    /// The decks that have a track loaded, in deck order.
    QList<DeckState> decks;
    QSet<const Phrase*> coinciding;

    bool isCoinciding(const Phrase* pPhrase) const {
        return coinciding.contains(pPhrase);
    }
};

/// The current state. Recomputed at most every few milliseconds, however many
/// widgets ask for it in a frame.
const Snapshot& get();

/// 0..1, slowly swinging: the brightness of the pulsing highlight. The same
/// value everywhere, so all highlights pulse in step.
float pulse();

} // namespace PhraseAlignmentSnapshot
