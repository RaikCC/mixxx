#pragma once

#include <memory>

#include "engine/controls/enginecontrol.h"
#include "preferences/usersettings.h"

class ControlObject;
class ControlProxy;

/// Deck controls that act on the phrases of the loaded track (see
/// src/track/phrase.h) and involve seeking. Looping a phrase is part of
/// LoopingControl (`phrase_loop`), which owns everything about loops.
class PhraseControl : public EngineControl {
    Q_OBJECT
  public:
    PhraseControl(const QString& group, UserSettingsPointer pConfig);
    ~PhraseControl() override;

  private slots:
    /// `phrase_prealign`: set to an engine sample position inside a phrase of
    /// this deck. The deck seeks so that this phrase starts at the moment the
    /// arrangement of the other deck changes next, i.e. when the phrase
    /// playing there ends or the next one starts.
    ///
    /// The distance is measured in time at the current speed of each deck, so
    /// it also works across different tempos (see phrasePreAlignPosition()).
    ///
    /// "The other deck" is the one a press on sync would follow. If it is
    /// playing and this deck is not, this deck starts playing as well:
    /// lining up against a moving deck only holds while both are moving.
    void slotPreAlign(double enginePosition);

  private:
    std::unique_ptr<ControlObject> m_pCOPreAlign;
    std::unique_ptr<ControlProxy> m_pPlay;
};
