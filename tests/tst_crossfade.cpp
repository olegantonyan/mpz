#include <QtTest>

#include "playback/gapless/crossfade.h"

#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace Crossfade = Playback::Gapless::Crossfade;

namespace {
  QAudioFormat format(QAudioFormat::SampleFormat sf, int channels = 1) {
    QAudioFormat f;
    f.setSampleRate(44100);
    f.setChannelCount(channels);
    f.setSampleFormat(sf);
    return f;
  }

  Track albumTrack(const QString &album, const QString &album_artist, quint16 number, const QString &disc) {
    Track t("/m/x.flac", 0, "Artist", album, "Title", number, 2000, 300000, 2, 1000, 44100);
    t.setAlbumArtist(album_artist);
    t.setDiscNumber(disc);
    return t;
  }
}

class TestCrossfade : public QObject {
  Q_OBJECT
private slots:
  void defaultsAreOff();
  void windowSeconds();
  void equalPowerEndpointsAndMidpoint();
  void mixRampSumsAtFullVolume();
  void replayGainAppliesPerSource();
  void int16ClampsAndStaysNearExact();
  void int32Clamps();
  void floatClamps();
  void unsupportedFormatsAreUntouched();
  void nextAlbumTrack_data();
  void nextAlbumTrack();
  void mixRampOverlap();
};

void TestCrossfade::defaultsAreOff() {
  const Crossfade::Settings s;
  QVERIFY(!s.enabled());
  QVERIFY(!s.mixRampEnabled());
  QCOMPARE(s.mixramp_db, -17);
  Crossfade::Settings mixramp_only;
  mixramp_only.mixramp = true;
  QVERIFY(!mixramp_only.mixRampEnabled());
}

void TestCrossfade::windowSeconds() {
  Crossfade::Settings s;
  QCOMPARE(s.windowSeconds(), 0);
  s.seconds = 5;
  QCOMPARE(s.windowSeconds(), 5);
  s.mixramp = true;
  QCOMPARE(s.windowSeconds(), 2 * Crossfade::kMixRampWindowSeconds);
}

void TestCrossfade::equalPowerEndpointsAndMidpoint() {
  Crossfade::Mixer mixer;
  const QAudioFormat f = format(QAudioFormat::Float);

  std::vector<float> out{1.0f};
  std::vector<float> in{1.0f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1, f, 0, 100, 0, 0, false);
  QCOMPARE(out[0], 1.0f);

  out = {0.5f};
  in = {0.5f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1, f, 50, 100, 0, 0, false);
  QVERIFY(std::fabs(out[0] - 0.5f * std::sqrt(2.0f)) < 1e-6f);

  out = {0.25f};
  in = {0.0f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1, f, 50, 100, 0, 0, false);
  const float g = out[0] / 0.25f;
  QVERIFY(std::fabs(g * g * 2.0f - 1.0f) < 1e-5f);

  out = {0.0f};
  in = {0.5f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1, f, 100, 100, 0, 0, false);
  QVERIFY(std::fabs(out[0] - 0.5f) < 1e-6f);
}

void TestCrossfade::mixRampSumsAtFullVolume() {
  Crossfade::Mixer mixer;
  std::vector<float> out{0.25f, -0.1f};
  const std::vector<float> in{0.25f, -0.2f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1,
            format(QAudioFormat::Float, 2), 50, 100, 0, 0, true);
  QVERIFY(std::fabs(out[0] - 0.5f) < 1e-6f);
  QVERIFY(std::fabs(out[1] + 0.3f) < 1e-6f);
}

void TestCrossfade::replayGainAppliesPerSource() {
  Crossfade::Mixer mixer;
  std::vector<float> out{0.5f};
  const std::vector<float> in{0.5f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1,
            format(QAudioFormat::Float), 0, 100, -6.0206, -200, true);
  QVERIFY(std::fabs(out[0] - 0.25f) < 1e-4f);
}

