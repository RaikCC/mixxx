#include "library/recommendations/references.h"

#include <QMap>
#include <QSet>
#include <QStringList>

namespace mixxx {
namespace recommendations {

namespace {

/// The other one of two tracks, or -1 if the source is not one of them.
int otherTrack(int sourceId, int trackId, int refTrackId) {
    if (trackId == refTrackId) {
        return -1;
    }
    return trackId == sourceId ? refTrackId : refTrackId == sourceId ? trackId : -1;
}

Relation relationOf(const ReferenceData::Note& note, int sourceId) {
    if (note.direction == NoteDirection::Other) {
        return Relation::Misc;
    }
    // The track one mixes out of.
    const int from = note.direction == NoteDirection::Outgoing ? note.trackId : note.refTrackId;
    return from == sourceId ? Relation::In : Relation::Out;
}

} // anonymous namespace

QList<Reference> buildReferences(int sourceId, const ReferenceData& data) {
    if (sourceId < 0) {
        return {};
    }
    // Ordered, for a list that does not jump around.
    QMap<int, QSet<Relation>> relations;
    for (const auto& note : data.notes) {
        const int other = otherTrack(sourceId, note.trackId, note.refTrackId);
        if (other >= 0) {
            relations[other].insert(relationOf(note, sourceId));
        }
    }
    for (const auto& cue : data.cues) {
        const int other = otherTrack(sourceId, cue.trackId, cue.refTrackId);
        if (other >= 0 && !relations.contains(other)) {
            relations[other].insert(Relation::Misc);
        }
    }
    QMap<int, QMap<Relation, QStringList>> texts;
    for (const auto& text : data.texts) {
        if (text.trackId != sourceId || text.refTrackId == sourceId ||
                text.refTrackId < 0 || text.content.isEmpty()) {
            continue;
        }
        QSet<Relation>& known = relations[text.refTrackId];
        Relation relation = text.relation;
        if (!known.contains(relation)) {
            relation = Relation::Misc;
            known.insert(relation);
        }
        QStringList& lines = texts[text.refTrackId][relation];
        if (text.relation == Relation::Misc) {
            // Its own text first.
            lines.prepend(text.content);
        } else {
            lines.append(text.content);
        }
    }

    QList<Reference> references;
    for (const Relation relation : {Relation::In, Relation::Misc, Relation::Out}) {
        for (auto it = relations.cbegin(); it != relations.cend(); ++it) {
            if (it.value().contains(relation)) {
                references.append(Reference{it.key(),
                        relation,
                        texts.value(it.key()).value(relation).join(QStringLiteral(" · "))});
            }
        }
    }
    return references;
}

} // namespace recommendations
} // namespace mixxx
