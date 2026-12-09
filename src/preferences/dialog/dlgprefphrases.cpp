#include "preferences/dialog/dlgprefphrases.h"

#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QSpinBox>
#include <QVBoxLayout>

#include "moc_dlgprefphrases.cpp"
#include "waveform/phrasesettings.h"

DlgPrefPhrases::DlgPrefPhrases(QWidget* pParent, UserSettingsPointer pConfig)
        : DlgPreferencePage(pParent), m_pConfig(pConfig) {
    auto* pMainLayout = new QVBoxLayout(this);

    // --- the strip below the waveforms ---------------------------------------
    auto* pTimelineGroup = new QGroupBox(tr("Phrase timeline"), this);
    auto* pTimelineForm = new QFormLayout(pTimelineGroup);

    m_pTimelineHeight = new QSpinBox(pTimelineGroup);
    m_pTimelineHeight->setRange(
            PhraseSettings::kMinTimelineHeight, PhraseSettings::kMaxTimelineHeight);
    m_pTimelineHeight->setSuffix(tr(" px"));
    m_pTimelineHeight->setToolTip(
            tr("Height of the strip below the waveforms that shows the phrases "
               "of all decks."));
    pTimelineForm->addRow(tr("Height:"), m_pTimelineHeight);

    m_pTimelineSecondWidth = new QDoubleSpinBox(pTimelineGroup);
    m_pTimelineSecondWidth->setRange(PhraseSettings::kMinTimelineSecondWidth,
            PhraseSettings::kMaxTimelineSecondWidth);
    m_pTimelineSecondWidth->setSingleStep(0.5);
    m_pTimelineSecondWidth->setDecimals(1);
    m_pTimelineSecondWidth->setSuffix(tr(" px per second"));
    m_pTimelineSecondWidth->setToolTip(
            tr("Width of one second of playing time. A phrase is as wide as "
               "it takes to play at the current tempo of its deck. With a "
               "larger value less of the tracks fits on the strip."));
    pTimelineForm->addRow(tr("Width:"), m_pTimelineSecondWidth);

    pMainLayout->addWidget(pTimelineGroup);

    // --- the optional snap ---------------------------------------------------
    auto* pSnapGroup = new QGroupBox(tr("Phrase snap"), this);
    auto* pSnapForm = new QFormLayout(pSnapGroup);

    m_pSnapWindow = new QSpinBox(pSnapGroup);
    m_pSnapWindow->setRange(static_cast<int>(PhraseSettings::kMinSnapWindowMs),
            static_cast<int>(PhraseSettings::kMaxSnapWindowMs));
    m_pSnapWindow->setSingleStep(10);
    m_pSnapWindow->setSuffix(tr(" ms"));
    m_pSnapWindow->setToolTip(
            tr("With SNAP on: how close the start of a phrase has to come to "
               "the end of a phrase of another deck to be pulled onto it."));
    pSnapForm->addRow(tr("Snap window:"), m_pSnapWindow);

    pMainLayout->addWidget(pSnapGroup);
    pMainLayout->addStretch(1);

    slotUpdate();
}

void DlgPrefPhrases::slotUpdate() {
    m_pTimelineHeight->setValue(PhraseSettings::timelineHeight(m_pConfig));
    m_pTimelineSecondWidth->setValue(PhraseSettings::timelineSecondWidth(m_pConfig));
    m_pSnapWindow->setValue(static_cast<int>(PhraseSettings::snapWindowMs(m_pConfig)));
}

void DlgPrefPhrases::slotApply() {
    m_pConfig->setValue(PhraseSettings::kTimelineHeightKey, m_pTimelineHeight->value());
    m_pConfig->setValue(PhraseSettings::kTimelineSecondWidthKey,
            m_pTimelineSecondWidth->value());
    m_pConfig->setValue(PhraseSettings::kSnapWindowMsKey,
            static_cast<double>(m_pSnapWindow->value()));
}

void DlgPrefPhrases::slotResetToDefaults() {
    m_pTimelineHeight->setValue(PhraseSettings::kDefaultTimelineHeight);
    m_pTimelineSecondWidth->setValue(PhraseSettings::kDefaultTimelineSecondWidth);
    m_pSnapWindow->setValue(static_cast<int>(PhraseSettings::kDefaultSnapWindowMs));
}
