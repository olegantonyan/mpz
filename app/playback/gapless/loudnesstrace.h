#ifndef GAPLESS_LOUDNESSTRACE_H
#define GAPLESS_LOUDNESSTRACE_H

#include <QAudioFormat>
#include <QtGlobal>

#include <ebur128.h>

#include <vector>

namespace Playback::Gapless {
  // Loudness of every 100 ms block of one file's PCM, in dB relative to the ReplayGain reference (-18 LUFS).
  class LoudnessTrace {
  public:
    struct Quiet {
      enum Kind { Unavailable, NotReached, Found };
      Kind kind = Unavailable;
      double seconds = 0.0;
    };

    LoudnessTrace() = default;
    ~LoudnessTrace();
    LoudnessTrace(const LoudnessTrace &) = delete;
    LoudnessTrace &operator=(const LoudnessTrace &) = delete;
    LoudnessTrace(LoudnessTrace &&other) noexcept;
    LoudnessTrace &operator=(LoudnessTrace &&other) noexcept;

    void add(const QAudioFormat &format, qint64 first_frame, const char *data, qint64 frames);
    void reset();

    qint64 coveredBegin() const { return origin; }
    qint64 coveredEnd() const;

    // Quiet time from begin_frame to the first block at or above level_db, searched in [begin_frame, limit_frame).
    Quiet quietHead(qint64 begin_frame, double level_db, qint64 limit_frame) const;
    // Quiet time from the last block at or above level_db to end_frame, searched in [window_begin_frame, end_frame).
    Quiet quietTail(qint64 end_frame, double level_db, qint64 window_begin_frame) const;

  private:
    bool start(const QAudioFormat &format, qint64 first_frame);
    bool feed(const char *data, qint64 frames);
    qint64 blockStart(qint64 block) const { return origin + block * block_frames; }
    double seconds(qint64 frames) const { return double(frames) / sample_rate; }

    ebur128_state *state = nullptr;
    QAudioFormat format;
    int sample_rate = 0;
    qint64 block_frames = 0;
    qint64 origin = 0;
    qint64 next_frame = 0;
    qint64 block_fill = 0;
    std::vector<float> volumes;
  };
}

#endif // GAPLESS_LOUDNESSTRACE_H
