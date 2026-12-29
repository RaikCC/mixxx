#include "widget/phrasetimelinemarkers.h"

#include <gtest/gtest.h>

#include <cmath>

using namespace PhraseTimelineMarkers;

namespace {

TEST(PhraseTimelineMarkersTest, sizeIsAThirdWithinLimits) {
    EXPECT_EQ(20, size(60.0, 14));
    // The least size counts if a third is less.
    EXPECT_EQ(14, size(21.5, 14));
    // Never higher than the row.
    EXPECT_EQ(21, size(21.5, 40));
    EXPECT_EQ(0, size(0.5, 14));
}

TEST(PhraseTimelineMarkersTest, levelsAreWhatFitsInTheRow) {
    EXPECT_EQ(1, levels(21.5, 14));
    EXPECT_EQ(2, levels(28.0, 14));
    EXPECT_EQ(3, levels(60.0, 20));
    // One is always shown.
    EXPECT_EQ(1, levels(5.0, 14));
    EXPECT_EQ(1, levels(5.0, 0));
}

void expectSlot(const Slot& slot, qreal left, int level) {
    EXPECT_DOUBLE_EQ(left, slot.left);
    EXPECT_EQ(level, slot.level);
}

TEST(PhraseTimelineMarkersTest, hotcuesWithRoomStayAtTheTopWhereTheyAre) {
    const auto placed = place({0.0, 14.0, 40.5}, 14, 2);
    ASSERT_EQ(3, placed.size());
    expectSlot(placed[0], 0.0, 0);
    // Touching is not overlapping.
    expectSlot(placed[1], 14.0, 0);
    expectSlot(placed[2], 40.5, 0);
}

TEST(PhraseTimelineMarkersTest, overlappingHotcuesAreStacked) {
    // Below each other each keeps its own place.
    const auto placed = place({10.0, 15.0, 26.0}, 14, 2);
    ASSERT_EQ(3, placed.size());
    expectSlot(placed[0], 10.0, 0);
    expectSlot(placed[1], 15.0, 1);
    // The top is free again.
    expectSlot(placed[2], 26.0, 0);
}

TEST(PhraseTimelineMarkersTest, whatCannotBeStackedIsAttached) {
    // Three in the same place, room for two.
    auto placed = place({10.0, 10.0, 10.0}, 14, 2);
    ASSERT_EQ(3, placed.size());
    expectSlot(placed[0], 10.0, 0);
    expectSlot(placed[1], 10.0, 1);
    expectSlot(placed[2], 24.0, 0);

    // Room for one only. The one behind them is pushed on as well.
    placed = place({10.0, 10.0, 30.0, 60.0}, 14, 1);
    ASSERT_EQ(4, placed.size());
    expectSlot(placed[0], 10.0, 0);
    expectSlot(placed[1], 24.0, 0);
    expectSlot(placed[2], 38.0, 0);
    expectSlot(placed[3], 60.0, 0);
}

TEST(PhraseTimelineMarkersTest, noTwoHotcuesEverOverlap) {
    const QList<qreal> lefts = {-5.0, -4.0, 0.0, 3.3, 3.3, 3.4, 9.0, 21.0, 21.5, 80.0};
    for (int levels = 1; levels <= 4; ++levels) {
        const auto placed = place(lefts, 14, levels);
        ASSERT_EQ(lefts.size(), placed.size());
        for (int a = 0; a < placed.size(); ++a) {
            EXPECT_GE(placed[a].left, lefts[a]);
            EXPECT_LT(placed[a].level, levels);
            for (int b = 0; b < a; ++b) {
                if (placed[a].level == placed[b].level) {
                    EXPECT_GE(std::abs(placed[a].left - placed[b].left), 14.0 - 0.02)
                            << a << " and " << b << " with " << levels << " levels";
                }
            }
        }
    }
}

TEST(PhraseTimelineMarkersTest, labelMovesAsideForHotcues) {
    // Nothing in the way.
    EXPECT_DOUBLE_EQ(2.0, roomForLabel(2.0, 60.0, 40.0, {}).value());
    // One at the start of the phrase.
    EXPECT_DOUBLE_EQ(16.0, roomForLabel(2.0, 60.0, 40.0, {{0.0, 14.0}}).value());
    // One further back that does not reach the name.
    EXPECT_DOUBLE_EQ(2.0, roomForLabel(2.0, 60.0, 40.0, {{45.0, 59.0}}).value());
    // One in the middle of the name: behind it, if that fits.
    EXPECT_DOUBLE_EQ(36.0, roomForLabel(2.0, 80.0, 40.0, {{20.0, 34.0}}).value());
    EXPECT_FALSE(roomForLabel(2.0, 60.0, 40.0, {{20.0, 34.0}}).has_value());
    // Several, in any order.
    EXPECT_DOUBLE_EQ(44.0,
            roomForLabel(2.0, 90.0, 40.0, {{28.0, 42.0}, {0.0, 14.0}, {14.0, 28.0}}).value());
    // One in front of the phrase does not matter.
    EXPECT_DOUBLE_EQ(2.0, roomForLabel(2.0, 60.0, 40.0, {{-30.0, -16.0}}).value());
}

} // namespace
