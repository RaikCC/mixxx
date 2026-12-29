#include "preferences/dialog/dlgprefphrases.h"

#include <QCheckBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QPushButton>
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

    m_pTimelineHotcues = new QCheckBox(tr("Show the hotcues"), pTimelineGroup);
    m_pTimelineHotcues->setToolTip(
            tr("Shows the hotcues the deck works with at the moment, its own or "
               "the reference hotcues, as squares with their number. A loop is "
               "round."));
    pTimelineForm->addRow(tr("Hotcues:"), m_pTimelineHotcues);

    m_pTimelineHotcueMinSize = new QSpinBox(pTimelineGroup);
    m_pTimelineHotcueMinSize->setRange(PhraseSettings::kMinTimelineHotcueMinSize,
            PhraseSettings::kMaxTimelineHotcueMinSize);
    m_pTimelineHotcueMinSize->setSuffix(tr(" px"));
    m_pTimelineHotcueMinSize->setToolTip(
            tr("Hotcues are a third as high as the phrases, but no smaller than "
               "this. They never get higher than the phrases."));
    pTimelineForm->addRow(tr("Smallest hotcue:"), m_pTimelineHotcueMinSize);
    connect(m_pTimelineHotcues,
            &QCheckBox::toggled,
            m_pTimelineHotcueMinSize,
            &QWidget::setEnabled);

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

    // --- the recommendations -------------------------------------------------
    auto* pAtlasGroup = new QGroupBox(tr("Recommendations"), this);
    auto* pAtlasForm = new QFormLayout(pAtlasGroup);
    auto* pAtlasRow = new QHBoxLayout();

    m_pAtlasPath = new QLineEdit(pAtlasGroup);
    m_pAtlasPath->setPlaceholderText(PhraseSettings::defaultAtlasPath());
    m_pAtlasPath->setToolTip(
            tr("The database with the sound of all phrases. It is only read. "
               "Phrases it does not contain have a \"!\" on the waveform."));
    pAtlasRow->addWidget(m_pAtlasPath, 1);
    auto* pBrowse = new QPushButton(tr("Browse"), pAtlasGroup);
    pBrowse->setAutoDefault(false);
    connect(pBrowse, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this,
                tr("Choose the phrase atlas"),
                m_pAtlasPath->text().isEmpty() ? PhraseSettings::defaultAtlasPath()
                                               : m_pAtlasPath->text(),
                tr("Databases (*.db *.sqlite);;All files (*)"));
        if (!path.isEmpty()) {
            m_pAtlasPath->setText(path);
        }
    });
    pAtlasRow->addWidget(pBrowse);
    pAtlasForm->addRow(tr("Phrase atlas:"), pAtlasRow);

    pMainLayout->addWidget(pAtlasGroup);
    pMainLayout->addStretch(1);

    slotUpdate();
}

void DlgPrefPhrases::slotUpdate() {
    m_pTimelineHeight->setValue(PhraseSettings::timelineHeight(m_pConfig));
    m_pTimelineSecondWidth->setValue(PhraseSettings::timelineSecondWidth(m_pConfig));
    m_pTimelineHotcues->setChecked(PhraseSettings::timelineHotcues(m_pConfig));
    m_pTimelineHotcueMinSize->setValue(PhraseSettings::timelineHotcueMinSize(m_pConfig));
    m_pTimelineHotcueMinSize->setEnabled(m_pTimelineHotcues->isChecked());
    m_pSnapWindow->setValue(static_cast<int>(PhraseSettings::snapWindowMs(m_pConfig)));
    m_pAtlasPath->setText(m_pConfig->getValueString(PhraseSettings::kAtlasPathKey));
}

void DlgPrefPhrases::slotApply() {
    m_pConfig->setValue(PhraseSettings::kTimelineHeightKey, m_pTimelineHeight->value());
    m_pConfig->setValue(PhraseSettings::kTimelineSecondWidthKey,
            m_pTimelineSecondWidth->value());
    m_pConfig->setValue(PhraseSettings::kTimelineHotcuesKey, m_pTimelineHotcues->isChecked());
    m_pConfig->setValue(PhraseSettings::kTimelineHotcueMinSizeKey,
            m_pTimelineHotcueMinSize->value());
    m_pConfig->setValue(PhraseSettings::kSnapWindowMsKey,
            static_cast<double>(m_pSnapWindow->value()));
    m_pConfig->setValue(PhraseSettings::kAtlasPathKey, m_pAtlasPath->text().trimmed());
}

void DlgPrefPhrases::slotResetToDefaults() {
    m_pTimelineHeight->setValue(PhraseSettings::kDefaultTimelineHeight);
    m_pTimelineSecondWidth->setValue(PhraseSettings::kDefaultTimelineSecondWidth);
    m_pTimelineHotcues->setChecked(PhraseSettings::kDefaultTimelineHotcues);
    m_pTimelineHotcueMinSize->setValue(PhraseSettings::kDefaultTimelineHotcueMinSize);
    m_pSnapWindow->setValue(static_cast<int>(PhraseSettings::kDefaultSnapWindowMs));
    m_pAtlasPath->clear();
}
