#include "mediaplayer.h"

#include <QBuffer>
#include <QFile>
#include <QThread>
#include <QtConcurrent>
#include <QEventLoop>
#include <QTimer>

namespace Playback {
  MediaPlayer::MediaPlayer(quint32 stream_buffer_size, QByteArray outdevid, QObject *parent) : QObject(parent), stream(stream_buffer_size), output_device_id(outdevid), next_after_stop(true), next_after_stop_cue(true) {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    connect(&media_devices, &QMediaDevices::audioOutputsChanged, this, &MediaPlayer::onAudioDevicesChanged);
    devices_changed_debounce.setSingleShot(true);
    devices_changed_debounce.setInterval(200); // unplug/replug emits audioOutputsChanged in bursts; coalesce into one evaluation
    connect(&devices_changed_debounce, &QTimer::timeout, this, &MediaPlayer::evaluateAudioDevice);
    player.setAudioOutput(&audio_output);
    setOutputDevice(output_device_id);
#endif
    connect(&player, &QMediaPlayer::mediaStatusChanged, this, [this](QMediaPlayer::MediaStatus status) {
      if (!next_after_stop || has_progress || !current_source_url.isLocalFile()) {
        return;
      }
      // FFmpeg can buffer a header-only file without ever reaching StoppedState.
      if (status == QMediaPlayer::InvalidMedia || (status == QMediaPlayer::BufferedMedia && player.duration() == 0)) {
        queueAdvance();
      }
    });
    connect(&player, &QMediaPlayer::positionChanged, this, [=](qint64 position) {
      const quint64 pos = qMax<qint64>(0, position);
      if (pos > offset_begin && (offset_end == 0 || offset_end > offset_begin)) {
        has_progress = true;
      }
      // pos can lag behind offset_begin briefly after a CUE setSource while seek_to_offset_begin is still
      // resolving; clamp to avoid unsigned underflow that would publish a near-ULLONG_MAX duration to the UI.
      emit positionChanged(pos > offset_begin ? pos - offset_begin : 0);
      if (offset_end > 0 && pos >= offset_end) {
        // Soft CUE boundary: let the underlying file keep playing and advance to the next track. If the upcoming setTrack() points at the same file
        // (same-file CUE) we skip setSource entirely. If this track is the last/only one in its file, the file hits a natural EOF right after this —
        // soft_advance_pending makes the StoppedState handler swallow that one EOF (we've already queued the advance), instead of stopping playback.
        offset_begin = offset_end;
        offset_end = 0;
        next_after_stop = false;
        soft_advance_pending = true;
        emit positionChanged(0);
        queueAdvance();
      }
    });
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    connect(&player, &QMediaPlayer::playbackStateChanged, this, [=](QMediaPlayer::PlaybackState state) {
#else
    connect(&player, &QMediaPlayer::stateChanged, [=](QMediaPlayer::State state) {
#endif
      switch (state) {
        case QMediaPlayer::StoppedState:
          if (soft_advance_pending) {
            // Natural EOF right after a soft CUE boundary (last/only track in a file). The boundary already
            // queued the advance, so just consume this one StoppedState.
            soft_advance_pending = false;
            break;
          }
          emit positionChanged(0);
          if (next_after_stop) {
            queueAdvance();
          } else {
            emitStateChanged(MediaPlayer::StoppedState);
          }
          break;
        case QMediaPlayer::PlayingState:
#ifdef QT6_STREAM_HACKS
          if (suppress_emit_playing_state) {
            suppress_emit_playing_state = false;
            break;
          }
#endif
          emitStateChanged(MediaPlayer::PlayingState);
          if (unpause_workaround_needed_on_playing_state_change) {
            unpause_workaround();
          }
          break;
        case QMediaPlayer::PausedState:
          emitStateChanged(MediaPlayer::PausedState);
          break;
      }
    });
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    connect(&player, &QMediaPlayer::errorOccurred, this, [=](QMediaPlayer::Error err) {
#else
    connect(&player, QOverload<QMediaPlayer::Error>::of(&QMediaPlayer::error), [=](QMediaPlayer::Error err) {
#endif
      emit error(QString("QMediaPlayer error %1").arg(err));
    });
    connect(&stream, &Stream::fillChanged, this, &MediaPlayer::streamBufferfillChanged);
    connect(&stream, &Stream::metadataChanged, this, &MediaPlayer::streamMetaChanged);
    connect(&stream, &Stream::error, [&](const QString& message) {
      qWarning() << "stream error" << message;
    });
    offset_begin = 0;
    offset_end = 0;
#ifdef QT6_STREAM_HACKS
    suppress_emit_playing_state = false;
#endif
  }

  void MediaPlayer::queueAdvance() {
    // InvalidMedia and StoppedState can both queue an advance for the same file.
    const quint64 generation = ++track_generation;
    QTimer::singleShot(0, this, [this, generation, cue_end = soft_advance_pending, progressed = has_progress]() {
      if (generation != track_generation) {
        return;
      }
      if (progressed && (cue_end || player.mediaStatus() == QMediaPlayer::EndOfMedia)) {
        emit trackFinished();
      } else {
        // A late StoppedState must not skip the same empty file twice.
        next_after_stop = false;
        emit nextRequested(!progressed);
      }
    });
  }

  MediaPlayer::State MediaPlayer::state() {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    switch (player.playbackState()) {
#else
    switch (player.state()) {
#endif
      case QMediaPlayer::StoppedState:
        return MediaPlayer::StoppedState;
      case QMediaPlayer::PlayingState:
        return MediaPlayer::PlayingState;
      case QMediaPlayer::PausedState:
        return MediaPlayer::PausedState;
    }
    return MediaPlayer::StoppedState;
  }

  void MediaPlayer::releaseAudio() {
    player.stop();
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    player.setSource(QUrl());
#else
    player.setMedia(nullptr);
#endif
    stream.stop();
  }

  int MediaPlayer::volume() {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    return audio_output.volume() * 100;
#else
    return player.volume();
#endif
  }

  qint64 MediaPlayer::position() {
    const qint64 pos = player.position();
    const qint64 begin = static_cast<qint64>(offset_begin);
    return pos > begin ? pos - begin : 0;
  }

  void MediaPlayer::pause() {
    if (state() == MediaPlayer::PausedState) {
      play();
    } else  {
#ifdef QT6_STREAM_HACKS
      stream_autoplay_pending = false;
#endif
      player.pause();
      unpause_workaround();
    }
  }

  void MediaPlayer::unpause_workaround() {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    //if (state() == MediaPlayer::PausedState) {
      setPosition(position() -1); // in Qt6 unpausing after a long pause leads to no sound until you seek or stop/start or change output
    //}
#endif
  }

  void MediaPlayer::emitStateChanged(State state) {
    if (state == PlayingState) {
      next_after_stop = true;
      soft_advance_pending = false; // a same-file CUE continuation reached PlayingState without an EOF; nothing to swallow
    }
    emit stateChanged(state);
  }

  void Playback::MediaPlayer::seek_to_offset_begin() {
    if (!player.isSeekable()) {
      QTimer timer;
      QEventLoop loop;
      timer.setSingleShot(true);
      timer.setInterval(1000);
      connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
      connect(&player, &QMediaPlayer::seekableChanged, &loop, &QEventLoop::quit);
      timer.start();
      loop.exec();
    }

    // Seeking to EOF can leave FFmpeg playing indefinitely without a first packet.
    const qint64 duration = player.duration();
    if (duration > 0 && offset_begin >= static_cast<quint64>(duration)) {
      queueAdvance();
      return;
    }
    if (!player.isSeekable()) {
      qWarning() << "player is not seekable, setting offset begin will probably fail";
    }
    player.setPosition(offset_begin);
  }

  void MediaPlayer::play() {
    if (synthetic_playing_on_play) {
      synthetic_playing_on_play = false;
      next_after_stop = false;
      if (state() == MediaPlayer::PausedState) {
        // Paused mid-CUE then user picked a same-file track: actually resume. QMediaPlayer
        // will emit PlayingState; the normal handler emits stateChanged(PlayingState).
        player.play();
        unpause_workaround();
      } else {
        // Already playing through a soft CUE boundary. QMediaPlayer wouldn't emit a state transition,
        // so synthesise the per-track PlayingState event so downstream emits started(_current_track).
        emitStateChanged(MediaPlayer::PlayingState);
      }
      return;
    }
    next_after_stop = false;
#ifndef QT6_STREAM_HACKS
    if (!stream.isRunning() && stream.isValidUrl()) {
      if (!stream.start()) {
        qWarning() << "error starting stream form" << stream.url();
      }
    }
#endif
    bool ff = state() == MediaPlayer::StoppedState; // prevent rewing when unpausing
    player.play();
    if (ff && offset_begin > 0) {
      auto vol = volume();
      setVolume(0);
      seek_to_offset_begin();
      setVolume(vol);
    }
    unpause_workaround();
  }

  void MediaPlayer::stop() {
    ++track_generation;
    next_after_stop = false;
    synthetic_playing_on_play = false;
    soft_advance_pending = false; // honor an explicit stop even if it lands right after a soft boundary
    // At EOF player.stop() is a no-op, so synthesise the transition when Dispatch stops playback.
    const bool already_stopped = state() == MediaPlayer::StoppedState;
#ifdef QT6_STREAM_HACKS
    cancel_stream_wait();
#endif
    player.stop();
    stream.stop();
    if (already_stopped) {
      emitStateChanged(MediaPlayer::StoppedState);
    }
  }

  void MediaPlayer::next() {
    ++track_generation;
    next_after_stop = false;
    soft_advance_pending = false;
    emit nextRequested();
  }

  void MediaPlayer::prev() {
    ++track_generation;
    next_after_stop = false;
    soft_advance_pending = false;
    emit prevRequested();
  }

  void MediaPlayer::setPosition(qint64 pos) {
    if (player.isSeekable()) {
      player.setPosition(pos + offset_begin);
    }
  }

  void MediaPlayer::setVolume(int vol) {
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    audio_output.setVolume(vol / 100.0);
#else
    player.setVolume(vol);
#endif
  }

  void MediaPlayer::setTrack(const Track &track) {
    ++track_generation;
    soft_advance_pending = false;
    // A source swap is a deliberate action, never a real EOF. Clear the flag before any setSource so the resulting StoppedState
    // doesn't schedule a spurious nextRequested (e.g. double-clicking a playlist would otherwise skip to the 2nd track).
    next_after_stop = false;
    // Same-file CUE continuation: skip the expensive setSource/stream.stop cycle. Works for sequential autoplay
    // (player is already at the right region) and for random/manual jumps inside the same file (cheap in-file seek).
    const bool same_file_cue =
        track.isCue()
        && !track.isStream()
        && !current_source_url.isEmpty()
        && track.url() == current_source_url
        && state() != MediaPlayer::StoppedState;

    if (same_file_cue) {
      has_progress = false;
      offset_begin = track.begin();
      offset_end = offset_begin + track.duration();
      const quint64 pos = player.position();
      if (pos < offset_begin || pos >= offset_end) {
        seek_to_offset_begin();
      }
      synthetic_playing_on_play = true;
      return;
    }

    offset_begin = 0;
    offset_end = 0;
    stream.stop();
    if (track.isStream()) {
      current_source_url = QUrl();
      stream.setUrl(track.url());
      unpause_workaround_needed_on_playing_state_change = false;
#ifdef QT6_STREAM_HACKS
      // optimistic state update b/c start_stream will block
      // also prevent double emit playing state after player starts playing
      suppress_emit_playing_state = true;
      emitStateChanged(MediaPlayer::PlayingState);
      start_stream();
#else
      player.setMedia(track.url(), &stream);
#endif
    } else {
      unpause_workaround_needed_on_playing_state_change = true;
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
      player.setSource(track.url());
#else
      player.setMedia(track.url());
#endif
      current_source_url = track.url();
      if (track.isCue()) {
        offset_begin = track.begin();
        offset_end = offset_begin + track.duration();
      }
    }
    // Source changes can publish the previous file's position synchronously.
    has_progress = false;
  }
#ifdef QT6_STREAM_HACKS
  void MediaPlayer::start_stream() {
    cancel_stream_wait();
    if (stream.isValidUrl() && !stream.start()) {
      qWarning() << "error starting stream form" << stream.url();
      emitStateChanged(MediaPlayer::StoppedState);
      return;
    }

    const quint64 generation = stream_generation;
    stream_autoplay_pending = true;

    stream_ready_conn = connect(&stream, &Stream::readyRead, this, [this, generation]() {
      if (generation != stream_generation) {
        return;
      }
      const bool autoplay = stream_autoplay_pending;
      cancel_stream_wait();
      player.setSourceDevice(&stream);
      if (autoplay) {
        player.play();
      }
    });
    stream_error_conn = connect(&stream, &Stream::error, this, [this, generation](const QString &) {
      if (generation != stream_generation) {
        return;
      }
      cancel_stream_wait();
      emitStateChanged(MediaPlayer::StoppedState);
    });

    stream_deadline = new QTimer(this);
    stream_deadline->setSingleShot(true);
    connect(stream_deadline, &QTimer::timeout, this, [this, generation]() {
      if (generation != stream_generation) {
        return;
      }
      qWarning() << "timed out waiting for stream data from" << stream.url();
      cancel_stream_wait();
      emitStateChanged(MediaPlayer::StoppedState);
    });
    stream_deadline->start(30000);
  }

  void MediaPlayer::cancel_stream_wait() {
    stream_generation++;
    stream_autoplay_pending = false;
    disconnect(stream_ready_conn);
    disconnect(stream_error_conn);
    stream_ready_conn = QMetaObject::Connection();
    stream_error_conn = QMetaObject::Connection();
    if (stream_deadline != nullptr) {
      stream_deadline->stop();
      stream_deadline->deleteLater();
      stream_deadline = nullptr;
    }
  }
#endif
  void MediaPlayer::clearTrack() {
    ++track_generation;
    next_after_stop = false;
#ifdef QT6_STREAM_HACKS
    cancel_stream_wait();
#endif
#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
    player.setSource(QUrl(nullptr));
#else
    player.setMedia(nullptr);
#endif
    offset_begin = 0;
    offset_end = 0;
    soft_advance_pending = false;
    current_source_url = QUrl();
    has_progress = false;
    synthetic_playing_on_play = false;
  }

#if (QT_VERSION >= QT_VERSION_CHECK(6, 0, 0))
  void MediaPlayer::setOutputDevice(QByteArray deviceid) {
    output_device_id = deviceid;
    preferred_device_missing = false;
    ++device_change_epoch; // invalidate in-flight device-switch timers
    if (deviceid.isEmpty()) {
      // the ffmpeg backend resolves the sink at open time and doesn't follow system default changes (a null
      // QAudioDevice doesn't either); pin the current default and re-pin in evaluateAudioDevice when it changes
      audio_output.setDevice(QMediaDevices::defaultAudioOutput());
      return;
    }
    const QAudioDevice device = findPreferredDevice();
    if (device.isNull()) {
      // configured device not present (e.g. unplugged before startup): fall back to the default; evaluateAudioDevice switches back when it appears
      preferred_device_missing = true;
      audio_output.setDevice(QMediaDevices::defaultAudioOutput());
    } else {
      audio_output.setDevice(device);
    }
  }

  QAudioDevice MediaPlayer::findPreferredDevice() const {
    const auto devices = QMediaDevices::audioOutputs();
    for (const auto &device : std::as_const(devices)) {
      if (device.id() == output_device_id) {
        return device;
      }
    }
    return QAudioDevice();
  }

  void MediaPlayer::onAudioDevicesChanged() {
    // also fires when the system default changes — QMediaDevices has no separate notifier for defaultAudioOutput
    devices_changed_debounce.start();
  }

  void MediaPlayer::evaluateAudioDevice() {
    ++device_change_epoch;
    const QAudioDevice preferred = findPreferredDevice(); // null in default mode too (empty id matches nothing)

    if (preferred.isNull()) {
      // default mode, or configured device unplugged: play through the current default sink; the backend doesn't re-route by itself
      preferred_device_missing = !output_device_id.isEmpty();
      const QAudioDevice default_device = QMediaDevices::defaultAudioOutput();
      if (audio_output.device().id() != default_device.id()) {
        audio_output.setDevice(default_device);
        recoverPlayback(); // unwedge in case the pipeline stalled on a dead sink
      }
      return;
    }

    if (!preferred_device_missing && audio_output.device().id() == preferred.id()) {
      return; // unrelated hotplug: don't disturb playback
    }

    preferred_device_missing = false;
    if (player.source().isEmpty() && player.sourceDevice() == nullptr) {
      audio_output.setDevice(preferred); // no media: nothing to re-route
      return;
    }

    // configured device replugged: switch back to it. Double-set through default with a delay because pipewire sometimes keeps the stream on the wrong sink.
    audio_output.setDevice(QMediaDevices::defaultAudioOutput());
    const int epoch = device_change_epoch;
    QTimer::singleShot(100, this, [this, epoch]() {
      if (epoch != device_change_epoch) {
        return; // superseded by a newer device change
      }
      const QAudioDevice device = findPreferredDevice(); // re-resolve, may be gone again
      if (device.isNull()) {
        preferred_device_missing = true;
        audio_output.setDevice(QMediaDevices::defaultAudioOutput());
      } else {
        audio_output.setDevice(device);
      }
      recoverPlayback();
    });
  }

  void MediaPlayer::recoverPlayback() {
    // Reference only the QMediaPlayer this class manages: the virtual state()/position()/setPosition()
    // dispatch to the gapless engine in the facade subclass, which owns its own device recovery.
    if (player.playbackState() != QMediaPlayer::PlayingState) {
      return; // paused/stopped: play() runs unpause_workaround itself
    }
    if (player.source().isEmpty() && player.sourceDevice() == nullptr) {
      return; // base player has no media (gapless engine owns playback)
    }
    if (player.isSeekable()) {
      player.setPosition(player.position() - 1); // seek nudge, usually enough to unwedge the backend
    }
    // watchdog: if position is still frozen after the device switch, escalate to a
    // direct pause/play cycle (not this->pause()/play(): those toggle and touch stream logic)
    const qint64 pos_before = player.position();
    const int epoch = device_change_epoch;
    QTimer::singleShot(500, this, [this, epoch, pos_before]() {
      if (epoch != device_change_epoch || player.playbackState() != QMediaPlayer::PlayingState) {
        return;
      }
      if (player.position() != pos_before) {
        return; // recovered
      }
      player.pause();
      player.play();
    });
  }
#endif
}