void TestCrossfade::int16ClampsAndStaysNearExact() {
  Crossfade::Mixer mixer;
  std::vector<int16_t> out{30000, 1000};
  const std::vector<int16_t> in{30000, 0};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 2,
            format(QAudioFormat::Int16), 0, 100, 0, 0, true);
  QCOMPARE(out[0], int16_t(32767));
  QVERIFY(std::abs(out[1] - 1000) <= 1);
}

void TestCrossfade::int32Clamps() {
  Crossfade::Mixer mixer;
  std::vector<int32_t> out{-2000000000, 123456};
  const std::vector<int32_t> in{-2000000000, 0};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 2,
            format(QAudioFormat::Int32), 0, 100, 0, 0, true);
  QCOMPARE(out[0], std::numeric_limits<int32_t>::min());
  QCOMPARE(out[1], int32_t(123456));
}

void TestCrossfade::floatClamps() {
  Crossfade::Mixer mixer;
  std::vector<float> out{0.9f};
  const std::vector<float> in{0.9f};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1,
            format(QAudioFormat::Float), 0, 100, 0, 0, true);
  QCOMPARE(out[0], 1.0f);
}

void TestCrossfade::unsupportedFormatsAreUntouched() {
  QVERIFY(!Crossfade::supportsFormat(QAudioFormat::UInt8));
  QVERIFY(!Crossfade::supportsFormat(QAudioFormat::Unknown));
  QVERIFY(Crossfade::supportsFormat(QAudioFormat::Int16));

  Crossfade::Mixer mixer;
  std::vector<uint8_t> out{10};
  const std::vector<uint8_t> in{200};
  mixer.mix(reinterpret_cast<char *>(out.data()), reinterpret_cast<const char *>(in.data()), 1,
            format(QAudioFormat::UInt8), 0, 100, 0, 0, true);
  QCOMPARE(out[0], uint8_t(10));
}

void TestCrossfade::nextAlbumTrack_data() {
  QTest::addColumn<Track>("current");
  QTest::addColumn<Track>("next");
  QTest::addColumn<bool>("expected");

  QTest::newRow("N to N+1") << albumTrack("A", "X", 3, "1") << albumTrack("A", "X", 4, "1") << true;
  QTest::newRow("skips a track") << albumTrack("A", "X", 3, "1") << albumTrack("A", "X", 5, "1") << false;
  QTest::newRow("backwards") << albumTrack("A", "X", 4, "1") << albumTrack("A", "X", 3, "1") << false;
  QTest::newRow("disc rollover") << albumTrack("A", "X", 12, "1/2") << albumTrack("A", "X", 1, "2/2") << true;
  QTest::newRow("no disc tags") << albumTrack("A", "X", 1, "") << albumTrack("A", "X", 2, "") << true;
  QTest::newRow("other album") << albumTrack("A", "X", 1, "") << albumTrack("B", "X", 2, "") << false;
  QTest::newRow("empty album") << albumTrack("", "X", 1, "") << albumTrack("", "X", 2, "") << false;
  QTest::newRow("album artist differs") << albumTrack("A", "X", 1, "") << albumTrack("A", "Y", 2, "") << false;
  QTest::newRow("one album artist missing") << albumTrack("A", "X", 1, "") << albumTrack("A", "", 2, "") << true;
  QTest::newRow("no track numbers") << albumTrack("A", "X", 0, "") << albumTrack("A", "X", 0, "") << false;
}

void TestCrossfade::nextAlbumTrack() {
  QFETCH(Track, current);
  QFETCH(Track, next);
  QFETCH(bool, expected);
  QCOMPARE(Crossfade::isNextAlbumTrack(current, next), expected);
}

void TestCrossfade::mixRampOverlap() {
  QCOMPARE(Crossfade::mixRampOverlapSeconds(3.0, 4.0), 6.0);
  QCOMPARE(Crossfade::mixRampOverlapSeconds(0.3, 0.5), 0.0);
  QCOMPARE(Crossfade::mixRampOverlapSeconds(0.0, 0.0), 0.0);
}

QTEST_GUILESS_MAIN(TestCrossfade)
#include "tst_crossfade.moc"
