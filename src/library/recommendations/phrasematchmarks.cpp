#include "library/recommendations/phrasematchmarks.h"

namespace PhraseMatchMarks {

namespace {
std::optional<Mark> s_selected;
QHash<TrackId, Mark> s_loaded;
QString s_chosenGroup;
// Only ever compared, never used.
const Phrase* s_pChosen = nullptr;
} // anonymous namespace

void setSelected(const std::optional<Mark>& mark) {
    s_selected = mark;
}

std::optional<Mark> selected(TrackId trackId) {
    return s_selected && s_selected->trackId == trackId ? s_selected : std::nullopt;
}

void setLoaded(const Mark& mark) {
    s_loaded.insert(mark.trackId, mark);
}

std::optional<Mark> loaded(TrackId trackId) {
    const auto it = s_loaded.constFind(trackId);
    return it == s_loaded.constEnd() ? std::nullopt : std::optional<Mark>(*it);
}

void setChosen(const QString& group, const Phrase* pPhrase) {
    s_chosenGroup = group;
    s_pChosen = pPhrase;
}

bool isChosen(const QString& group, const Phrase* pPhrase) {
    return pPhrase && pPhrase == s_pChosen && group == s_chosenGroup;
}

void retain(const QSet<TrackId>& trackIds) {
    s_loaded.removeIf([&trackIds](const auto& it) {
        return !trackIds.contains(it.key());
    });
}

} // namespace PhraseMatchMarks
