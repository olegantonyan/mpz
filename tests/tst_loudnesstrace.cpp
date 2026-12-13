#include <QtTest>

#include "playback/gapless/loudnesstrace.h"

#include <cmath>
#include <cstdint>
#include <vector>

using Playback::Gapless::LoudnessTrace;

namespace {
  constexpr int kRate = 44100;
  constexpr double kPi = 3.14159265358979323846;

  QAudioFormat format(QAudioFormat::SampleFormat sf) {
    QAudioFormat f;
    f.setSampleRate(kRate);
    f.setChannelCount(2);
    f.setSampleFormat(sf);
    return f;
  }

  // Stereo float: `silence_before` s of silence, `tone` s of a 1 kHz sine at `amplitude`, then `silence_after` s.
  std::vector<float> signal(double silence_before, double tone, double silence_after, double amplitude = 0.5) {
    const qint64 a = qint64(silence_before * kRate);
    const qint64 b = a + qint64(tone * kRate);
    const qint64 n = b + qint64(silence_after * kRate);
    std::vector<float> out(static_cast<size_t>(n * 2), 0.0f);
    for (qint64 i = a; i < b; i++) {
      const float v = static_cast<float>(amplitude * std::sin(2.0 * kPi * 1000.0 * double(i) / kRate));
      out[static_cast<size_t>(i * 2)] = v;
      out[static_cast<size_t>(i * 2 + 1)] = v;
    }
    return out;
  }

  void addFloat(LoudnessTrace &trace, const std::vector<float> &pcm, qint64 first_frame = 0) {
    trace.add(format(QAudioFormat::Float), first_frame, reinterpret_cast<const char *>(pcm.data()),
              qint64(pcm.size() / 2));
  }
}

class TestLoudnessTrace : public QObject {
  Q_OBJECT
private slots:
  void quietHeadFindsTheOnset();
  void quietTailFindsTheFadeOut();
  void levelNeverReached();
  void uncoveredIsUnavailable();
  void tailNeedsTheWholeWindow();
  void discontinuityRestarts();
  void addInPiecesMatchesOneAdd();
  void int16AndInt32Agree();
  void unsupportedFormatAnalyzesNothing();
  void moveTransfersTheTrace();
};

void TestLoudnessTrace::quietHeadFindsTheOnset() {
  LoudnessTrace trace;
  addFloat(trace, signal(3.0, 5.0, 0.0));
  const LoudnessTrace::Quiet q = trace.quietHead(0, -17.0, 8 * kRate);
  QCOMPARE(q.kind, LoudnessTrace::Quiet::Found);
  QVERIFY2(std::fabs(q.seconds - 3.0) <= 0.11, qPrintable(QString::number(q.seconds)));
}

void TestLoudnessTrace::quietTailFindsTheFadeOut() {
  LoudnessTrace trace;
  addFloat(trace, signal(0.0, 6.0, 4.0));
  const qint64 end = 10 * kRate;
  const LoudnessTrace::Quiet q = trace.quietTail(end, -17.0, 0);
  QCOMPARE(q.kind, LoudnessTrace::Quiet::Found);
  QVERIFY2(std::fabs(q.seconds - 4.1) <= 0.11, qPrintable(QString::number(q.seconds)));
}

void TestLoudnessTrace::levelNeverReached() {
  LoudnessTrace trace;
  addFloat(trace, signal(0.0, 5.0, 0.0, 0.001));
  QCOMPARE(trace.quietHead(0, -17.0, 5 * kRate).kind, LoudnessTrace::Quiet::NotReached);
  QCOMPARE(trace.quietTail(5 * kRate, -17.0, 0).kind, LoudnessTrace::Quiet::NotReached);
  QCOMPARE(trace.quietHead(0, -60.0, 5 * kRate).kind, LoudnessTrace::Quiet::Found);
}

void TestLoudnessTrace::uncoveredIsUnavailable() {
  LoudnessTrace trace;
  QCOMPARE(trace.quietHead(0, -17.0, kRate).kind, LoudnessTrace::Quiet::Unavailable);
  addFloat(trace, signal(2.0, 0.0, 0.0));
  QCOMPARE(trace.quietHead(0, -17.0, 5 * kRate).kind, LoudnessTrace::Quiet::Unavailable);
  QCOMPARE(trace.quietHead(0, -17.0, 2 * kRate).kind, LoudnessTrace::Quiet::NotReached);
}

