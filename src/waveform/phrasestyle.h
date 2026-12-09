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
/// One pixel: the phrases are a layer on top of the waveform, not the main
/// thing on it (the first version used 2 px and was too dominant).
constexpr float kFrameWidth = 1.f;

/// Opacity of the tint that fills a phrase. Just enough to tell which phrase
/// a stretch of waveform belongs to, and far below the 0.3 of a loop, which
/// is drawn on top and has to stay the stronger signal.
constexpr float kTintAlpha = 0.06f;

/// Height of the row at the top of a phrase that holds its label. The row is
/// filled in the colour of the phrase type, so the section a stretch of
/// waveform belongs to can be read from its top edge. Loops and ETA notes
/// start below it. In edit mode the fill is stronger.
constexpr float kTitleBarHeight = 16.f;
constexpr float kTitleBarAlpha = 0.55f;
constexpr float kTitleBarEditAlpha = 0.85f;

/// While phrases are shown, loops - the active loop and saved loop cues -
/// start below the title bar and end right in front of the bottom line of
/// the phrase frame: no gap, but the line is not covered. A loop that reached
/// the edges would hide what marks a phrase.
constexpr float kLoopBottomInset = kFrameWidth;

/// Pixel size of the label font. A fixed pixel size (instead of a point size)
/// keeps the label inside the title bar regardless of the system font scaling.
constexpr int kLabelFontPixelSize = 11;

/// Width of the zone at each end of a phrase that resizes it in edit mode.
constexpr float kEdgeGrabWidth = 6.f;

/// Two phrase boundaries on different decks count as lying on each other if
/// the decks reach them within this many seconds of each other. This is only
/// the tolerance of the highlight; the snap itself is exact.
constexpr double kCoincideToleranceSeconds = 0.015;

/// How far the glow of a highlighted phrase reaches into it on the scrolling
/// waveform.
constexpr float kGlowDepth = 14.f;

/// On the overview a phrase is only marked by a strip along the top and one
/// along the bottom, so the waveform itself stays fully visible. A gap at the
/// end of each phrase keeps two phrases of the same type apart.
constexpr qreal kOverviewStripHeight = 2.0;
constexpr qreal kOverviewStripGap = 1.0;
/// How far the hinted dividers reach into the overview, as a fraction of its
/// height: down from the top at the start of a phrase, up from the bottom at
/// its end.
constexpr qreal kOverviewTickFraction = 0.25;
constexpr int kOverviewLabelFontPixelSize = 9;
/// How far a loop is kept away from the top and the bottom of the overview
/// while phrases are shown, so the strips stay visible above and below it.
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
