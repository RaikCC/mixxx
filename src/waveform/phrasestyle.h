#pragma once

#include <QColor>
#include <QString>
#include <cmath>

#include "track/phrase.h"

/// Look and geometry of the phrases (src/track/phrase.h) on the waveforms.
/// Shared by the scrolling waveform renderer, the overview and the mouse
/// handling of WWaveformViewer, so what is drawn and what can be grabbed
/// always match.
namespace PhraseStyle {

/// The controls that switch the phrases on and off, for all decks at once.
/// Created in SkinControls.
inline const QString kControlGroup = QStringLiteral("[Skin]");
inline const QString kShowControl = QStringLiteral("show_phrases");
inline const QString kEditControl = QStringLiteral("edit_phrases");

/// Thickness of the frame around a phrase on the scrolling waveform, in
/// logical pixels. The frame is drawn inside the range of the phrase, so the
/// frames of two adjoining phrases sit side by side in their two colours.
constexpr float kFrameWidth = 2.f;

/// Opacity of the tint that fills a phrase. Deliberately well below the 0.3
/// of a loop, which is drawn on top and has to stay the stronger signal.
constexpr float kTintAlpha = 0.13f;

/// Height of the row at the top of a phrase that holds its label. In edit
/// mode this row is filled like a title bar, and it is the handle that moves
/// the phrase. Loops and ETA notes start below it.
constexpr float kTitleBarHeight = 16.f;
constexpr float kTitleBarAlpha = 0.45f;

/// Pixel size of the label font. A fixed pixel size (instead of a point size)
/// keeps the label inside the title bar regardless of the system font scaling.
constexpr int kLabelFontPixelSize = 11;

/// Width of the zone at each end of a phrase that resizes it in edit mode.
constexpr float kEdgeGrabWidth = 6.f;

/// Same roles on the overview, which is much smaller.
constexpr float kOverviewTintAlpha = 0.18f;
constexpr int kOverviewLabelFontPixelSize = 9;
/// How far a loop is kept away from the top and the bottom of the overview
/// while phrases are shown, so their frames stay visible around it.
constexpr float kOverviewLoopInset = 3.f;

inline QColor color(mixxx::PhraseType type) {
    return QColor::fromRgb(mixxx::phraseTypeRgb(type));
}

/// The beat count shown in the label, or 0 if the track has no beatgrid.
inline int beatCount(const mixxx::BeatsPointer& pBeats, const Phrase& phrase) {
    return static_cast<int>(std::lround(mixxx::phraseLengthInBeats(
            pBeats, phrase.getStartPosition(), phrase.getEndPosition())));
}

/// "Drop · 32": the name of the type and the total number of beats.
inline QString label(mixxx::PhraseType type, int beats) {
    const QString name = mixxx::phraseTypeName(type);
    return beats > 0 ? name + QStringLiteral(" · ") + QString::number(beats) : name;
}

/// "DR 32": for phrases that are too narrow for label().
inline QString shortLabel(mixxx::PhraseType type, int beats) {
    const QString name = mixxx::phraseTypeShortName(type);
    return beats > 0 ? name + QChar(' ') + QString::number(beats) : name;
}

} // namespace PhraseStyle
