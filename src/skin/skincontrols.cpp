#include "skin/skincontrols.h"

#include <QString>

namespace {
const QString kSkinGroup = QStringLiteral("[Skin]");
} // namespace

SkinControls::SkinControls()
        : m_showEffectRack(ConfigKey(kSkinGroup, QStringLiteral("show_effectrack")),
                  true,
                  true),
          m_showLibraryCoverArt(ConfigKey(kSkinGroup, QStringLiteral("show_library_coverart")),
                  true,
                  true),
          m_showMicrophones(ConfigKey(kSkinGroup, QStringLiteral("show_microphones")),
                  true,
                  true),
          m_showPreviewDecks(ConfigKey(kSkinGroup, QStringLiteral("show_preview_decks")),
                  true,
                  true),
          m_showSamplers(ConfigKey(kSkinGroup, QStringLiteral("show_samplers")),
                  true,
                  true),
          m_show4EffectUnits(ConfigKey(kSkinGroup, QStringLiteral("show_4effectunits")),
                  true,
                  false),
          m_showCoverArt(ConfigKey(kSkinGroup, QStringLiteral("show_coverart")),
                  true,
                  true),
          m_showMaximizedLibrary(ConfigKey(kSkinGroup, QStringLiteral("show_maximized_library")),
                  true,
                  false),
          m_showMixer(ConfigKey(kSkinGroup, QStringLiteral("show_mixer")),
                  true,
                  true),
          m_showSettings(ConfigKey(kSkinGroup, QStringLiteral("show_settings")),
                  false,
                  false),
          m_showSpinnies(ConfigKey(kSkinGroup, QStringLiteral("show_spinnies")),
                  true,
                  true),
          m_showVinylControl(ConfigKey(kSkinGroup, QStringLiteral("show_vinylcontrol")),
                  true,
                  false),
          // Visibility is remembered across restarts.
          m_showPhrases(ConfigKey(kSkinGroup, QStringLiteral("show_phrases")),
                  true,
                  true),
          // The edit mode is not: it changes what a double click on the
          // waveform does, so every session starts with it switched off.
          m_editPhrases(ConfigKey(kSkinGroup, QStringLiteral("edit_phrases")),
                  false,
                  false),
          // Phrase snap (see PhraseControl), remembered across restarts.
          m_snapPhrases(ConfigKey(kSkinGroup, QStringLiteral("snap_phrases")),
                  true,
                  false),
          // The panel beside the track table (WRecommendationPanel).
          m_showRecommendations(
                  ConfigKey(kSkinGroup, QStringLiteral("show_recommendations")),
                  true,
                  false) {
    m_showEffectRack.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showLibraryCoverArt.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showMicrophones.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showPreviewDecks.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showSamplers.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_show4EffectUnits.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showCoverArt.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showMaximizedLibrary.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showMixer.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showSettings.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showSpinnies.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showVinylControl.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showPhrases.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_editPhrases.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_snapPhrases.setButtonMode(mixxx::control::ButtonMode::Toggle);
    m_showRecommendations.setButtonMode(mixxx::control::ButtonMode::Toggle);

    // Editing invisible phrases makes no sense: switching the edit mode on
    // shows them, hiding them ends the edit mode. valueChanged() is only
    // emitted for changes made by others (skin, controllers), so the two
    // connections cannot trigger each other.
    QObject::connect(&m_editPhrases,
            &ControlObject::valueChanged,
            &m_showPhrases,
            [this](double value) {
                if (value > 0) {
                    m_showPhrases.set(1.0);
                }
            });
    QObject::connect(&m_showPhrases,
            &ControlObject::valueChanged,
            &m_editPhrases,
            [this](double value) {
                if (value <= 0) {
                    m_editPhrases.set(0.0);
                }
            });

    m_showEffectRack.addAlias(ConfigKey(QStringLiteral("[EffectRack1]"), QStringLiteral("show")));
    m_showLibraryCoverArt.addAlias(ConfigKey(
            QStringLiteral("[Library]"), QStringLiteral("show_coverart")));
    m_showMicrophones.addAlias(ConfigKey(
            QStringLiteral("[Microphone]"), QStringLiteral("show_microphone")));
    m_showPreviewDecks.addAlias(ConfigKey(QStringLiteral("[PreviewDeck]"),
            QStringLiteral("show_previewdeck")));
    m_showSamplers.addAlias(ConfigKey(
            QStringLiteral("[Samplers]"), QStringLiteral("show_samplers")));
    m_showMaximizedLibrary.addAlias(ConfigKey(
            QStringLiteral("[Master]"), QStringLiteral("maximize_library")));
}
