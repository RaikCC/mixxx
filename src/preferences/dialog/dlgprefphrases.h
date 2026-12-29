#pragma once

#include "preferences/dialog/dlgpreferencepage.h"
#include "preferences/usersettings.h"

class QCheckBox;
class QDoubleSpinBox;
class QLineEdit;
class QSpinBox;

/// Preferences page for the phrases feature (src/track/phrase.h). It edits the
/// settings in the `[Phrases]` group of mixxx.cfg (see
/// waveform/phrasesettings.h). The phrase timeline and the phrase snap read
/// them from there while they run, so Apply takes effect at once.
class DlgPrefPhrases : public DlgPreferencePage {
    Q_OBJECT

  public:
    DlgPrefPhrases(QWidget* pParent, UserSettingsPointer pConfig);
    ~DlgPrefPhrases() override = default;

  public slots:
    void slotUpdate() override;
    void slotApply() override;
    void slotResetToDefaults() override;

  private:
    UserSettingsPointer m_pConfig;

    QSpinBox* m_pTimelineHeight{};
    QDoubleSpinBox* m_pTimelineSecondWidth{};
    QCheckBox* m_pTimelineHotcues{};
    QSpinBox* m_pTimelineHotcueMinSize{};
    QSpinBox* m_pSnapWindow{};
    QLineEdit* m_pAtlasPath{};
};
