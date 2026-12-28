#include "library/recommendations/phraseatlasindex.h"

#include <optional>

namespace PhraseAtlasIndex {

namespace {
std::optional<QHash<mixxx::recommendations::PhraseKey, int>> s_index;
} // anonymous namespace

void set(const QHash<mixxx::recommendations::PhraseKey, int>& index) {
    s_index = index;
}

void reset() {
    s_index.reset();
}

bool isMissing(TrackId trackId, const Phrase& phrase) {
    if (!s_index || !trackId.isValid()) {
        return false;
    }
    return !s_index->contains(mixxx::recommendations::PhraseKey::fromFrames(
            trackId.toVariant().toInt(),
            phrase.getStartPosition().value(),
            phrase.getEndPosition().value()));
}

} // namespace PhraseAtlasIndex
