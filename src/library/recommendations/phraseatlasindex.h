#pragma once

#include <QHash>

#include "library/recommendations/phraseblocks.h"
#include "track/phrase.h"
#include "track/trackid.h"

/// Which phrases the "Phrasen-Atlas" (library/recommendations/phraseatlas.h)
/// knows, for the waveform: a phrase without vectors carries a "!" there.
/// Filled by RecommendationService. GUI thread only.
namespace PhraseAtlasIndex {

void set(const QHash<mixxx::recommendations::PhraseKey, int>& index);
/// No atlas available: nothing is reported as missing.
void reset();

/// Whether the atlas has no vectors for exactly this range of the track. True
/// right after a phrase was moved or resized, too.
bool isMissing(TrackId trackId, const Phrase& phrase);

} // namespace PhraseAtlasIndex
