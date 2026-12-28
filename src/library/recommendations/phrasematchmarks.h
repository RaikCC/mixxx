#pragma once

#include <QHash>
#include <QSet>
#include <QString>
#include <optional>

#include "track/trackid.h"

class Phrase;

/// Which phrases of the tracks on the decks the recommendations refer to, for
/// the phrase timeline: the part of the source track that the selected
/// candidate suits, and the one that a loaded candidate was chosen for.
/// Filled by RecommendationService. GUI thread only.
namespace PhraseMatchMarks {

struct Mark {
    TrackId trackId;
    double startFrame{0.0};
    double endFrame{0.0};

    /// Whether a phrase belongs to the marked part. By its middle, so the mark
    /// survives small corrections of the beatgrid.
    bool covers(double phraseStart, double phraseEnd) const {
        const double middle = (phraseStart + phraseEnd) / 2.0;
        return middle >= startFrame && middle < endFrame;
    }
};

/// Of the candidate that is selected in the list; nothing if none is.
void setSelected(const std::optional<Mark>& mark);
std::optional<Mark> selected(TrackId trackId);

/// Of the candidate that was loaded last for this source track. Stays until
/// the source track is gone, see retain().
void setLoaded(const Mark& mark);
std::optional<Mark> loaded(TrackId trackId);

/// The phrase the user has chosen on the timeline, on this deck. Null: none,
/// the recommendations are for whatever suits.
void setChosen(const QString& group, const Phrase* pPhrase);
bool isChosen(const QString& group, const Phrase* pPhrase);

/// Drops the marks of loaded candidates for all tracks but these.
void retain(const QSet<TrackId>& trackIds);

} // namespace PhraseMatchMarks
