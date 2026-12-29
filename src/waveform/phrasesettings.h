#pragma once

#include <QDir>
#include <QString>
#include <algorithm>

#include "preferences/usersettings.h"

/// The user settings of the phrases feature (src/track/phrase.h), stored in
/// the `[Phrases]` group of mixxx.cfg and edited on the "Phrases" page of the
/// preferences (DlgPrefPhrases). They are read where they are needed, each
/// time, so a change takes effect at once.
namespace PhraseSettings {

inline const QString kGroup = QStringLiteral("[Phrases]");

/// Height of the phrase timeline below the waveforms, in pixels. The least
/// leaves room for two rows above the bar that moves the play marker.
inline const ConfigKey kTimelineHeightKey(kGroup, QStringLiteral("TimelineHeightPx"));
constexpr int kDefaultTimelineHeight = 30;
constexpr int kMinTimelineHeight = 24;
constexpr int kMaxTimelineHeight = 200;

/// Width of one second of playing time on the phrase timeline, in pixels.
/// Playing time at the current tempo of each deck: a phrase is as wide as it
/// takes to play right now, so it gets narrower when the deck is sped up.
inline const ConfigKey kTimelineSecondWidthKey(kGroup, QStringLiteral("TimelineSecondWidthPx"));
constexpr double kDefaultTimelineSecondWidth = 8.0;
constexpr double kMinTimelineSecondWidth = 0.5;
constexpr double kMaxTimelineSecondWidth = 100.0;

/// Whether the phrase timeline shows the hotcues, as numbered squares. They
/// are a third as high as the phrases, but never smaller than this.
inline const ConfigKey kTimelineHotcuesKey(kGroup, QStringLiteral("TimelineShowHotcues"));
constexpr bool kDefaultTimelineHotcues = true;
inline const ConfigKey kTimelineHotcueMinSizeKey(
        kGroup, QStringLiteral("TimelineHotcueMinSizePx"));
constexpr int kDefaultTimelineHotcueMinSize = 14;
constexpr int kMinTimelineHotcueMinSize = 8;
constexpr int kMaxTimelineHotcueMinSize = 60;

/// How close, in milliseconds, a phrase start has to come to a phrase end of
/// another deck to be pulled onto it while the phrase snap is on.
inline const ConfigKey kSnapWindowMsKey(kGroup, QStringLiteral("SnapWindowMs"));
constexpr double kDefaultSnapWindowMs = 250.0;
constexpr double kMinSnapWindowMs = 10.0;
constexpr double kMaxSnapWindowMs = 2000.0;

/// The "Phrasen-Atlas", the database with the sound vectors of the phrases
/// (see library/recommendations/phraseatlas.h). Empty: the default.
inline const ConfigKey kAtlasPathKey(kGroup, QStringLiteral("AtlasPath"));

inline QString defaultAtlasPath() {
    return QDir::home().filePath(QStringLiteral("phrasen-atlas/phrasen.db"));
}

inline QString atlasPath(const UserSettingsPointer& pConfig) {
    const QString path = pConfig ? pConfig->getValueString(kAtlasPathKey).trimmed() : QString();
    return path.isEmpty() ? defaultAtlasPath() : path;
}

inline int timelineHeight(const UserSettingsPointer& pConfig) {
    const int value = pConfig
            ? pConfig->getValue(kTimelineHeightKey, kDefaultTimelineHeight)
            : kDefaultTimelineHeight;
    return std::clamp(value, kMinTimelineHeight, kMaxTimelineHeight);
}

inline double timelineSecondWidth(const UserSettingsPointer& pConfig) {
    const double value = pConfig
            ? pConfig->getValue(kTimelineSecondWidthKey, kDefaultTimelineSecondWidth)
            : kDefaultTimelineSecondWidth;
    return std::clamp(value, kMinTimelineSecondWidth, kMaxTimelineSecondWidth);
}

inline bool timelineHotcues(const UserSettingsPointer& pConfig) {
    return pConfig ? pConfig->getValue(kTimelineHotcuesKey, kDefaultTimelineHotcues)
                   : kDefaultTimelineHotcues;
}

inline int timelineHotcueMinSize(const UserSettingsPointer& pConfig) {
    const int value = pConfig
            ? pConfig->getValue(kTimelineHotcueMinSizeKey, kDefaultTimelineHotcueMinSize)
            : kDefaultTimelineHotcueMinSize;
    return std::clamp(value, kMinTimelineHotcueMinSize, kMaxTimelineHotcueMinSize);
}

inline double snapWindowMs(const UserSettingsPointer& pConfig) {
    const double value = pConfig
            ? pConfig->getValue(kSnapWindowMsKey, kDefaultSnapWindowMs)
            : kDefaultSnapWindowMs;
    return std::clamp(value, kMinSnapWindowMs, kMaxSnapWindowMs);
}

} // namespace PhraseSettings
