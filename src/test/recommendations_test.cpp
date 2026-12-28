#include <gtest/gtest.h>

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <atomic>

#include "library/recommendations/phraseatlas.h"
#include "library/recommendations/phraseatlasindex.h"
#include "library/recommendations/phraseblocks.h"
#include "library/recommendations/phrasethumbs.h"

using namespace mixxx;
using namespace mixxx::recommendations;

namespace {

constexpr double kBeat = 1000.0;

PhraseSpan span(PhraseType type, double startBeat, double endBeat) {
    return PhraseSpan{type, startBeat * kBeat, endBeat * kBeat};
}

TEST(PhraseBlocksTest, AdjoiningPhrasesAreOneBlock) {
    const auto blocks = buildPhraseBlocks({span(PhraseType::Outro, 64, 96),
                                                  span(PhraseType::Intro, 0, 32),
                                                  span(PhraseType::Outro, 32, 64)},
            PhraseType::Outro,
            kBeat);
    ASSERT_EQ(1, blocks.size());
    EXPECT_EQ(2, blocks[0].phrases.size());
    EXPECT_DOUBLE_EQ(32 * kBeat, blocks[0].startFrame());
    EXPECT_DOUBLE_EQ(96 * kBeat, blocks[0].endFrame());
}

TEST(PhraseBlocksTest, GapOfABeatOrAnotherPhraseSeparates) {
    const auto blocks = buildPhraseBlocks({span(PhraseType::Intro, 0, 32),
                                                  // less than a beat
                                                  span(PhraseType::Intro, 32.9, 64),
                                                  // a beat
                                                  span(PhraseType::Intro, 65, 96),
                                                  span(PhraseType::Break, 96, 96.5),
                                                  span(PhraseType::Intro, 96.5, 128)},
            PhraseType::Intro,
            kBeat);
    ASSERT_EQ(3, blocks.size());
    EXPECT_EQ(2, blocks[0].phrases.size());
    EXPECT_EQ(1, blocks[0].firstNumber);
    EXPECT_EQ(3, blocks[1].firstNumber);
    EXPECT_EQ(4, blocks[2].firstNumber);
}

TEST(PhraseBlocksTest, WithoutBeatgridOnlyTouchingPhrasesAdjoin) {
    const auto blocks = buildPhraseBlocks({span(PhraseType::Intro, 0, 32),
                                                  span(PhraseType::Intro, 32, 64),
                                                  span(PhraseType::Intro, 64.1, 96)},
            PhraseType::Intro,
            0.0);
    EXPECT_EQ(2, blocks.size());
}

TEST(PhraseBlocksTest, SourceIsEveryOutroOrTheLastGroove) {
    QList<PhraseSpan> phrases{span(PhraseType::Groove, 0, 32),
            span(PhraseType::Drop, 32, 64),
            span(PhraseType::Groove, 64, 96),
            span(PhraseType::Groove, 96, 128)};
    auto source = buildSourceBlocks(phrases, kBeat);
    EXPECT_TRUE(source.isGrooveFallback);
    ASSERT_EQ(1, source.blocks.size());
    EXPECT_DOUBLE_EQ(64 * kBeat, source.blocks[0].startFrame());
    EXPECT_EQ(2, source.blocks[0].phrases.size());

    phrases.append(span(PhraseType::Outro, 128, 160));
    phrases.append(span(PhraseType::Drop, 160, 192));
    phrases.append(span(PhraseType::Outro, 192, 224));
    source = buildSourceBlocks(phrases, kBeat);
    EXPECT_FALSE(source.isGrooveFallback);
    EXPECT_EQ(2, source.blocks.size());

    source = buildSourceBlocks({span(PhraseType::Drop, 0, 32)}, kBeat);
    EXPECT_TRUE(source.blocks.isEmpty());
    EXPECT_FALSE(source.isGrooveFallback);
}

TEST(PhraseKeyTest, RoundsLikePython) {
    EXPECT_EQ(2, PhraseKey::fromFrames(1, 2.5, 4.0).startFrame);
    EXPECT_EQ(4, PhraseKey::fromFrames(1, 3.5, 4.0).startFrame);
    EXPECT_EQ(-2, PhraseKey::fromFrames(1, -1.6, 4.0).startFrame);
}

TEST(TempoFilterTest, DeviationAndSides) {
    EXPECT_NEAR(5.0, *tempoDeviationPercent(134.4, 128.0), 1e-9);
    EXPECT_FALSE(tempoDeviationPercent(0.0, 128.0));
    EXPECT_FALSE(tempoDeviationPercent(128.0, 0.0));

    EXPECT_TRUE(passesTempoFilter(6.0, TempoFilterMode::Both, 6.0));
    EXPECT_TRUE(passesTempoFilter(-6.0, TempoFilterMode::Both, 6.0));
    EXPECT_FALSE(passesTempoFilter(6.1, TempoFilterMode::Both, 6.0));
    EXPECT_TRUE(passesTempoFilter(3.0, TempoFilterMode::FasterOnly, 6.0));
    EXPECT_FALSE(passesTempoFilter(-3.0, TempoFilterMode::FasterOnly, 6.0));
    EXPECT_FALSE(passesTempoFilter(3.0, TempoFilterMode::SlowerOnly, 6.0));
    EXPECT_TRUE(passesTempoFilter(-3.0, TempoFilterMode::SlowerOnly, 6.0));
    // Equal tempo is neither faster nor slower: always in.
    EXPECT_TRUE(passesTempoFilter(0.0, TempoFilterMode::FasterOnly, 6.0));
    EXPECT_TRUE(passesTempoFilter(0.0, TempoFilterMode::SlowerOnly, 6.0));
    EXPECT_TRUE(passesTempoFilter(std::nullopt, TempoFilterMode::FasterOnly, 6.0));
}

TEST(PhraseThumbsTest, BelongsToOneCombination) {
    PhraseThumbs thumbs;
    const ThumbEnd outro{1, 1000, 2000, "A - \"One\""};
    const ThumbEnd otherOutro{1, 2000, 3000, {}};
    const ThumbEnd intro{2, 0, 1000, "B - Zwei ü"};
    thumbs.set(outro, intro, Thumb::Up);
    EXPECT_EQ(Thumb::Up, thumbs.get(outro, intro));
    EXPECT_EQ(Thumb::None, thumbs.get(otherOutro, intro));
    EXPECT_EQ(Thumb::None, thumbs.get(intro, outro));
    // The beatgrid was corrected, everything moved a little.
    EXPECT_EQ(Thumb::Up, thumbs.get({1, 1040, 2040, {}}, {2, -30, 970, {}}));

    thumbs.set(outro, intro, Thumb::Down);
    EXPECT_EQ(1, thumbs.size());
    EXPECT_EQ(Thumb::Down, thumbs.get(outro, intro));

    PhraseThumbs copy;
    ASSERT_TRUE(copy.fromJson(thumbs.toJson()));
    EXPECT_EQ(Thumb::Down, copy.get(outro, intro));
    EXPECT_EQ(thumbs.toJson(), copy.toJson());
    EXPECT_FALSE(copy.fromJson("not a thumbs file"));
    EXPECT_EQ(1, copy.size());

    thumbs.set(outro, intro, Thumb::None);
    EXPECT_EQ(0, thumbs.size());
}

TEST(PhraseThumbsTest, UnreadableFileIsMovedAside) {
    QTemporaryDir dir;
    const QString path = dir.filePath("thumbs.json");
    ASSERT_TRUE(PhraseThumbs::save(path, "{broken"));
    PhraseThumbs thumbs;
    thumbs.load(path);
    EXPECT_EQ(0, thumbs.size());
    EXPECT_FALSE(QFile::exists(path));
    EXPECT_EQ(1, QDir(dir.path()).entryList({"thumbs.json.unreadable-*"}).size());
}

/// Writes an atlas as atlas.py does.
class PhraseAtlasTest : public testing::Test {
  protected:
    void SetUp() override {
        m_path = m_dir.filePath("phrasen.db");
        m_db = QSqlDatabase::addDatabase("QSQLITE", "atlas-test");
        m_db.setDatabaseName(m_path);
        ASSERT_TRUE(m_db.open());
        exec("CREATE TABLE phrase (id integer primary key, track_id integer, "
             "start_f integer, ende_f integer, aktiv integer default 1)");
        exec("CREATE TABLE vektor (phrase_id integer, signal text, modell text, "
             "vec blob, primary key(phrase_id, signal, modell))");
    }
    void TearDown() override {
        m_db.close();
        m_db = QSqlDatabase();
        QSqlDatabase::removeDatabase("atlas-test");
    }
    void exec(const QString& sql) {
        QSqlQuery query(m_db);
        ASSERT_TRUE(query.exec(sql)) << query.lastError().text().toStdString();
    }
    void addVector(int id, const QString& model, const QByteArray& blob) {
        QSqlQuery query(m_db);
        query.prepare("INSERT INTO vektor VALUES (?, 'master', ?, ?)");
        query.addBindValue(id);
        query.addBindValue(model);
        query.addBindValue(blob);
        ASSERT_TRUE(query.exec());
    }
    /// A phrase whose sound points into the direction `x`, `y`.
    void addPhrase(int id, int trackId, int start, float mertX, float mertY, float clapX, float clapY) {
        exec(QStringLiteral("INSERT INTO phrase VALUES (%1, %2, %3, %4, 1)")
                        .arg(id)
                        .arg(trackId)
                        .arg(start)
                        .arg(start + 1000));
        std::vector<qfloat16> mert(24 * 1024, qfloat16(0.f));
        for (int layer = 0; layer < 24; ++layer) {
            mert[layer * 1024] = qfloat16(mertX);
            mert[layer * 1024 + 1] = qfloat16(mertY);
        }
        std::vector<float> clap(960, 0.f);
        clap[0] = clapX;
        clap[1] = clapY;
        addVector(id,
                "mert2",
                QByteArray(reinterpret_cast<const char*>(mert.data()),
                        mert.size() * sizeof(qfloat16)));
        addVector(id,
                "clap2",
                QByteArray(reinterpret_cast<const char*>(clap.data()),
                        clap.size() * sizeof(float)));
    }

