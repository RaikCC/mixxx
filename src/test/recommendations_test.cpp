#include <gtest/gtest.h>

#include <QSqlDatabase>
#include <QSqlError>
#include <QSqlQuery>
#include <QTemporaryDir>
#include <atomic>

#include "library/recommendations/phraseatlas.h"
#include "library/recommendations/phraseatlasindex.h"
#include "library/recommendations/phraseblocks.h"
#include "library/librarycontrol.h"
#include "library/recommendations/phrasematchmarks.h"
#include "library/recommendations/phrasepairs.h"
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

TEST(PhraseBlocksTest, TargetIsEveryIntroOrTheFirstGroove) {
    QList<PhraseSpan> phrases{span(PhraseType::Drop, 0, 32),
            span(PhraseType::Groove, 32, 64),
            span(PhraseType::Groove, 64, 96),
            span(PhraseType::Drop, 96, 128),
            span(PhraseType::Groove, 128, 160)};
    auto target = buildTargetBlocks(phrases, kBeat);
    ASSERT_EQ(1, target.size());
    EXPECT_EQ(PhraseType::Groove, target[0].type);
    EXPECT_DOUBLE_EQ(32 * kBeat, target[0].startFrame());
    EXPECT_EQ(2, target[0].phrases.size());

    phrases.append(span(PhraseType::Intro, 160, 192));
    target = buildTargetBlocks(phrases, kBeat);
    ASSERT_EQ(1, target.size());
    EXPECT_EQ(PhraseType::Intro, target[0].type);

    EXPECT_TRUE(buildTargetBlocks({span(PhraseType::Drop, 0, 32)}, kBeat).isEmpty());
}

TEST(PhraseIndexTest, FindsThePhraseWithinAMillisecond) {
    PhraseIndex index;
    index.insert(1, 100000, 200000, 7);
    index.insert(1, 200000, 300000, 8);
    index.insert(2, 100000, 200000, 9);
    EXPECT_EQ(3, index.size());
    EXPECT_EQ(7, index.find(1, 100000.0, 200000.0));
    EXPECT_EQ(9, index.find(2, 100000.0, 200000.0));
    EXPECT_EQ(-1, index.find(3, 100000.0, 200000.0));

    // One step of the beatgrid and back is a frame off, on either side.
    EXPECT_EQ(7, index.find(1, 99999.0, 199999.0));
    EXPECT_EQ(7, index.find(1, 100044.4, 199956.0));
    EXPECT_EQ(-1, index.find(1, 100045.0, 200000.0));
    EXPECT_EQ(-1, index.find(1, 100000.0, 199955.0));
    // A single step is a change: 5 ms, 220.5 frames at 44.1 kHz.
    EXPECT_EQ(-1, index.find(1, 99779.0, 199779.0));

    index.clear();
    EXPECT_EQ(0, index.size());
    EXPECT_FALSE(index.contains(1, 100000.0, 200000.0));
}

TEST(PhraseIndexTest, TheClosestPhraseCounts) {
    PhraseIndex index;
    index.insert(1, 100000, 200000, 7);
    index.insert(1, 100030, 200030, 8);
    EXPECT_EQ(7, index.find(1, 100010.0, 200010.0));
    EXPECT_EQ(8, index.find(1, 100020.0, 200020.0));
}

TEST(PhraseIndexTest, RoundsLikePython) {
    PhraseIndex index;
    index.insert(1, 0, 1000, 7);
    // Halves to even: 44.5 is 44, 45.5 would be 46.
    EXPECT_EQ(7, index.find(1, 44.5, 1000.0));
    EXPECT_EQ(-1, index.find(1, 45.5, 1000.0));
    EXPECT_EQ(7, index.find(1, -44.4, 1000.0));
}

