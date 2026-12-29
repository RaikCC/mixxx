#include "library/recommendations/phraseatlasindex.h"

#include <optional>

namespace PhraseAtlasIndex {

namespace {
std::optional<mixxx::recommendations::PhraseIndex> s_index;
} // anonymous namespace

void set(const mixxx::recommendations::PhraseIndex& index) {
    s_index = index;
}

void reset() {
    s_index.reset();
}

bool isMissing(TrackId trackId, const Phrase& phrase) {
    if (!s_index || !trackId.isValid()) {
        return false;
    }
    return !s_index->contains(trackId.toVariant().toInt(),
            phrase.getStartPosition().value(),
            phrase.getEndPosition().value());
}

} // namespace PhraseAtlasIndex