    QTemporaryDir m_dir;
    QString m_path;
    QSqlDatabase m_db;
    std::atomic<bool> m_cancel{false};
};

TEST_F(PhraseAtlasTest, MissingAndBrokenFiles) {
    PhraseAtlas atlas;
    EXPECT_EQ(PhraseAtlas::Status::FileMissing,
            atlas.load(m_dir.filePath("nothing.db"), m_cancel));
    EXPECT_FALSE(atlas.isOutdated(m_dir.filePath("nothing.db")));
    EXPECT_TRUE(atlas.isOutdated(m_path));

    const QString broken = m_dir.filePath("broken.db");
    ASSERT_TRUE(PhraseThumbs::save(broken, QByteArray(5000, 'x')));
    EXPECT_EQ(PhraseAtlas::Status::Unreadable, atlas.load(broken, m_cancel));

    m_cancel = true;
    addPhrase(1, 1, 0, 1, 0, 1, 0);
    EXPECT_EQ(PhraseAtlas::Status::Cancelled, atlas.load(m_path, m_cancel));
    EXPECT_TRUE(atlas.isOutdated(m_path));
}

TEST_F(PhraseAtlasTest, OnlyPhrasesWithBothVectorsCount) {
    addPhrase(1, 7, 0, 1, 0, 1, 0);
    addPhrase(2, 7, 1000, 0, 1, 0, 1);
    addPhrase(3, 7, 2000, 1, 1, 1, 1);
    addPhrase(4, 7, 3000, 1, 1, 1, 1);
    exec("DELETE FROM vektor WHERE phrase_id=2 AND modell='clap2'");
    exec("UPDATE phrase SET aktiv=0 WHERE id=3");
    exec("UPDATE vektor SET vec=x'00' WHERE phrase_id=4 AND modell='mert2'");
    PhraseAtlas atlas;
    ASSERT_EQ(PhraseAtlas::Status::Ok, atlas.load(m_path, m_cancel));
    EXPECT_EQ(1, atlas.index().size());
    EXPECT_EQ(1, atlas.index().value(PhraseKey{7, 0, 1000}));

    PhraseAtlasIndex::set(atlas.index());
    const TrackId trackId(QVariant(7));
    const Phrase known(PhraseType::Intro, audio::FramePos(0), audio::FramePos(1000));
    const Phrase moved(PhraseType::Intro, audio::FramePos(10), audio::FramePos(1010));
    EXPECT_FALSE(PhraseAtlasIndex::isMissing(trackId, known));
    EXPECT_TRUE(PhraseAtlasIndex::isMissing(trackId, moved));
    EXPECT_FALSE(PhraseAtlasIndex::isMissing(TrackId(), moved));
    PhraseAtlasIndex::reset();
    EXPECT_FALSE(PhraseAtlasIndex::isMissing(trackId, moved));
}

TEST_F(PhraseAtlasTest, BestPairOfTwoBlocksCounts) {
    // Track 1: an outro of two phrases. Tracks 2 and 3: one intro each, of
    // which the second phrase of track 2 sounds like the first of the outro.
    addPhrase(1, 1, 0, 1, 0, 1, 0);
    addPhrase(2, 1, 1000, 0, 1, 0, 1);
    addPhrase(3, 2, 0, -1, -1, -1, -1);
    addPhrase(4, 2, 1000, 1, 0.05f, 1, 0.05f);
    addPhrase(5, 3, 0, -1, 0.5f, -1, 0.5f);
    PhraseAtlas atlas;
    ASSERT_EQ(PhraseAtlas::Status::Ok, atlas.load(m_path, m_cancel));
    ASSERT_TRUE(atlas.fetchVectors({1, 2, 3, 4, 5}, m_cancel));
    SimilarityTable table;
    ASSERT_TRUE(table.build(atlas, {{1, 1}, {2, 1}}, {{3, 2}, {4, 2}, {5, 3}}, m_cancel));

    const PhraseBlock outro{PhraseType::Outro,
            1,
            {{PhraseType::Outro, 0, 1000}, {PhraseType::Outro, 1000, 2000}}};
    const PhraseBlock intro2{PhraseType::Intro,
            1,
            {{PhraseType::Intro, 0, 1000}, {PhraseType::Intro, 1000, 2000}}};
    const PhraseBlock intro3{PhraseType::Intro, 1, {{PhraseType::Intro, 0, 1000}}};

    const auto match2 = matchBlocks(table, atlas.index(), 1, outro, 2, intro2);
    ASSERT_TRUE(match2);
    EXPECT_EQ(0, match2->sourceIndex);
    EXPECT_EQ(1, match2->introIndex);
    // The best of six pairs: better than five, half of itself.
    EXPECT_NEAR(5.5 / 6.0, match2->mert, 1e-6);
    EXPECT_NEAR(5.5 / 6.0, match2->clap, 1e-6);

    const auto match3 = matchBlocks(table, atlas.index(), 1, outro, 3, intro3);
    ASSERT_TRUE(match3);
    EXPECT_LT(match3->score(), match2->score());

    // A block that is not in the atlas has no match.
    const PhraseBlock unknown{PhraseType::Intro, 1, {{PhraseType::Intro, 5, 1005}}};
    EXPECT_FALSE(matchBlocks(table, atlas.index(), 1, outro, 3, unknown));
}

TEST(PhraseBlocksTest, AllBlocksOfATrack) {
    // Out of order, with a gap below one beat and one above.
    const QList<PhraseSpan> blocks = buildAllBlocks({{PhraseType::Drop, 3000, 4000},
                                                            {PhraseType::Intro, 0, 1000},
                                                            {PhraseType::Intro, 1050, 2000},
                                                            {PhraseType::Groove, 2000, 3000},
                                                            {PhraseType::Drop, 4500, 5000}},
            100);
    ASSERT_EQ(4, blocks.size());
    EXPECT_EQ(PhraseType::Intro, blocks[0].type);
    EXPECT_EQ(0, blocks[0].startFrame);
    EXPECT_EQ(2000, blocks[0].endFrame);
    EXPECT_EQ(PhraseType::Groove, blocks[1].type);
    EXPECT_EQ(3000, blocks[2].startFrame);
    EXPECT_EQ(4000, blocks[2].endFrame);
    EXPECT_EQ(4500, blocks[3].startFrame);
}

TEST(PhraseBlocksTest, LayoutLeavesRoomForEveryButton) {
    const QList<PhraseSpan> blocks{{PhraseType::Intro, 0, 100},
            {PhraseType::Groove, 100, 10000},
            {PhraseType::Outro, 10000, 10100}};
    const QList<int> edges = layoutBlocks(blocks, 100, 11);
    ASSERT_EQ(4, edges.size());
    EXPECT_EQ(0, edges[0]);
    EXPECT_EQ(100, edges[3]);
    EXPECT_GE(edges[1] - edges[0], 11);
    EXPECT_GE(edges[3] - edges[2], 11);
    EXPECT_GT(edges[2] - edges[1], 60);
    // Too narrow: all the same.
    EXPECT_EQ(QList<int>({0, 5, 10, 15}), layoutBlocks(blocks, 15, 11));
    EXPECT_TRUE(layoutBlocks({}, 100, 11).isEmpty());
    EXPECT_TRUE(layoutBlocks(blocks, 0, 11).isEmpty());
}

} // namespace