TEST(LibraryFocusTest, ButtonIsOneStep) {
    // A button that is mapped directly: pressed and released.
    EXPECT_EQ(1, LibraryControl::focusSteps(127.0));
    EXPECT_EQ(0, LibraryControl::focusSteps(0.0));
    EXPECT_EQ(1, LibraryControl::focusSteps(1.0));
    EXPECT_EQ(-1, LibraryControl::focusSteps(-1.0));
    EXPECT_EQ(3, LibraryControl::focusSteps(3.0));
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

TEST(PhraseThumbsTest, ContextIsKept) {
    PhraseThumbs thumbs;
    const ThumbEnd source{1, 0, 100, "a"};
    const ThumbEnd intro{2, 0, 100, "b"};
    thumbs.set(source, intro, Thumb::Up, QJsonObject{{"tab", "layer"}});
    PhraseThumbs loaded;
    ASSERT_TRUE(loaded.fromJson(thumbs.toJson()));
    // Another thumb does not touch it.
    loaded.set(source, ThumbEnd{3, 0, 100, "c"}, Thumb::Down);
    EXPECT_TRUE(loaded.toJson().contains("\"tab\": \"layer\""));
    // A new one for the same transition replaces it.
    loaded.set(source, intro, Thumb::Up, QJsonObject{{"tab", "blend"}});
    EXPECT_FALSE(loaded.toJson().contains("layer"));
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
    EXPECT_EQ(1, atlas.index().find(7, 0.0, 1000.0));

    PhraseAtlasIndex::set(atlas.index());
    const TrackId trackId(QVariant(7));
    const Phrase known(PhraseType::Intro, audio::FramePos(0), audio::FramePos(1000));
    const Phrase moved(PhraseType::Intro, audio::FramePos(220), audio::FramePos(1220));
    const Phrase movedBack(PhraseType::Intro, audio::FramePos(-1), audio::FramePos(999));
    EXPECT_FALSE(PhraseAtlasIndex::isMissing(trackId, known));
    EXPECT_FALSE(PhraseAtlasIndex::isMissing(trackId, movedBack));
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

    // A block that is not in the atlas has no match. One step of the beatgrid
    // away is not in there, a millisecond would be (PhraseIndex).
    const PhraseBlock unknown{PhraseType::Intro, 1, {{PhraseType::Intro, 220, 1220}}};
    EXPECT_FALSE(matchBlocks(table, atlas.index(), 1, outro, 3, unknown));
}

TEST_F(PhraseAtlasTest, RolesAndKeysOfPhrases) {
    // 32 beats each.
    constexpr double kPhrase = 32 * kBeat;
    const auto range = [&](int i, PhraseType type) {
        return PhraseSpan{type, i * kPhrase, (i + 1) * kPhrase};
    };
    exec("CREATE TABLE pegel (phrase_id integer, signal text, lufs real)");
    exec("CREATE TABLE tonart (phrase_id integer, signal text, staerke real, korr24 blob)");
    const auto addKey = [&](int id, const QString& signal, double strength, int best) {
        KeyProfile profile{};
        profile[best] = 1.f;
        QSqlQuery query(m_db);
        query.prepare("INSERT INTO tonart VALUES (?, ?, ?, ?)");
        query.addBindValue(id);
        query.addBindValue(signal);
        query.addBindValue(strength);
        query.addBindValue(QByteArray(
                reinterpret_cast<const char*>(profile.data()), sizeof(profile)));
        ASSERT_TRUE(query.exec());
    };
    const auto addLevels = [&](int id, const QString& drums, const QString& bass, const QString& vocals) {
        exec(QStringLiteral("INSERT INTO pegel VALUES (%1,'drums',%2),"
                            "(%1,'bass',%3),(%1,'vocals',%4)")
                        .arg(QString::number(id), drums, bass, vocals));
    };
    for (int i = 0; i < 6; ++i) {
        exec(QStringLiteral("INSERT INTO phrase VALUES (%1, 7, %2, %3, 1)")
                        .arg(i + 1)
                        .arg(static_cast<int>(i * kPhrase))
                        .arg(static_cast<int>((i + 1) * kPhrase)));
        addVector(i + 1, "mert2", QByteArray(24 * 1024 * 2, 1));
        addVector(i + 1, "clap2", QByteArray(960 * 4, 1));
    }
    addLevels(1, "NULL", "-45", "-20");  // quiet buildup, key unclear
    addLevels(2, "-18", "-19", "-22");   // groove
    addLevels(3, "-18", "-19", "-22");   // not a groove by type
    addLevels(4, "-40", "-20", "-40");   // breakdown with bass
    addLevels(5, "-30", "-60", "NULL");  // trim: never
    // Phrase 6 has no stems.
    addKey(1, "ohne_drums", 0.4, 3);
    addKey(2, "ohne_drums", 0.8, 7);
    addKey(2, "master", 0.9, 1); // without drums takes precedence
    addKey(6, "master", 0.4, 9);

    PhraseAtlas atlas;
    ASSERT_EQ(PhraseAtlas::Status::Ok, atlas.load(m_path, m_cancel));
    const auto phrases = analyzePhrases(7,
            {range(5, PhraseType::Breakdown),
                    range(0, PhraseType::Buildup),
                    range(1, PhraseType::Groove),
                    range(2, PhraseType::Bridge),
                    range(3, PhraseType::Breakdown),
                    range(4, PhraseType::Trim)},
            kBeat,
            atlas);
    ASSERT_EQ(6, phrases.size());
    EXPECT_EQ(PhraseRole::Quiet, phrases[0].traits.role);
    EXPECT_EQ(PhraseRole::Groove, phrases[1].traits.role);
    EXPECT_EQ(PhraseRole::None, phrases[2].traits.role);
    EXPECT_EQ(PhraseRole::None, phrases[3].traits.role);
    EXPECT_EQ(PhraseRole::None, phrases[4].traits.role);
    EXPECT_EQ(PhraseRole::Quiet, phrases[5].traits.role);
    EXPECT_EQ(2, phrases[5].block.firstNumber);
    EXPECT_TRUE(phrases[0].traits.hasVocals);
    EXPECT_FALSE(phrases[3].traits.hasVocals);

    EXPECT_EQ(KeyOrigin::Neighbours, phrases[0].traits.keyOrigin);
    EXPECT_EQ(8, phrases[0].traits.keyId());
    EXPECT_EQ(KeyOrigin::Phrase, phrases[1].traits.keyOrigin);
    EXPECT_EQ(8, phrases[1].traits.keyId());
    EXPECT_EQ(KeyOrigin::Uncertain, phrases[5].traits.keyOrigin);
    EXPECT_EQ(10, phrases[5].traits.keyId());
    EXPECT_FALSE(phrases[4].traits.keyOrigin == KeyOrigin::Phrase);
    EXPECT_NEAR(1.0, *keyFit(phrases[1].traits, phrases[1].traits), 1e-5);
    EXPECT_FALSE(keyFit(phrases[1].traits, PhraseTraits()));

    // A fill of 8 beats is too short to mix over.
    const auto fill = analyzePhrases(
            7, {{PhraseType::Groove, 0, 8 * kBeat}}, kBeat, atlas);
    EXPECT_TRUE(fill[0].traits.isShort);
    // An intro with drums; phrase 2 has the levels.
    const auto intro = analyzePhrases(7, {range(1, PhraseType::Intro)}, kBeat, atlas);
    EXPECT_EQ(PhraseRole::Beat, intro[0].traits.role);
    EXPECT_FALSE(phrases[1].traits.isShort);
}

TEST_F(PhraseAtlasTest, CompareEqualsTheTable) {
    addPhrase(1, 1, 0, 1, 0, 1, 0);
    addPhrase(2, 2, 0, 0.9f, 0.1f, 0, 1);
    addPhrase(3, 3, 0, -1, 0.5f, 1, 0.1f);
    PhraseAtlas atlas;
    ASSERT_EQ(PhraseAtlas::Status::Ok, atlas.load(m_path, m_cancel));
    // An atlas without levels and keys is fine.
    EXPECT_TRUE(atlas.sounds().isEmpty());
    const auto pairs = atlas.compare({1}, {2, 3}, m_cancel);
    ASSERT_EQ(2u, pairs.size());
    EXPECT_GT(pairs[0].mert, pairs[1].mert);
    EXPECT_LT(pairs[0].clap, pairs[1].clap);
    ASSERT_TRUE(atlas.fetchVectors({1, 2}, m_cancel));
    const auto* pA = atlas.vector(Model::Mert, 1);
    const auto* pB = atlas.vector(Model::Mert, 2);
    float sum = 0.f;
    for (size_t i = 0; i < pA->size(); ++i) {
        sum += (*pA)[i] * (*pB)[i];
    }
    EXPECT_NEAR(sum, pairs[0].mert, 1e-4);

    // A phrase that is added later gets the ranks it would have had.
    ASSERT_TRUE(atlas.fetchVectors({1, 2, 3}, m_cancel));
    SimilarityTable table;
    ASSERT_TRUE(table.build(atlas, {{1, 1}}, {{2, 2}, {3, 3}}, m_cancel));
    EXPECT_FALSE(table.rank(9, 2));
    table.setExtraSource(9, pairs);
    for (const int intro : {2, 3}) {
        EXPECT_NEAR(table.rank(1, intro)->mert, table.rank(9, intro)->mert, 0.26);
        EXPECT_NEAR(table.rank(1, intro)->clap, table.rank(9, intro)->clap, 0.26);
    }
    EXPECT_GT(table.rank(9, 2)->mert, table.rank(9, 3)->mert);
    m_cancel = true;
    EXPECT_TRUE(atlas.compare({1}, {2, 3}, m_cancel).empty());
}

TEST(PhraseMatchMarksTest, LoadedMarkStaysWithItsTrack) {
    const TrackId a(QVariant(1));
    const TrackId b(QVariant(2));
    PhraseMatchMarks::setSelected(PhraseMatchMarks::Mark{a, 100, 200});
    EXPECT_TRUE(PhraseMatchMarks::selected(a));
    EXPECT_FALSE(PhraseMatchMarks::selected(b));
    EXPECT_TRUE(PhraseMatchMarks::selected(a)->covers(110, 210));
    EXPECT_FALSE(PhraseMatchMarks::selected(a)->covers(200, 300));
    PhraseMatchMarks::setLoaded({a, 100, 200});
    PhraseMatchMarks::setLoaded({b, 300, 400});
    PhraseMatchMarks::setSelected(std::nullopt);
    EXPECT_FALSE(PhraseMatchMarks::selected(a));
    PhraseMatchMarks::retain({a});
    EXPECT_TRUE(PhraseMatchMarks::loaded(a));
    EXPECT_FALSE(PhraseMatchMarks::loaded(b));
    PhraseMatchMarks::retain({});
}

TEST(PhrasePairsTest, KindsAndBestPair) {
    EXPECT_EQ(PairKind::Blend, pairKind(PhraseRole::Quiet, PhraseRole::Quiet));
    EXPECT_EQ(PairKind::LayerOverSource, pairKind(PhraseRole::Groove, PhraseRole::Quiet));
    EXPECT_EQ(PairKind::LayerOverTarget, pairKind(PhraseRole::Quiet, PhraseRole::Groove));
    EXPECT_EQ(PairKind::Groove, pairKind(PhraseRole::Groove, PhraseRole::Groove));
    EXPECT_FALSE(pairKind(PhraseRole::None, PhraseRole::Groove));
    // Intros and outros with drums are only good to put something over.
    EXPECT_EQ(PairKind::LayerOverSource, pairKind(PhraseRole::Beat, PhraseRole::Quiet));
    EXPECT_EQ(PairKind::LayerOverTarget, pairKind(PhraseRole::Quiet, PhraseRole::Beat));
    EXPECT_FALSE(pairKind(PhraseRole::Beat, PhraseRole::Groove));
    EXPECT_FALSE(pairKind(PhraseRole::Groove, PhraseRole::Beat));

    QList<AnalyzedPhrase> sources(2);
    sources[0].block.phrases = {{PhraseType::Groove, 0, 100}};
    sources[1].block.phrases = {{PhraseType::Groove, 100, 200}};
    QList<AnalyzedPhrase> targets(4);
    for (int i = 0; i < 4; ++i) {
        targets[i].block.phrases = {
                {PhraseType::Groove, (3 - i) * 100.0, (4 - i) * 100.0}};
    }
    const QList<PhrasePair> pairs{
            {0, 0, PairKind::Groove, 0.9f, 0.99, 0.5, std::nullopt},
            {0, 1, PairKind::Groove, 0.8f, 0.95, 0.5, std::nullopt},
            {0, 2, PairKind::Groove, 0.2f, 0.50, 0.5, std::nullopt},
            {1, 1, PairKind::Groove, 0.7f, 0.93, 0.5, std::nullopt},
            {1, 3, PairKind::LayerOverSource, 1.0f, 0.0, 0.0, 0.99},
    };
    auto best = bestPair(pairs, PairKind::Groove, sources, targets, {});
    ASSERT_TRUE(best);
    EXPECT_EQ(0, best->pair.source);
    EXPECT_EQ(0, best->pair.target);
    EXPECT_EQ(QList<int>{1}, best->alsoFitting);
    // The phrase that is playing still counts, the one before does not.
    EXPECT_EQ(0, bestPair(pairs, PairKind::Groove, sources, targets, {99.0, {}})->pair.source);
    EXPECT_EQ(1, bestPair(pairs, PairKind::Groove, sources, targets, {100.0, {}})->pair.source);
    EXPECT_FALSE(bestPair(pairs, PairKind::Groove, sources, targets, {200.0, {}}));
    EXPECT_FALSE(bestPair(pairs, PairKind::Blend, sources, targets, {}));

    // Target 0 starts at 300, target 1 at 200, target 2 at 100.
    best = bestPair(pairs, PairKind::Groove, sources, targets, {{}, 250.0});
    EXPECT_EQ(1, best->pair.target);
    EXPECT_TRUE(best->alsoFitting.isEmpty());
    EXPECT_FALSE(bestPair(pairs, PairKind::Groove, sources, targets, {{}, 100.0}));

    // A chosen source phrase is the only one that counts.
    best = bestPair(pairs, PairKind::Groove, sources, targets, {{}, {}, false, 1});
    EXPECT_EQ(1, best->pair.source);
    // Short phrases only if wanted, except the chosen one.
    sources[0].traits.isShort = true;
    targets[0].traits.isShort = true;
    EXPECT_EQ(1, bestPair(pairs, PairKind::Groove, sources, targets, {})->pair.source);
    EXPECT_EQ(0, bestPair(pairs, PairKind::Groove, sources, targets, {{}, {}, true, {}})->pair.target);
    best = bestPair(pairs, PairKind::Groove, sources, targets, {{}, {}, false, 0});
    EXPECT_EQ(0, best->pair.source);
    EXPECT_EQ(1, best->pair.target);

    const RankScale scale({3.f, 1.f, 2.f, 4.f});
    EXPECT_DOUBLE_EQ(0.625, scale.rank(3.f));
    EXPECT_DOUBLE_EQ(1.0, scale.rank(9.f));
    EXPECT_DOUBLE_EQ(0.0, RankScale().rank(1.f));
    EXPECT_EQ(QList<int>({0, 2, 4}), spreadSample({0, 1, 2, 3, 4, 5}, 3));
}

TEST(PhraseBlocksTest, SingleBlockIsNotMerged) {
    const QList<PhraseSpan> phrases{{PhraseType::Outro, 200, 300},
            {PhraseType::Outro, 100, 200},
            {PhraseType::Drop, 0, 100}};
    const auto block = buildSingleBlock(phrases, 200);
    ASSERT_TRUE(block);
    EXPECT_EQ(PhraseType::Outro, block->type);
    EXPECT_EQ(2, block->firstNumber);
    EXPECT_EQ(1, block->phrases.size());
    EXPECT_FALSE(buildSingleBlock(phrases, 150));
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
