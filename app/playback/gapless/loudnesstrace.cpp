#include "playback/gapless/loudnesstrace.h"

#include <cmath>
#include <utility>

namespace Playback::Gapless {
  namespace {
    constexpr unsigned long kBlockMs = 100;
    constexpr double kReferenceLufs = -18.0;
    constexpr double kFloorDb = -90.0;

    bool sameFormat(const QAudioFormat &a, const QAudioFormat &b) {
      return a.sampleRate() == b.sampleRate() && a.channelCount() == b.channelCount() &&
             a.sampleFormat() == b.sampleFormat();
    }
  }

  LoudnessTrace::~LoudnessTrace() {
    reset();
  }

  LoudnessTrace::LoudnessTrace(LoudnessTrace &&other) noexcept {
    *this = std::move(other);
  }

  LoudnessTrace &LoudnessTrace::operator=(LoudnessTrace &&other) noexcept {
    if (this == &other) {
      return *this;
    }
    reset();
    state = std::exchange(other.state, nullptr);
    format = std::exchange(other.format, QAudioFormat());
    sample_rate = std::exchange(other.sample_rate, 0);
    block_frames = std::exchange(other.block_frames, 0);
    origin = std::exchange(other.origin, 0);
    next_frame = std::exchange(other.next_frame, 0);
    block_fill = std::exchange(other.block_fill, 0);
    volumes = std::exchange(other.volumes, {});
    return *this;
  }

  void LoudnessTrace::reset() {
    if (state) {
      ebur128_destroy(&state);
    }
    format = QAudioFormat();
    sample_rate = 0;
    block_frames = 0;
    origin = 0;
    next_frame = 0;
    block_fill = 0;
    volumes.clear();
  }

  bool LoudnessTrace::start(const QAudioFormat &f, qint64 first_frame) {
    reset();
    const QAudioFormat::SampleFormat sf = f.sampleFormat();
    if (f.sampleRate() <= 0 || f.channelCount() <= 0 ||
        (sf != QAudioFormat::Int16 && sf != QAudioFormat::Int32 && sf != QAudioFormat::Float)) {
      return false;
    }
    state = ebur128_init(static_cast<unsigned>(f.channelCount()), static_cast<unsigned long>(f.sampleRate()),
                         EBUR128_MODE_M);
    if (!state) {
      return false;
    }
    format = f;
    sample_rate = f.sampleRate();
    block_frames = qint64(sample_rate) * qint64(kBlockMs) / 1000;
    origin = first_frame;
    next_frame = first_frame;
    return block_frames > 0;
  }

  void LoudnessTrace::add(const QAudioFormat &f, qint64 first_frame, const char *data, qint64 frames) {
    if (frames <= 0 || !data) {
      return;
    }
    if (!state || !sameFormat(f, format) || first_frame != next_frame) {
      if (!start(f, first_frame)) {
        return;
      }
    }
    if (!feed(data, frames)) {
      reset();
    }
  }

  bool LoudnessTrace::feed(const char *data, qint64 frames) {
    const int bpf = format.bytesPerFrame();
    while (frames > 0) {
      const qint64 n = qMin(frames, block_frames - block_fill);
      int rc = EBUR128_SUCCESS;
      switch (format.sampleFormat()) {
        case QAudioFormat::Int16:
          rc = ebur128_add_frames_short(state, reinterpret_cast<const short *>(data), static_cast<size_t>(n));
          break;
        case QAudioFormat::Int32:
          rc = ebur128_add_frames_int(state, reinterpret_cast<const int *>(data), static_cast<size_t>(n));
          break;
        default:
          rc = ebur128_add_frames_float(state, reinterpret_cast<const float *>(data), static_cast<size_t>(n));
          break;
      }
      if (rc != EBUR128_SUCCESS) {
        return false;
      }
      data += n * bpf;
      frames -= n;
      next_frame += n;
      block_fill += n;
      if (block_fill == block_frames) {
        double lufs = -HUGE_VAL;
        if (ebur128_loudness_window(state, kBlockMs, &lufs) != EBUR128_SUCCESS) {
          return false;
        }
        const double db = std::isfinite(lufs) ? lufs - kReferenceLufs : kFloorDb;
        volumes.push_back(static_cast<float>(qMax(kFloorDb, db)));
        block_fill = 0;
      }
    }
    return true;
  }

  qint64 LoudnessTrace::coveredEnd() const {
    return blockStart(qint64(volumes.size()));
  }

  LoudnessTrace::Quiet LoudnessTrace::quietHead(qint64 begin_frame, double level_db, qint64 limit_frame) const {
    if (block_frames <= 0 || begin_frame < origin || limit_frame <= begin_frame) {
      return {};
    }
    const qint64 first = (begin_frame - origin + block_frames - 1) / block_frames;
    const qint64 needed_end = (limit_frame - origin) / block_frames;
    const qint64 have = qint64(volumes.size());
    for (qint64 b = first; b < qMin(needed_end, have); b++) {
      if (volumes[static_cast<size_t>(b)] >= level_db) {
        return {Quiet::Found, seconds(blockStart(b) - begin_frame)};
      }
    }
    return have >= needed_end ? Quiet{Quiet::NotReached, 0.0} : Quiet{};
  }

  LoudnessTrace::Quiet LoudnessTrace::quietTail(qint64 end_frame, double level_db, qint64 window_begin_frame) const {
    if (block_frames <= 0 || window_begin_frame < origin || end_frame <= window_begin_frame) {
      return {};
    }
    const qint64 first = (window_begin_frame - origin + block_frames - 1) / block_frames;
    const qint64 last = (end_frame - origin) / block_frames - 1;
    if (last >= qint64(volumes.size())) {
      return {};
    }
    for (qint64 b = last; b >= first; b--) {
      if (volumes[static_cast<size_t>(b)] >= level_db) {
        return {Quiet::Found, seconds(end_frame - blockStart(b))};
      }
    }
    return {Quiet::NotReached, 0.0};
  }
}
