#ifndef GAPLESS_CROSSFADE_H
#define GAPLESS_CROSSFADE_H

#include "track.h"

#include <QAudioFormat>
#include <QtGlobal>

namespace Playback::Gapless::Crossfade {
  constexpr int kMaxSeconds = 12;
  constexpr int kMixRampMinDb = -40;
  constexpr int kMixRampMaxDb = 0;
  constexpr int kMixRampDefaultDb = -17;
  constexpr int kMixRampWindowSeconds = 20;
  constexpr double kMixRampDelaySeconds = 1.0;
  constexpr qint64 kMinTrackMs = 20000;

  struct Settings {
    int seconds = 0;
    bool skip_album = false;
    bool mixramp = false;
    int mixramp_db = kMixRampDefaultDb;

    bool enabled() const { return seconds > 0; }
    bool mixRampEnabled() const { return enabled() && mixramp; }
    int windowSeconds() const;

    bool operator==(const Settings &o) const;
    bool operator!=(const Settings &o) const { return !(*this == o); }
  };

  bool supportsFormat(QAudioFormat::SampleFormat format);
  bool isNextAlbumTrack(const Track &current, const Track &next);
  double mixRampOverlapSeconds(double quiet_head_seconds, double quiet_tail_seconds);

  class Mixer {
  public:
    // Mixes `incoming` into `outgoing` in place; `position` is the first frame's offset into a fade of `length` frames.
    void mix(char *outgoing, const char *incoming, qint64 frames, const QAudioFormat &format, qint64 position,
             qint64 length, double outgoing_gain_db, double incoming_gain_db, bool sum);

  private:
    template <typename Sample>
    void mixSamples(Sample *outgoing, const Sample *incoming, qint64 frames, int channels, qint64 position,
                    qint64 length, double outgoing_gain, double incoming_gain, bool sum);
    double nextTpdf();

    quint32 rng = 0x9e3779b9u;
  };
}

#endif // GAPLESS_CROSSFADE_H
