#include <gmock/gmock.h>
#include <gtest/gtest.h>

#include <QString>
#include <QtDebug>
#include <memory>
#include <tuple>
#include <vector>

#include "engine/channels/enginechannel.h"
#include "engine/enginemixer.h"
#include "gtest/gtest.h"
#include "test/signalpathtest.h"
#include "util/sample.h"
#include "util/types.h"

using ::testing::Return;
using ::testing::_;

namespace {

class EngineChannelMock : public EngineChannel {
  public:
    EngineChannelMock(const QString& group,
            ChannelOrientation defaultOrientation,
            EngineMixer* pEngineMixer)
            : EngineChannel(pEngineMixer->registerChannelGroup(group),
                      defaultOrientation,
                      nullptr,
                      /*isTalkoverChannel*/ false,
                      /*isPrimarydeck*/ true) {
    }

    void applyVolume(CSAMPLE* pBuff, const std::size_t bufferSize) {
        Q_UNUSED(pBuff);
        Q_UNUSED(bufferSize);
    }

    MOCK_METHOD(ActiveState, updateActiveState, (), (override));
    MOCK_METHOD(bool, isActive, (), (override));
    MOCK_METHOD(bool, isMainMixEnabled, (), (override, const));
    MOCK_METHOD(bool, isPflEnabled, (), (override, const));
    MOCK_METHOD(void, process, (CSAMPLE * pInOut, const std::size_t bufferSize), (override));
    MOCK_METHOD(void, collectFeatures, (GroupFeatureState * pGroupFeatures), (override, const));
    MOCK_METHOD(void, postProcess, (const std::size_t bufferSize), (override));
};

class EngineMixerTest
        : public BaseSignalPathTest,
          public testing::WithParamInterface<std::tuple<int, bool>> {
  protected:
    void assertMainBufferMatchesGolden(const QString& testName) {
        assertBufferMatchesReference(m_pEngineMixer->getMainBuffer(),
                QStringLiteral("%1-main").arg(testName));
    };

    void assertHeadphoneBufferMatchesGolden(const QString& testName) {
        assertBufferMatchesReference(m_pEngineMixer->getHeadphoneBuffer(),
                QStringLiteral("%1-headphone").arg(testName));
    };
    void assertBuffers() {
        QString testname = QString(::testing::UnitTest::GetInstance()->current_test_info()->name());
        assertMainBufferMatchesGolden(testname);
        assertHeadphoneBufferMatchesGolden(testname);
    }

    // this contains all the ugliness...
    std::pair<EngineChannelMock*, std::span<const CSAMPLE>> makeChannel(
            const QString& group, float bufferInitValue) {
        auto pChannelOwner = std::make_unique<EngineChannelMock>(
                group, EngineChannel::CENTER, m_pEngineMixer);
        auto* pChannel = pChannelOwner.get();
        m_pEngineMixer->addChannel(std::move(pChannelOwner));

        // Pretend that the channel processed the buffer by filling it with values
        auto buffer = m_pEngineMixer->getChannelBuffer(group);
        SampleUtil::fill(const_cast<CSAMPLE*>(buffer.data()), bufferInitValue, buffer.size());
        return {pChannel, buffer};
    }

  public:
    static std::string nameGenerator(
            const testing::TestParamInfo<EngineMixerTest::ParamType>& info) {
        auto [channelCount, isPfl] = info.param;
        std::string name;
        switch (channelCount) {
        case 1:
            name = "Single";
            break;
        case 2:
            name = "Two";
            break;
        case 3:
            name = "Three";
            break;
        }
        name += "Channel";
        if (isPfl) {
            name += "PFL";
        }
        return name;
    };
};

INSTANTIATE_TEST_SUITE_P(EngineMixerTestSuite,
        EngineMixerTest,
        testing::Combine(testing::Values(1, 2, 3), testing::Bool()),
        EngineMixerTest::nameGenerator);

TEST_P(EngineMixerTest, OutputWorks) {
    const auto [channelCount, isPfl] = GetParam();

    std::vector<std::pair<EngineChannelMock*, std::span<const CSAMPLE>>> channels;
    channels.reserve(channelCount);
    for (int i = 1; i <= channelCount; ++i) {
        QString group = QStringLiteral("[Test%1]").arg(i);
        CSAMPLE bufferInitValue = i * 0.1f;
        channels.push_back(makeChannel(group, bufferInitValue));
    }

    for (auto [pChannel, buffer] : channels) {
        // Instruct the mock to claim it is active and main
        EXPECT_CALL(*pChannel, updateActiveState())
                .Times(1)
                .WillOnce(Return(EngineChannel::ActiveState::Active));
        // behavior needs to differ slightly depending on whether channel is PFL
        if (isPfl) {
            EXPECT_CALL(*pChannel, isActive())
                    .Times(2)
                    .WillRepeatedly(Return(true));
        } else {
            EXPECT_CALL(*pChannel, isActive())
                    .Times(1)
                    .WillOnce(Return(true));
        }
        EXPECT_CALL(*pChannel, isMainMixEnabled())
                .Times(1)
                .WillOnce(Return(true));
        EXPECT_CALL(*pChannel, isPflEnabled())
                .Times(1)
                .WillOnce(Return(isPfl));
        EXPECT_CALL(*pChannel, collectFeatures(_))
                .Times(1);
        EXPECT_CALL(*pChannel, postProcess(static_cast<int>(buffer.size())))
                .Times(1);

        // Instruct the mock to just return when process() gets called.
        EXPECT_CALL(*pChannel, process(_, static_cast<int>(buffer.size())))
                .Times(1)
                .WillOnce(Return());
    }

    m_pEngineMixer->process(static_cast<int>(channels.at(0).second.size()));

    assertBuffers();
}

class EngineMixerPreviewSoloTest : public EngineMixerTest {
  protected:
    /// The headphone level after the ramps have ended.
    CSAMPLE headphones(bool solo) {
        ControlObject::set(ConfigKey(m_sMainGroup, "headphone_preview_solo"), solo ? 1 : 0);
        CSAMPLE left = 0;
        for (int i = 0; i < 3; ++i) {
            m_pEngineMixer->process(1024);
            const auto buffer = m_pEngineMixer->getHeadphoneBuffer();
            left = buffer[1000];
            m_right = buffer[1001];
            m_main = m_pEngineMixer->getMainBuffer()[1000];
        }
        return left;
    }
    CSAMPLE m_right{0};
    CSAMPLE m_main{0};
};

INSTANTIATE_TEST_SUITE_P(PreviewSolo,
        EngineMixerPreviewSoloTest,
        testing::Values(std::tuple(2, false), std::tuple(2, true)));

TEST_P(EngineMixerPreviewSoloTest, OnlyThePreviewDeckAndBackAgain) {
    const auto [pDeck, deckBuffer] = makeChannel(QStringLiteral("[Test1]"), 0.1f);
    const auto [pPreview, previewBuffer] =
            makeChannel(QStringLiteral("[PreviewDeck7]"), 0.3f);
    for (auto* pChannel : {pDeck, pPreview}) {
        EXPECT_CALL(*pChannel, updateActiveState())
                .WillRepeatedly(Return(EngineChannel::ActiveState::Active));
        EXPECT_CALL(*pChannel, isActive()).WillRepeatedly(Return(true));
        EXPECT_CALL(*pChannel, isMainMixEnabled()).WillRepeatedly(Return(pChannel == pDeck));
        EXPECT_CALL(*pChannel, isPflEnabled()).WillRepeatedly(Return(true));
        EXPECT_CALL(*pChannel, collectFeatures(_)).Times(testing::AnyNumber());
        EXPECT_CALL(*pChannel, postProcess(_)).Times(testing::AnyNumber());
        EXPECT_CALL(*pChannel, process(_, _)).Times(testing::AnyNumber());
    }
    // Main mix in the headphones as well, with and without head split.
    const auto [unused, split] = GetParam();
    Q_UNUSED(unused);
    ControlObject::set(ConfigKey(m_sMainGroup, "headMix"), 0.0);
    ControlObject::set(ConfigKey(m_sMainGroup, "headSplit"), split ? 1.0 : 0.0);

    const CSAMPLE before = headphones(false);
    const CSAMPLE rightBefore = m_right;
    const CSAMPLE mainBefore = m_main;
    EXPECT_GT(mainBefore, 0);

    const CSAMPLE solo = headphones(true);
    EXPECT_NEAR(0.3f, solo, 1e-4);
    EXPECT_NEAR(0.3f, m_right, 1e-4);
    // The audience does not notice.
    EXPECT_FLOAT_EQ(mainBefore, m_main);

    EXPECT_FLOAT_EQ(before, headphones(false));
    EXPECT_FLOAT_EQ(rightBefore, m_right);
    EXPECT_FLOAT_EQ(mainBefore, m_main);
}

} // namespace
