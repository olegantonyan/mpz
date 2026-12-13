#include "playback/gapless/crossfade.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <type_traits>

namespace Playback::Gapless::Crossfade {
  namespace {
    constexpr double kHalfPi = 1.57079632679489661923;

    int leadingNumber(const QString &text) {
      int value = 0;
      for (const QChar c : text.trimmed()) {
        if (!c.isDigit()) {
          break;
        }
        value = value * 10 + c.digitValue();
      }
      return value;
    }

    double dbToLinear(double db) {
      return std::pow(10.0, db / 20.0);
    }

    double toUnit(int16_t s) { return s / 32768.0; }
    double toUnit(int32_t s) { return s / 2147483648.0; }
    double toUnit(float s) { return s; }

    void fromUnit(double v, int16_t &out, double dither) {
      out = static_cast<int16_t>(std::clamp(std::lround(v * 32768.0 + dither), -32768L, 32767L));
    }

    void fromUnit(double v, int32_t &out, double) {
      out = static_cast<int32_t>(std::clamp(std::llround(v * 2147483648.0), -2147483648LL, 2147483647LL));
    }

    void fromUnit(double v, float &out, double) {
      out = static_cast<float>(std::clamp(v, -1.0, 1.0));
    }
  }

  int Settings::windowSeconds() const {
    if (!enabled()) {
      return 0;
    }
    return mixramp ? 2 * kMixRampWindowSeconds : seconds;
  }

  bool Settings::operator==(const Settings &o) const {
    return seconds == o.seconds && skip_album == o.skip_album && mixramp == o.mixramp &&
           mixramp_db == o.mixramp_db;
  }

  bool supportsFormat(QAudioFormat::SampleFormat format) {
    return format == QAudioFormat::Int16 || format == QAudioFormat::Int32 || format == QAudioFormat::Float;
  }

  bool isNextAlbumTrack(const Track &current, const Track &next) {
    if (current.album().isEmpty() || current.album() != next.album()) {
      return false;
    }
    if (!current.album_artist().isEmpty() && !next.album_artist().isEmpty() &&
        current.album_artist() != next.album_artist()) {
      return false;
    }
    const int track_a = current.track_number();
    const int track_b = next.track_number();
    if (track_a <= 0 || track_b <= 0) {
      return false;
    }
    const int disc_a = leadingNumber(current.disc_number());
    const int disc_b = leadingNumber(next.disc_number());
    return (disc_b == disc_a && track_b == track_a + 1) || (disc_b == disc_a + 1 && track_b == 1);
  }

  double mixRampOverlapSeconds(double quiet_head_seconds, double quiet_tail_seconds) {
    return std::max(0.0, quiet_head_seconds + quiet_tail_seconds - kMixRampDelaySeconds);
  }

  void Mixer::mix(char *outgoing, const char *incoming, qint64 frames, const QAudioFormat &format, qint64 position,
                  qint64 length, double outgoing_gain_db, double incoming_gain_db, bool sum) {
    const int channels = format.channelCount();
    if (frames <= 0 || channels <= 0 || length <= 0) {
      return;
    }
    const double outgoing_gain = dbToLinear(outgoing_gain_db);
    const double incoming_gain = dbToLinear(incoming_gain_db);
    switch (format.sampleFormat()) {
      case QAudioFormat::Int16:
        mixSamples(reinterpret_cast<int16_t *>(outgoing), reinterpret_cast<const int16_t *>(incoming), frames,
                   channels, position, length, outgoing_gain, incoming_gain, sum);
        break;
      case QAudioFormat::Int32:
        mixSamples(reinterpret_cast<int32_t *>(outgoing), reinterpret_cast<const int32_t *>(incoming), frames,
                   channels, position, length, outgoing_gain, incoming_gain, sum);
        break;
      case QAudioFormat::Float:
        mixSamples(reinterpret_cast<float *>(outgoing), reinterpret_cast<const float *>(incoming), frames,
                   channels, position, length, outgoing_gain, incoming_gain, sum);
        break;
      default:
        break;
    }
  }

  template <typename Sample>
  void Mixer::mixSamples(Sample *outgoing, const Sample *incoming, qint64 frames, int channels, qint64 position,
                         qint64 length, double outgoing_gain, double incoming_gain, bool sum) {
    for (qint64 i = 0; i < frames; ++i) {
      double g_out = outgoing_gain;
      double g_in = incoming_gain;
      if (!sum) {
        const double angle = kHalfPi * std::clamp(double(position + i) / double(length), 0.0, 1.0);
        g_out *= std::cos(angle);
        g_in *= std::sin(angle);
      }
      for (int c = 0; c < channels; ++c) {
        const qint64 k = i * channels + c;
        const double v = toUnit(outgoing[k]) * g_out + toUnit(incoming[k]) * g_in;
        fromUnit(v, outgoing[k], std::is_same_v<Sample, int16_t> ? nextTpdf() : 0.0);
      }
    }
  }

  double Mixer::nextTpdf() {
    auto uniform = [this]() {
      rng ^= rng << 13;
      rng ^= rng >> 17;
      rng ^= rng << 5;
      return rng / 4294967296.0;
    };
    return uniform() - uniform();
  }
}
