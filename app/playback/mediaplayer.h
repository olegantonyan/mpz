#ifndef MEDIAPLAYER_H
#define MEDIAPLAYER_H

#include "playback/stream.h"
#include "track.h"
#ifdef ENABLE_GAPLESS
  #include "eq/eqprofile.h"
#endif

#include <QObject>
#include <QMediaPlayer>
#include <QTimer>

#include <functional>
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
  #include <QAudioOutput>
  #include <QMediaDevices>
  #include <QAudioDevice>
  #define QT6_STREAM_HACKS
#endif

namespace Playback {
#ifdef ENABLE_GAPLESS
  // Aliased because moc misparses the const inside the std::function signature.
  using ReplayGainResolver = std::function<double(const Track &)>;
#endif

  class MediaPlayer : public QObject {
    Q_OBJECT
  public:
    enum State {
      StoppedState,
      PlayingState,
      PausedState
    };
    Q_ENUM(State)

    explicit MediaPlayer(quint32 stream_buffer_size, QByteArray outdevid, QObject *parent = nullptr);

    virtual MediaPlayer::State state();
    virtual int volume();
    virtual qint64 position();
    virtual void releaseAudio();

  signals:
    void positionChanged(qint64 position);
    void stateChanged(MediaPlayer::State newState);
    void error(const QString &message);
    void streamBufferfillChanged(quint32 current, quint32 total);
    void streamMetaChanged(const StreamMetaData& meta);
    void prevRequested();
    void nextRequested(bool no_progress = false);
    void trackFinished();
    void aboutToFinish();

  public slots:
    virtual void pause();
    virtual void play();
    virtual void stop();
    virtual void next();
    virtual void prev();
    virtual void setPosition(qint64 position);
    virtual void setVolume(int volume);
    virtual void setTrack(const Track &track);
    virtual void clearTrack();
    virtual void prepareNextTrack(const Track &track) { Q_UNUSED(track) }
#ifdef ENABLE_GAPLESS
    virtual void setEqualizer(const Eq::EqProfile &profile, bool enabled) { Q_UNUSED(profile) Q_UNUSED(enabled) }
    virtual void setReplayGainResolver(ReplayGainResolver fn) { Q_UNUSED(fn) }
    virtual void refreshReplayGain() { }
#endif
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    virtual void setOutputDevice(QByteArray deviceid);
#endif

  private:
    Stream stream;
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    QAudioOutput audio_output;
#endif
    QMediaPlayer player;
    QByteArray output_device_id;
    bool next_after_stop;
    quint64 track_generation = 0;
    bool has_progress = false;
    bool next_after_stop_cue;
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    QMediaDevices media_devices;
    bool preferred_device_missing = false; // configured device absent; running on follow-default fallback
    int device_change_epoch = 0; // cancels stale device-switch timer callbacks during event bursts
    QTimer devices_changed_debounce; // single-shot, coalesces audioOutputsChanged bursts
    QAudioDevice findPreferredDevice() const;
    void evaluateAudioDevice();
    void recoverPlayback();
#endif
#ifdef QT6_STREAM_HACKS
    bool suppress_emit_playing_state;
    void start_stream();
    void cancel_stream_wait();

    QMetaObject::Connection stream_ready_conn;
    QMetaObject::Connection stream_error_conn;
    QTimer *stream_deadline = nullptr;
    quint64 stream_generation = 0;
    bool stream_autoplay_pending = false;
#endif
    bool unpause_workaround_needed_on_playing_state_change = false;

    quint64 offset_begin = 0;
    quint64 offset_end = 0;
    bool soft_advance_pending = false; // the CUE boundary already queued an advance, so ignore the file's EOF
    QUrl current_source_url;
    bool synthetic_playing_on_play = false;
    void queueAdvance();
    void seek_to_offset_begin();
    void unpause_workaround();
    void emitStateChanged(MediaPlayer::State state);

  private slots:
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    void onAudioDevicesChanged();
#endif
  };
}

#endif // MEDIAPLAYER_H
