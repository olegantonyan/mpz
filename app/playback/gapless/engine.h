#ifndef GAPLESS_ENGINE_H
#define GAPLESS_ENGINE_H

#include "playback/gapless/crossfade.h"
#include "playback/gapless/loudnesstrace.h"
#include "playback/gapless/pcmcache.h"
#include "playback/gapless/streamsource.h"
#include "playback/gapless/timeline.h"
#include "playback/gapless/trackdecoder.h"
#include "playback/mediaplayer.h"
#include "eq/equalizer.h"
#include "eq/eqprofile.h"
#include "streammetadata.h"
#include "track.h"

#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSink>
#include <QByteArray>
#include <QElapsedTimer>
#include <QIODevice>
#include <QMediaDevices>
#include <QObject>
#include <QTimer>
#include <QUrl>

#include <functional>
#include <optional>

namespace Playback::Gapless {
  class Engine : public QObject {
    Q_OBJECT
  public:
    explicit Engine(qint64 cache_budget_bytes, quint32 stream_threshold_bytes, QObject *parent = nullptr);
    ~Engine() override;

    Playback::MediaPlayer::State state() const;
    qint64 positionMs() const;

    // The device selection actually in effect: the configured id while that device is plugged in, empty (= system default) whenever it is not.
    QByteArray effectiveOutputDeviceId() const { return effective_device_id; }

    void setReplayGainResolver(std::function<double(const Track &)> fn);
    void refreshReplayGain();
    void releaseAudio();

  public slots:
    void setTrack(const Track &t);
    void clearTrack();
    void play();
    void pause();
    void stop();
    void setPositionMs(qint64 ms);
    void setVolume(int pct);
    void setEqualizer(const Eq::EqProfile &profile, bool enabled);
    void setCrossfade(const Crossfade::Settings &settings);
    void prepareNextTrack(const Track &t);
    void setOutputDevice(QByteArray id);

  signals:
    void positionChanged(qint64 track_relative_ms);
    void stateChanged(Playback::MediaPlayer::State s);
    void error(const QString &message);
    void aboutToFinish();
    void nextRequested();
    void trackFinished();
    void streamBufferfillChanged(quint32 current, quint32 total);
    void streamMetaChanged(const StreamMetaData &meta);
    void effectiveOutputDeviceChanged(const QByteArray &device_id);

  private:
    struct Fade {
      int segment = -1;
      qint64 frames = 0;
      bool sum = false;
    };

    void hardSwitchTo(const Track &t);
    void adoptRegion(const Track &t, const Timeline::Pos &pos);
    void newDecoder();

    void onFirstFormat(const QAudioFormat &format);
    void onPcm(const QUrl &url, const QByteArray &bytes);
    void onDecoderFinished(const QUrl &url, qint64 total_frames);
    void onDecodeError(const QUrl &url, const QString &message);

    void prepareSameFileContinuation(const Track &t);
    void prepareNewFile(const Track &t);
    void onPrebufferFirstFormat(const QAudioFormat &format);
    void onPrebufferPcm(const QUrl &url, const QByteArray &bytes);
    void onPrebufferFinished(const QUrl &url, qint64 total_frames);
    void onPrebufferError(const QUrl &url, const QString &message);
    void appendPreparedSegment();
    std::optional<Fade> planFade() const;
    qint64 fadeStartAbs(int segment) const;
    qint64 prebufferCapBytes(const QAudioFormat &format) const;
    qint64 preparedEndFrame() const;
    void performDrainRestart();
    void resetPreparedState();
    void clearPreparedFlags();

    void setupPlayback(const QAudioFormat &format);
    bool createSink();
    bool ensureSink();
    void destroySink();
    void abandonSink();
    void beginOutputRecovery(const QString &reason);
    void tryRestoreOutput();
    void cancelOutputRecovery();
    void abandonOutputRecovery(const QString &reason);
    void sinkEnsureStarted();
    void feedSink();
    void applyEq(char *data, qint64 frames);
    double resolveReplayGain(const Track &t) const;

    void onPumpTick();
    void emitPosition();
    void applyBackPressure();
    void maybeCloseCurrentAtFrontier();
    qint64 currentFileNeededEnd() const;
    void protectCache();
    void maybeEmitAboutToFinish();
    void checkSegmentBoundary();
    void checkEof();
    void checkStalled();
    void finishPlayback(bool reached_track_end = false);

