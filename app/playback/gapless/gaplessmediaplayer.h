#ifndef GAPLESS_MEDIAPLAYER_H
#define GAPLESS_MEDIAPLAYER_H

#include "playback/gapless/engine.h"
#include "playback/mediaplayer.h"
#include "track.h"

#include <QByteArray>
#include <QObject>

namespace Playback::Gapless {
  class GaplessMediaPlayer : public Playback::MediaPlayer {
    Q_OBJECT
  public:
    explicit GaplessMediaPlayer(quint32 stream_buffer_size, QByteArray outdevid, int cache_mb, QObject *parent = nullptr);

    MediaPlayer::State state() override;
    qint64 position() override;
    void releaseAudio() override;
    QByteArray effectiveOutputDeviceId() const { return engine.effectiveOutputDeviceId(); }

  signals:
    void effectiveOutputDeviceChanged(const QByteArray &device_id);

  public slots:
    void pause() override;
    void play() override;
    void stop() override;
    void setPosition(qint64 position) override;
    void setVolume(int volume) override;
    void setEqualizer(const Eq::EqProfile &profile, bool enabled) override;
    void setReplayGainResolver(ReplayGainResolver fn) override;
    void refreshReplayGain() override;
    void setCrossfade(const Crossfade::Settings &settings);
    void setTrack(const Track &track) override;
    void clearTrack() override;
    void prepareNextTrack(const Track &track) override;
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    void setOutputDevice(QByteArray deviceid) override;
#endif

  private:
    Engine engine;
    bool track_set = false;
  };
}

#endif // GAPLESS_MEDIAPLAYER_H
