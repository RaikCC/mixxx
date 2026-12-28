#pragma once

#include <QList>
#include <QString>

#include "track/note.h"

namespace mixxx {
namespace recommendations {

/// What another track is to the one the list is for. The numbers are stored
/// in the database.
enum class Relation {
    /// Neither, or not known.
    Misc = 0,
    /// It can follow: one mixes out of the source track into it.
    In = 1,
    /// It can come before: one mixes out of it into the source track.
    Out = 2,
};

/// Everything that is stored about the source track and others, as plain
/// values: the notes and hotcues of either track that refer to the other one,
/// and the texts of the source track.
struct ReferenceData {
    struct Note {
        int trackId{-1};
        int refTrackId{-1};
        NoteDirection direction{NoteDirection::Other};
    };
    struct Cue {
        int trackId{-1};
        int refTrackId{-1};
    };
    struct Text {
        int trackId{-1};
        int refTrackId{-1};
        Relation relation{Relation::Misc};
        QString content;
    };
    QList<Note> notes;
    QList<Cue> cues;
    QList<Text> texts;
};

/// One row of the tab "References". A track can have one per relation.
struct Reference {
    int trackId{-1};
    Relation relation{Relation::Misc};
    /// The "Reference Note".
    QString text;

    friend bool operator==(const Reference& a, const Reference& b) {
        return a.trackId == b.trackId && a.relation == b.relation && a.text == b.text;
    }
};

/// A note tells the relation; one in either track is enough. A pair without
/// such a note, but with reference hotcues or a text, is listed as Misc.
/// No text gets out of sight: when the notes of its relation are gone, it is
/// part of the one for Misc.
QList<Reference> buildReferences(int sourceId, const ReferenceData& data);

} // namespace recommendations
} // namespace mixxx