    void teardownStream();
    void startStreamConnect();
    void startStreamDecoder();
    void onStreamRingFill(quint32 current, quint32 total);
    void onStreamError(const QString &message);
    void onStreamStopped();

    void catchUpTo(qint64 target_abs);
    void restartDecoderForSeek(qint64 target_abs);
    void maybeFinishCatchUp();

    void setState(Playback::MediaPlayer::State s);
    qint64 audibleAbsFrame() const;
    qint64 inFileFrame(qint64 abs_frame) const;
    QAudioDevice outputDevice() const;
    QAudioDevice findPreferredDevice() const;
    void updateEffectiveDevice();
    void evaluateAudioDevice();
    void switchSink(const QAudioDevice &device);
    QAudioFormat nearestSupported(const QAudioDevice &device, const QAudioFormat &format) const;

    PcmCache cache;
    qint64 cache_budget = 0;
    Timeline timeline;
    TrackDecoder *decoder = nullptr;
    TrackDecoder *prebuffer_decoder = nullptr;
    QAudioSink *sink = nullptr;
    bool sink_failed = false;
    QIODevice *sink_io = nullptr;
    QAudioFormat sink_format;
    QAudioFormat prepared_format;
    QUrl current_url;
    QUrl prepared_url;
    Track current_track;
    Track prepared_track;
    int current_segment = 0;
    qint64 read_cursor_frame = 0;
    qint64 epoch_start_frame = 0; // abs frame the sink clock is anchored to; re-set on every sink (re)start
    qint64 catchup_target_frame = -1;
    qint64 pending_seek_ms = -1; // applied once the pipeline is up after a forced format/device rebuild
    quint64 boundary_adopt_uid = 0; // uid the next setTrack may adopt seamlessly; 0 = none
    qint64 decoder_total_frames = 0;
    qint64 prepared_begin_frame = 0;
    qint64 prepared_end_frame = -1;
    qint64 prepared_total_frames = 0;
    qint64 prepared_cap_bytes = 0;
    int volume_pct = 100;
    Eq::Equalizer eq;
    Crossfade::Settings crossfade;
    Crossfade::Mixer mixer;
    Fade fade;
    LoudnessTrace current_trace;
    LoudnessTrace prepared_trace;
    std::function<double(const Track &)> rg_resolver;
    qint64 last_filtered_frame = -1; // abs frame the EQ state is contiguous with; mismatch => reset on seek
    QByteArray output_device_id;
    QByteArray effective_device_id;
    QAudioDevice active_device; // device the current sink is running on
    bool output_recovery_pending = false; // output gone: parked sinkless at read_cursor_frame, retrying
    quint64 sink_generation = 0; // invalidates queued stateChanged of replaced sinks; addresses get reused
    bool preferred_device_missing = false; // configured device absent; running on follow-default fallback
    int device_change_epoch = 0; // cancels stale queued device switches during event bursts
    Playback::MediaPlayer::State current_state = Playback::MediaPlayer::StoppedState;
    bool advance_on_eof = false;
    bool synthetic_playing_on_play = false;
    bool decoder_finished = false;
    bool eof_done = false;
    bool format_restart_done = false;
    bool about_to_finish_emitted = false;
    bool prepared_segment_appended = false;
    bool prepared_append_deferred = false;
    bool prepared_drain_restart = false;
    bool prepared_decoder_finished = false;
    bool drain_restart_scheduled = false;
    QElapsedTimer stall_timer; // re-armed whenever the audible frame advances
    qint64 stall_last_audible = -1;
    qint64 stall_recovery_audible = -1; // audible frame of the last recovery attempt; -1 = none
    bool stall_fallback_done = false;
    QTimer pump_timer;
    QTimer position_timer;
    QTimer eof_advance_timer;
    bool pending_track_finished = false;
    QTimer output_recovery_timer; // repeating; retries the sink while the output is missing
    QElapsedTimer output_parked_since; // how long playback has been parked without a working sink
    QMediaDevices media_devices;
    QTimer devices_changed_debounce; // single-shot; coalesces audioOutputsChanged bursts

    quint32 stream_threshold_bytes = 0;
    bool stream_mode = false;
    StreamSource *stream_source = nullptr;
    int stream_epoch = 0; // invalidates stale queued StreamSource callbacks across track switches
  };
}

#endif // GAPLESS_ENGINE_H
