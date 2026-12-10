#include "playback/gapless/engine.h"

#include "fixture.h"
#include <QTemporaryDir>
#include <QtTest>

using Playback::Gapless::Engine;

namespace {
  Track cue(const QString &path, quint32 begin, quint32 duration) {
    Track track(path, begin);
    track.setCue();
    track.setDuration(duration);
    return track;
  }

  bool startFile(Engine &engine, const Track &track) {
    engine.setTrack(track);
    // Exercise track boundaries with a ready device, independent of cold-start decoder timing.
    if (!QTest::qWaitFor([&] { return engine.findChild<QAudioSink *>() != nullptr; }, 5000)) {
      return false;
    }
    engine.play();
    return true;
  }
}

class TestGaplessTrackEnd : public QObject {
  Q_OBJECT
  QTemporaryDir dir;
  QString album, single;

private slots:
  void initTestCase() {
    if (QMediaDevices::defaultAudioOutput().isNull()) {
      QSKIP("Requires an audio output device");
    }
    QVERIFY(dir.isValid());
    album = dir.filePath("album.wav");
    single = dir.filePath("single.wav");
    QVERIFY(GuiTest::writeSilence(album, 60 * 44100));
    // 19846 frames at 44100 Hz cannot round-trip through whole microseconds.
    QVERIFY(GuiTest::writeSilence(single, 19846));
  }

  void sequentialCueThenAnotherFile() {
    Engine engine(32 * 1024 * 1024, 0);
    QSignalSpy next(&engine, &Engine::nextRequested);
    QSignalSpy finished(&engine, &Engine::trackFinished);
    QSignalSpy errors(&engine, &Engine::error);
    const auto first = cue(album, 100, 600);
    const auto second = cue(album, 700, 600);
    const Track last(single);
    QVector<Track> successors{second, last};
    connect(&engine, &Engine::aboutToFinish, this, [&] {
      if (!successors.isEmpty()) {
        engine.prepareNextTrack(successors.takeFirst());
      }
    });
    QVERIFY(startFile(engine, first));
    int advances = 0;
    for (const Track &successor : {second, last}) {
      ++advances;
      QTRY_COMPARE_WITH_TIMEOUT(next.count(), advances, 3000);
      engine.setTrack(successor);
      engine.play();
      QTRY_VERIFY_WITH_TIMEOUT(engine.positionMs() >= 100, 1500);
      QCOMPARE(next.count(), advances);
    }
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    QCOMPARE(next.count(), 2);
    QVERIFY(successors.isEmpty());
    QVERIFY(errors.isEmpty());
    engine.stop();
  }

  void droppedSuccessorAndSameCueReplay() {
    // Bound the cache so decoding pauses well before the end of the album.
    Engine engine(2 * 1024 * 1024, 0);
    QSignalSpy next(&engine, &Engine::nextRequested);
    QSignalSpy finished(&engine, &Engine::trackFinished);
    QSignalSpy errors(&engine, &Engine::error);
    const Track track = cue(album, 100, 451);
    const Track removed = cue(album, 551, 400);
    bool preparing_album = true;
    connect(&engine, &Engine::aboutToFinish, this, [&] {
      if (preparing_album) {
        engine.prepareNextTrack(track);
        preparing_album = false;
        return;
      }
      engine.prepareNextTrack(removed);
      engine.prepareNextTrack(Track());
    });
    QVERIFY(startFile(engine, Track(single)));
    QTRY_COMPARE_WITH_TIMEOUT(next.count(), 1, 3000);
    engine.setTrack(track);
    engine.play();
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    engine.setTrack(track);
    engine.play();
    QVERIFY(engine.positionMs() < 100);
    QTRY_VERIFY_WITH_TIMEOUT(engine.positionMs() >= 100, 3000);
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 2, 3000);
    QCOMPARE(next.count(), 1);
    QVERIFY(errors.isEmpty());
    engine.stop();
  }

  void stopAtEndCancelsQueuedAdvance() {
    Engine engine(256 * 1024, 0);
    QSignalSpy next(&engine, &Engine::nextRequested);
    QSignalSpy finished(&engine, &Engine::trackFinished);
    QSignalSpy errors(&engine, &Engine::error);
    connect(&engine, &Engine::positionChanged, this, [&](qint64 ms) {
      if (ms == 0 && engine.positionMs() >= 400) {
        engine.stop();
      }
    });
    const QString exact = dir.filePath("exact.wav");
    QVERIFY(GuiTest::writeSilence(exact, 22050));
    QVERIFY(startFile(engine, Track(exact)));
    QTRY_COMPARE_WITH_TIMEOUT(engine.state(), Playback::MediaPlayer::StoppedState, 3000);
    QCoreApplication::processEvents();
    QVERIFY(next.isEmpty());
    QVERIFY(finished.isEmpty());
    QVERIFY(errors.isEmpty());
  }

  void oddLengthFileDrains() {
    Engine engine(256 * 1024, 0);
    QSignalSpy next(&engine, &Engine::nextRequested);
    QSignalSpy finished(&engine, &Engine::trackFinished);
    QSignalSpy errors(&engine, &Engine::error);
    QVERIFY(startFile(engine, Track(single)));
    QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 3000);
    QVERIFY(next.isEmpty());
    QVERIFY(qAbs(engine.positionMs() - 450) <= 1);
    QVERIFY(errors.isEmpty());
    engine.stop();
  }
};

QTEST_MAIN(TestGaplessTrackEnd)
#include "tst_gaplesstrackend.moc"
