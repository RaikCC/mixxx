#pragma once

#include "library/recommendations/phraseblocks.h"
#include "track/phrase.h"
#include "track/trackid.h"

/// Which phrases the "Phrasen-Atlas" (library/recommendations/phraseatlas.h)
/// knows, for the waveform: a phrase without vectors carries a "!" there.
/// Filled by RecommendationService. GUI thread only.
namespace PhraseAtlasIndex {

void set(const mixxx::recommendations::PhraseIndex& index);
/// No atlas available: nothing is reported as missing.
void reset();

/// Whether the atlas has no vectors for this range of the track (see
/// PhraseIndex for how exact it has to be). True right after a phrase was
/// moved or resized, too, and false again once it is back in its place.
bool isMissing(TrackId trackId, const Phrase& phrase);

} // namespace PhraseAtlasIndex