void TestLoudnessTrace::tailNeedsTheWholeWindow() {
  LoudnessTrace trace;
  addFloat(trace, signal(0.0, 3.0, 0.0), 5 * kRate);
  QCOMPARE(trace.quietTail(8 * kRate, -17.0, 0).kind, LoudnessTrace::Quiet::Unavailable);
  QCOMPARE(trace.quietTail(8 * kRate, -17.0, 5 * kRate).kind, LoudnessTrace::Quiet::Found);
  QCOMPARE(trace.quietTail(9 * kRate, -17.0, 5 * kRate).kind, LoudnessTrace::Quiet::Unavailable);
}

void TestLoudnessTrace::discontinuityRestarts() {
  LoudnessTrace trace;
  addFloat(trace, signal(1.0, 0.0, 0.0));
  QCOMPARE(trace.coveredBegin(), qint64(0));
  QCOMPARE(trace.coveredEnd(), qint64(kRate));
  addFloat(trace, signal(1.0, 0.0, 0.0), 3 * kRate);
  QCOMPARE(trace.coveredBegin(), qint64(3 * kRate));
  QCOMPARE(trace.coveredEnd(), qint64(4 * kRate));
  addFloat(trace, signal(1.0, 0.0, 0.0), 4 * kRate);
  QCOMPARE(trace.coveredBegin(), qint64(3 * kRate));
  QCOMPARE(trace.coveredEnd(), qint64(5 * kRate));
}

void TestLoudnessTrace::addInPiecesMatchesOneAdd() {
  const std::vector<float> pcm = signal(2.5, 3.0, 0.0);
  LoudnessTrace whole;
  addFloat(whole, pcm);
  LoudnessTrace pieces;
  const qint64 frames = qint64(pcm.size() / 2);
  for (qint64 at = 0; at < frames; at += 1777) {
    const qint64 n = qMin<qint64>(1777, frames - at);
    pieces.add(format(QAudioFormat::Float), at, reinterpret_cast<const char *>(pcm.data() + at * 2), n);
  }
  QCOMPARE(pieces.coveredEnd(), whole.coveredEnd());
  QCOMPARE(pieces.quietHead(0, -17.0, frames).seconds, whole.quietHead(0, -17.0, frames).seconds);
}

void TestLoudnessTrace::int16AndInt32Agree() {
  const std::vector<float> pcm = signal(2.0, 3.0, 0.0);
  std::vector<int16_t> s16(pcm.size());
  std::vector<int32_t> s32(pcm.size());
  for (size_t i = 0; i < pcm.size(); i++) {
    s16[i] = static_cast<int16_t>(std::lround(pcm[i] * 32767.0));
    s32[i] = static_cast<int32_t>(std::llround(pcm[i] * 2147483647.0));
  }
  const qint64 frames = qint64(pcm.size() / 2);
  LoudnessTrace a;
  a.add(format(QAudioFormat::Int16), 0, reinterpret_cast<const char *>(s16.data()), frames);
  LoudnessTrace b;
  b.add(format(QAudioFormat::Int32), 0, reinterpret_cast<const char *>(s32.data()), frames);
  const LoudnessTrace::Quiet qa = a.quietHead(0, -17.0, frames);
  const LoudnessTrace::Quiet qb = b.quietHead(0, -17.0, frames);
  QCOMPARE(qa.kind, LoudnessTrace::Quiet::Found);
  QCOMPARE(qa.seconds, qb.seconds);
  QVERIFY(std::fabs(qa.seconds - 2.0) <= 0.11);
}

void TestLoudnessTrace::unsupportedFormatAnalyzesNothing() {
  QAudioFormat f = format(QAudioFormat::UInt8);
  const std::vector<uint8_t> pcm(size_t(kRate * 2), 128);
  LoudnessTrace trace;
  trace.add(f, 0, reinterpret_cast<const char *>(pcm.data()), kRate);
  QCOMPARE(trace.coveredEnd(), qint64(0));
  QCOMPARE(trace.quietHead(0, -17.0, kRate).kind, LoudnessTrace::Quiet::Unavailable);
}

void TestLoudnessTrace::moveTransfersTheTrace() {
  LoudnessTrace a;
  addFloat(a, signal(1.0, 1.0, 0.0));
  LoudnessTrace b;
  b = std::move(a);
  QCOMPARE(b.coveredEnd(), qint64(2 * kRate));
  addFloat(b, signal(0.0, 1.0, 0.0), 2 * kRate);
  QCOMPARE(b.coveredEnd(), qint64(3 * kRate));
  QCOMPARE(a.coveredEnd(), qint64(0));
}

QTEST_GUILESS_MAIN(TestLoudnessTrace)
#include "tst_loudnesstrace.moc"
