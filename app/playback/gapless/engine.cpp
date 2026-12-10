#include "playback/gapless/engine.h"

#include "playback/gapless/streamsource.h"
#include "playback/gapless/trackdecoder.h"

#include <QAudioDevice>
#include <QAudioSink>
#include <QIODevice>
#include <QLoggingCategory>
#include <QMediaDevices>

namespace Playback::Gapless {
  namespace {
    Q_LOGGING_CATEGORY(mpzGapless, "mpz.gapless", QtWarningMsg)
    // stream decode-ahead: keep only a small PCM runway so the decoder reads the ring
    // at playback rate and the Stream ring stays near threshold (like QMediaPlayer)
    constexpr qint64 kStreamRunwaySeconds = 1;
    constexpr int kOutputRetryMs = 2000;
    constexpr qint64 kOutputGiveUpMs = 10000;
    constexpr int kAboutToFinishLeadSeconds = 10;
    constexpr int kPrebufferSeconds = 10;
    constexpr int kFadeHeadMarginSeconds = 3;
    bool sameFormat(const QAudioFormat &a, const QAudioFormat &b) {
      return a.sampleRate() == b.sampleRate() && a.channelCount() == b.channelCount() &&
             a.sampleFormat() == b.sampleFormat();
    }
  }

  Engine::Engine(qint64 cache_budget_bytes, quint32 stream_threshold_bytes, QObject *parent)
      : QObject(parent), cache(cache_budget_bytes), cache_budget(cache_budget_bytes),
        stream_threshold_bytes(stream_threshold_bytes) {
    pump_timer.setInterval(50);
    connect(&pump_timer, &QTimer::timeout, this, &Engine::onPumpTick);
    position_timer.setInterval(100);
    connect(&position_timer, &QTimer::timeout, this, &Engine::emitPosition);
    eof_advance_timer.setSingleShot(true);
    connect(&eof_advance_timer, &QTimer::timeout, this, [this]() {
      if (pending_track_finished) {
        emit trackFinished();
      } else {
        emit nextRequested();
      }
    });
    output_recovery_timer.setInterval(kOutputRetryMs);
    connect(&output_recovery_timer, &QTimer::timeout, this, &Engine::tryRestoreOutput);
    connect(&media_devices, &QMediaDevices::audioOutputsChanged, this,
            [this]() { devices_changed_debounce.start(); });
    devices_changed_debounce.setSingleShot(true);
    devices_changed_debounce.setInterval(200); // audioOutputsChanged fires in bursts; coalesce into one evaluation
    connect(&devices_changed_debounce, &QTimer::timeout, this, &Engine::evaluateAudioDevice);
  }

  Engine::~Engine() {
    teardownStream(); // release the blocked read and join the network thread before member teardown
  }

  Playback::MediaPlayer::State Engine::state() const {
    return current_state;
  }

  qint64 Engine::positionMs() const {
    const int rate = sink_format.sampleRate();
    if (rate <= 0) {
      return 0;
    }
    const qint64 abs = audibleAbsFrame();
    const Timeline::Pos pos = timeline.map(abs);
    const int seg = pos.segment >= 0 ? pos.segment : current_segment;
    const qint64 start = timeline.segmentStartAbs(seg);
    const qint64 rel = start >= 0 ? qMax<qint64>(0, abs - start) + timeline.segmentLeadIn(seg) : 0;
    return rel * 1000 / rate;
  }

  void Engine::setTrack(const Track &t) {
    eof_advance_timer.stop();
    const quint64 adopt_uid = boundary_adopt_uid;
    boundary_adopt_uid = 0;
    const int rate = sink_format.sampleRate();
    const bool live = current_state != MediaPlayer::StoppedState && (sink || output_recovery_pending) && rate > 0;
    if (live && adopt_uid != 0 && t.uid() == adopt_uid) {
      const Timeline::Pos pos = timeline.map(audibleAbsFrame());
      if (pos.segment >= 0 && pos.track.uid() == t.uid()) {
        current_segment = pos.segment;
        synthetic_playing_on_play = true;
        qCDebug(mpzGapless) << "adopt boundary uid" << t.uid();
        return;
      }
    }
    if (live && t.isCue() && t.url() == current_url) {
      const qint64 begin_f = qint64(t.begin()) * rate / 1000;
      const qint64 dur_f = qint64(t.duration()) * rate / 1000;
      const Timeline::Pos pos = timeline.map(audibleAbsFrame());
      const bool inside = pos.segment >= 0 && pos.track_frame >= begin_f &&
                          (dur_f <= 0 || pos.track_frame < begin_f + dur_f);
      qCDebug(mpzGapless) << "cue same-file uid" << t.uid() << "inside" << inside;
      if (inside && timeline.segmentTrack(current_segment).uid() != t.uid()) {
        adoptRegion(t, pos);
        synthetic_playing_on_play = true;
        return;
      }
      resetPreparedState();
      qint64 end_f = dur_f > 0 ? begin_f + dur_f : -1;
      if (decoder_finished && (end_f < 0 || end_f > decoder_total_frames)) {
        end_f = decoder_total_frames;
      }
      timeline.reset(t, current_url, begin_f, end_f, resolveReplayGain(t));
      current_track = t;
      current_segment = 0;
      about_to_finish_emitted = false;
      eof_done = false;
      setPositionMs(0);
      return;
    }
    qCDebug(mpzGapless) << "hard switch uid" << t.uid() << "cue" << t.isCue();
    hardSwitchTo(t);
  }

  void Engine::adoptRegion(const Track &t, const Timeline::Pos &pos) {
    const int rate = sink_format.sampleRate();
    const qint64 old_offset =
        timeline.segmentBeginInFile(pos.segment) - timeline.segmentStartAbs(pos.segment);
    const qint64 new_begin = qint64(t.begin()) * rate / 1000;
    qint64 new_end = t.duration() > 0 ? new_begin + qint64(t.duration()) * rate / 1000 : -1;
    if (decoder_finished && (new_end < 0 || new_end > decoder_total_frames)) {
      new_end = decoder_total_frames;
    }
    const qint64 delta = old_offset - new_begin;
    read_cursor_frame += delta;
    epoch_start_frame += delta;
    if (catchup_target_frame >= 0) {
      catchup_target_frame += delta;
    }
    timeline.reset(t, t.url(), new_begin, new_end, resolveReplayGain(t));
    current_track = t;
    current_segment = 0;
    about_to_finish_emitted = false;
    eof_done = false;
  }

  void Engine::hardSwitchTo(const Track &t) {
    eof_advance_timer.stop();
    teardownStream();
    resetPreparedState();
    advance_on_eof = false;
    synthetic_playing_on_play = false;
    stall_timer.invalidate();
    stall_last_audible = -1;
    stall_recovery_audible = -1;
    stall_fallback_done = false;
    decoder_finished = false;
    decoder_total_frames = 0;
    eof_done = false;
    format_restart_done = false;
    about_to_finish_emitted = false;
    catchup_target_frame = -1;
    pending_seek_ms = -1;
    cancelOutputRecovery();
    boundary_adopt_uid = 0;
    current_segment = 0;
    read_cursor_frame = 0;
    epoch_start_frame = 0;
    sink_format = QAudioFormat();
    destroySink();
    cache.clear();
    timeline.clear();
    current_trace.reset();
    current_track = t;
    current_url = t.url();
    if (t.isStream()) {
      stream_mode = true;
      if (decoder) { // discard a leftover file decoder from the previous track
        decoder->disconnect(this);
        decoder->stop();
        decoder->deleteLater();
        decoder = nullptr;
      }
      startStreamConnect();
      return;
    }
    stream_mode = false;
    newDecoder();
    decoder->start(current_url);
  }

  void Engine::newDecoder() {
    if (decoder) {
      decoder->disconnect(this);
      decoder->deleteLater();
    }
    decoder = new TrackDecoder(this);
    connect(decoder, &TrackDecoder::firstFormat, this, &Engine::onFirstFormat);
    connect(decoder, &TrackDecoder::pcm, this, &Engine::onPcm);
    connect(decoder, &TrackDecoder::finished, this, &Engine::onDecoderFinished);
    connect(decoder, &TrackDecoder::decodeError, this, &Engine::onDecodeError);
  }

  void Engine::onFirstFormat(const QAudioFormat &format) {
    if (sink) {
      return; // already brought up (e.g. seek restart forces the sink format)
    }
    const QAudioDevice device = outputDevice();
    if (device.isFormatSupported(format) || format_restart_done) {
      setupPlayback(format);
      return;
    }
    format_restart_done = true;
    const QAudioFormat target = nearestSupported(device, format);
    if (decoder) {
      decoder->setPaused(true);
    }
    TrackDecoder *d = decoder;
    QTimer::singleShot(0, this, [this, d, target]() {
      if (decoder != d) {
        return;
      }
      if (stream_mode) {
        stream_source->releaseRead(); // abort the old probe's blocked read so it can be discarded
        decoder->stop();              // join the old demux thread: rearm() below would let it resume
                                      // reading stream_source concurrently with the new decoder
        stream_source->rearm();       // re-open the live device for the new decoder
        newDecoder(); // fresh decoder: the aborted probe's decodeError is disconnected, not treated as stream death
        decoder->requestFormat(target);
        decoder->start(current_url, stream_source); // restart over the live device, never re-open the URL
        return;
      }
      decoder->stop();
      decoder->requestFormat(target);
      decoder->start(current_url);
    });
  }

  void Engine::setupPlayback(const QAudioFormat &format) {
    sink_format = format;
    const int rate = format.sampleRate();
    eq.setSampleRate(rate);
    last_filtered_frame = -1;
    const qint64 begin_f = current_track.isCue() ? qint64(current_track.begin()) * rate / 1000 : 0;
    const qint64 end_f = (current_track.isCue() && current_track.duration() > 0)
                             ? begin_f + qint64(current_track.duration()) * rate / 1000
                             : -1;
    timeline.reset(current_track, current_url, begin_f, end_f, resolveReplayGain(current_track));
    current_segment = 0;
    read_cursor_frame = 0;
    epoch_start_frame = 0;
    about_to_finish_emitted = false;
    cache.openEntry(current_url, format.bytesPerFrame());
    ensureSink(); // on failure recovery is armed; the pending seek still applies below
    if (pending_seek_ms >= 0) {
      const qint64 ms = pending_seek_ms;
      pending_seek_ms = -1;
      setPositionMs(ms); // restore the pre-restart position after a forced format/device rebuild
    }
  }

  bool Engine::createSink() {
    destroySink();
    active_device = outputDevice();
    if (active_device.isNull() || !sink_format.isValid()) {
      return false;
    }
    sink = new QAudioSink(active_device, sink_format, this);
    sink_failed = false;
    sink->setBufferSize(sink_format.bytesForDuration(500000));
    sink->setVolume(volume_pct / 100.0);
    // direct: record the failure before any reset() clears error()
    connect(sink, &QAudioSink::stateChanged, this, [this, s = sink](QAudio::State state) {
      if (s == sink && state == QAudio::StoppedState && s->error() == QAudio::IOError) {
        sink_failed = true;
      }
    });
    // queued: reset()/start() emit stateChanged synchronously, which must not re-enter feedSink mid-mutation
    const quint64 generation = sink_generation;
    connect(sink, &QAudioSink::stateChanged, this, [this, generation](QAudio::State s) {
      if (generation != sink_generation) {
        return; // queued state of an already-replaced sink
      }
      if (s == QAudio::IdleState) {
        feedSink();
        checkEof();
        return;
      }
      // re-read at delivery time: a queued Stopped from reset()/stop() is stale by now
      if (s == QAudio::StoppedState && sink->state() == QAudio::StoppedState &&
          sink->error() == QAudio::IOError) {
        beginOutputRecovery(QStringLiteral("audio output device failed"));
      }
    }, Qt::QueuedConnection);
    sink_io = sink->start();
    if (!sink_io || sink->error() != QAudio::NoError) {
      destroySink(); // never leave a dead sink attached
      return false;
    }
    epoch_start_frame = read_cursor_frame;
    if (current_state != MediaPlayer::PlayingState || catchup_target_frame >= 0) {
      sink->suspend(); // brought up before play(), or mid seek catch-up: maybeFinishCatchUp restarts it
    }
    return true;
  }

  bool Engine::ensureSink() {
    if (!createSink()) {
      beginOutputRecovery(QStringLiteral("cannot open audio output device"));
      return false;
    }
    if (output_recovery_pending) {
      qCWarning(mpzGapless) << "audio output restored on" << active_device.id()
                            << "at frame" << read_cursor_frame;
    }
    cancelOutputRecovery();
    return true;
  }

  void Engine::destroySink() {
    ++sink_generation; // any queued stateChanged of the old sink is stale from here on
    if (sink) {
      sink->reset(); // stop() defers the pipewire disconnect until the ringbuffer drains, which a dead device never does
      sink->stop();
      if (sink_failed) {
        abandonSink();
      } else {
        sink->deleteLater();
      }
      sink = nullptr;
    }
    sink_io = nullptr;
  }

  void Engine::abandonSink() {
    // Qt's PipeWire stream outlives a sink that failed with IOError and keeps calling into it
    sink->disconnect(this);
    sink->setParent(nullptr);
  }

  void Engine::releaseAudio() {
    eof_advance_timer.stop();
    cancelOutputRecovery(); // the retry timer must not build a sink after aboutToQuit
    devices_changed_debounce.stop();
    ++sink_generation;
    pump_timer.stop();
    position_timer.stop();
    if (sink) {
      sink->reset(); // stop() drains synchronously on Linux; drop the buffer first
      sink->stop();
      if (sink_failed) {
        abandonSink();
      } else {
        delete sink; // not deleteLater: the stream must go down while the event loop still runs
      }
      sink = nullptr;
      sink_io = nullptr;
    }
  }

  void Engine::beginOutputRecovery(const QString &reason) {
    if (current_url.isEmpty() || current_state == MediaPlayer::StoppedState) {
      destroySink(); // nothing playing: no position worth parking
      return;
    }
    if (output_recovery_pending) {
      if (!output_recovery_timer.isActive()) {
        output_recovery_timer.start();
      }
      return;
    }
    output_recovery_pending = true;
    const qint64 audible = audibleAbsFrame();
    qCWarning(mpzGapless) << "audio output lost:" << reason << "device" << active_device.id()
                          << "parking at frame" << audible << "read_cursor" << read_cursor_frame;
    destroySink();
    if (catchup_target_frame < 0) {
      // re-feed what the dead sink buffered but never played; the floor guards a backend that
      // zeroes processedUSecs on failure (feedSink never runs more than one buffer ahead)
      const qint64 rate = sink_format.sampleRate();
      const qint64 floor = rate > 0 ? read_cursor_frame - rate : read_cursor_frame;
      read_cursor_frame = qBound(floor, audible, read_cursor_frame);
    }
    epoch_start_frame = read_cursor_frame;
    stall_timer.invalidate(); // parked time must not count toward the stall watchdog
    output_parked_since.start();
    output_recovery_timer.start();
  }

  void Engine::tryRestoreOutput() {
    if (!output_recovery_pending) {
      return;
    }
    if (current_url.isEmpty() || current_state == MediaPlayer::StoppedState) {
      cancelOutputRecovery();
      return;
    }
    if (!sink_format.isValid()) {
      return; // pipeline not up yet; setupPlayback brings the sink with it
    }
    updateEffectiveDevice();
    preferred_device_missing = !output_device_id.isEmpty() && findPreferredDevice().isNull();
    const QAudioDevice device = outputDevice();
    qCDebug(mpzGapless) << "output recovery attempt after" << output_parked_since.elapsed()
                        << "ms on" << device.id();
    if (!device.isNull()) {
      if (!device.isFormatSupported(sink_format) &&
          !sameFormat(nearestSupported(device, sink_format), sink_format)) {
        const qint64 ms = positionMs();
        const Track t = current_track;
        const bool was_playing = current_state == MediaPlayer::PlayingState;
        hardSwitchTo(t); // clears recovery; onFirstFormat picks a format the device supports
        if (!t.isStream()) {
          pending_seek_ms = ms;
        }
        if (was_playing) {
          play();
        }
        return;
      }
      if (ensureSink()) {
        feedSink();
        return;
      }
    }
    if (output_parked_since.elapsed() > kOutputGiveUpMs) {
      abandonOutputRecovery(device.isNull() ? QStringLiteral("no audio output device available")
                                            : QStringLiteral("cannot open audio output device"));
    }
  }

  void Engine::cancelOutputRecovery() {
    output_recovery_pending = false;
    output_recovery_timer.stop();
    output_parked_since.invalidate();
  }

  void Engine::abandonOutputRecovery(const QString &reason) {
    cancelOutputRecovery();
    qCWarning(mpzGapless) << "audio output recovery gave up:" << reason;
    advance_on_eof = false; // a dead output must not walk the playlist
    setState(MediaPlayer::StoppedState);
    emit error(reason);
  }

  void Engine::sinkEnsureStarted() {
    if (sink && sink->state() == QAudio::StoppedState) {
      sink_io = sink->start();
      if (!sink_io || sink->error() != QAudio::NoError) {
        beginOutputRecovery(QStringLiteral("cannot restart audio output device"));
        return;
      }
      epoch_start_frame = read_cursor_frame;
    }
  }

  void Engine::onPcm(const QUrl &url, const QByteArray &bytes) {
    if (url != current_url) {
      return;
    }
    if (crossfade.mixRampEnabled() && !stream_mode && sink_format.isValid()) {
      current_trace.add(sink_format, cache.frontierFrame(url), bytes.constData(),
                        bytes.size() / sink_format.bytesPerFrame());
    }
    cache.append(url, bytes.constData(), bytes.size());
    feedSink();
    applyBackPressure();
  }

  void Engine::onDecoderFinished(const QUrl &url, qint64 total_frames) {
    if (url != current_url) {
      return;
    }
    // Streams reach here only on a real end (the blocking StreamSource EOFs only when the socket is dead and the ring drained):
    // closeSegment lets the buffered PCM play out, then checkEof -> finishPlayback advances, exactly like QMediaPlayer.
    decoder_finished = true;
    decoder_total_frames = total_frames;
    for (int i = 0; i < timeline.segmentCount(); i++) {
      if (timeline.segmentUrl(i) != url) {
        continue;
      }
      const qint64 end_abs = timeline.segmentEndAbs(i);
      const qint64 end_in_file =
          end_abs < 0 ? -1 : timeline.segmentBeginInFile(i) + (end_abs - timeline.segmentStartAbs(i));
      if (end_in_file < 0 || end_in_file > total_frames) {
        timeline.closeSegment(i, total_frames); // VBR drift: clamp every region of this file to the real length
      }
    }
    if (prepared_append_deferred) {
      appendPreparedSegment();
    }
  }

  void Engine::onDecodeError(const QUrl &url, const QString &message) {
    if (url != current_url) {
      return;
    }
    qCWarning(mpzGapless) << "decode error" << url << message;
    emit error(message);
    decoder_finished = true;
    eof_done = true;
    finishPlayback();
  }

  void Engine::play() {
    if (output_recovery_pending) {
      synthetic_playing_on_play = false;
      setState(MediaPlayer::PlayingState); // before the attempt: createSink must not suspend the new sink
      tryRestoreOutput();                  // explicit user action: retry now instead of on the next tick
      return;
    }
    if (stream_mode && !sink) {
      setState(MediaPlayer::PlayingState); // optimistic while the ring fills; the sink comes up active
      return;
    }
    const bool synthetic = synthetic_playing_on_play;
    synthetic_playing_on_play = false;
    setState(MediaPlayer::PlayingState); // first: a sink failure below must arm recovery, not be dropped
    if (!sink && sink_format.isValid() && !ensureSink()) {
      return; // output died earlier; recovery is armed
    }
    if (synthetic) {
      if (sink && sink->state() == QAudio::SuspendedState) {
        sink->resume();
      }
      return;
    }
    if (sink && catchup_target_frame < 0) { // during seek catch-up the sink stays suspended; maybeFinishCatchUp resumes it at the target
      sinkEnsureStarted();
      if (sink && sink->state() == QAudio::SuspendedState) {
        sink->resume();
      }
    }
  }

  void Engine::pause() {
    if (current_state == MediaPlayer::PausedState) {
      play();
      return;
    }
    if (sink) {
      sink->suspend();
    }
    setState(MediaPlayer::PausedState);
  }

  void Engine::stop() {
    eof_advance_timer.stop();
    teardownStream();
    resetPreparedState();
    advance_on_eof = false;
    synthetic_playing_on_play = false;
    boundary_adopt_uid = 0;
    pending_seek_ms = -1;
    cancelOutputRecovery();
    if (sink) {
      sink->reset();
      sink->stop();
      sink_io = nullptr;
    }
    if (decoder) {
      decoder->stop();
    }
    if (current_state != MediaPlayer::StoppedState) {
      setState(MediaPlayer::StoppedState); // Controller clears the track from its Stopped handler; a redundant emit here recurses
    }
  }

  void Engine::clearTrack() {
    teardownStream();
    stop();
    cache.clear();
    timeline.clear();
    current_trace.reset();
    destroySink();
    if (decoder) {
      decoder->deleteLater();
      decoder = nullptr;
    }
    current_url = QUrl();
    current_track = Track();
    current_segment = 0;
    read_cursor_frame = 0;
    epoch_start_frame = 0;
    catchup_target_frame = -1;
    pending_seek_ms = -1;
    boundary_adopt_uid = 0;
    decoder_finished = false;
    eof_done = false;
    about_to_finish_emitted = false;
    synthetic_playing_on_play = false;
    stall_timer.invalidate();
    stall_last_audible = -1;
    stall_recovery_audible = -1;
    stall_fallback_done = false;
    sink_format = QAudioFormat();
  }

  void Engine::setPositionMs(qint64 ms) {
    if (stream_mode) {
      return;
    }
    const int rate = sink_format.sampleRate();
    if (rate <= 0 || timeline.segmentCount() == 0) {
      return;
    }
    timeline.dropLeadIn(current_segment);
    const qint64 target_abs = timeline.absoluteForTrackMs(current_segment, ms, rate);
    if (target_abs < 0) {
      return;
    }
    eof_advance_timer.stop();
    const qint64 target_in_file = inFileFrame(target_abs);
    const qint64 first = cache.firstFrame(current_url);
    const qint64 frontier = cache.frontierFrame(current_url);
    eof_done = false;
    if (target_in_file >= first && target_in_file < frontier) {
      read_cursor_frame = target_abs;
      epoch_start_frame = target_abs;
      catchup_target_frame = -1;
      if (sink) {
        sink_io = nullptr;
        sink->reset();
        sink_io = sink->start();
        if (current_state != MediaPlayer::PlayingState) {
          sink->suspend();
        }
      }
    } else if (target_in_file >= frontier) {
      catchUpTo(target_abs);
    } else {
      restartDecoderForSeek(target_abs);
    }
    emit positionChanged(ms);
  }

  void Engine::catchUpTo(qint64 target_abs) {
    // Sink stays silent; feeding resumes once the decode frontier reaches the target.
    catchup_target_frame = target_abs;
    read_cursor_frame = target_abs;
    if (decoder) {
      decoder->setPaused(false);
    }
    if (sink && sink->state() != QAudio::SuspendedState) {
      sink->suspend();
    }
  }

  void Engine::restartDecoderForSeek(qint64 target_abs) {
    // Target is behind the retained window; the decoder cannot seek, so re-open the entry and discard-append from the file start until the target frame.
    cache.dropEntry(current_url);
    cache.openEntry(current_url, sink_format.bytesPerFrame());
    newDecoder();
    decoder->requestFormat(sink_format);
    decoder->start(current_url);
    decoder_finished = false;
    catchUpTo(target_abs);
  }

  void Engine::maybeFinishCatchUp() {
    const qint64 target_in_file = inFileFrame(catchup_target_frame);
    if (cache.frontierFrame(current_url) < target_in_file && !decoder_finished) {
      return;
    }
    read_cursor_frame = catchup_target_frame;
    epoch_start_frame = catchup_target_frame; // re-anchor the sink clock to the seek target
    catchup_target_frame = -1;
    if (sink) {
      sink_io = nullptr;
      sink->reset();
      sink_io = sink->start();
      if (current_state != MediaPlayer::PlayingState) {
        sink->suspend();
      }
    }
  }

  void Engine::setVolume(int pct) {
    volume_pct = pct;
    if (sink) {
      sink->setVolume(pct / 100.0);
    }
  }

  void Engine::setEqualizer(const Eq::EqProfile &profile, bool enabled) {
    eq.setAutoPreamp(profile.auto_preamp);
    eq.setBands(Eq::toStdBands(profile.bands));
    eq.setPreampDb(profile.preamp_db);
    eq.setEnabled(enabled);
    last_filtered_frame = -1;
  }

  void Engine::setCrossfade(const Crossfade::Settings &settings) {
    crossfade = settings;
    if (!crossfade.mixRampEnabled()) {
      current_trace.reset();
      prepared_trace.reset();
    }
    if (prepared_append_deferred && decoder_finished) {
      appendPreparedSegment();
    }
  }

  double Engine::resolveReplayGain(const Track &t) const {
    return rg_resolver ? rg_resolver(t) : 0.0;
  }

  void Engine::setReplayGainResolver(std::function<double(const Track &)> fn) {
    rg_resolver = std::move(fn);
    refreshReplayGain();
  }

  void Engine::refreshReplayGain() {
    for (int i = 0; i < timeline.segmentCount(); i++) {
      timeline.setSegmentGainDb(i, resolveReplayGain(timeline.segmentTrack(i)));
    }
  }

  void Engine::prepareNextTrack(const Track &t) {
    resetPreparedState();
    if (stream_mode) {
      return;
    }
    if (t.uid() == 0 || current_state == MediaPlayer::StoppedState || sink_format.sampleRate() <= 0) {
      qCDebug(mpzGapless) << "prepare none" << t.uid() << "state" << current_state;
      return;
    }
    if (t.url() == current_url) {
      prepareSameFileContinuation(t);
    } else {
      prepareNewFile(t);
    }
  }

  void Engine::prepareSameFileContinuation(const Track &t) {
    const int rate = sink_format.sampleRate();
    const int last = timeline.segmentCount() - 1;
    if (last < 0 || timeline.segmentTrack(last).uid() == t.uid() || timeline.segmentEndAbs(last) < 0) {
      return;
    }
    const qint64 begin_f = qint64(t.begin()) * rate / 1000;
    const qint64 end_f = t.duration() > 0 ? begin_f + qint64(t.duration()) * rate / 1000 : -1;
    if (timeline.appendSegment(t, current_url, begin_f, end_f, resolveReplayGain(t)) < 0) {
      return;
    }
    prepared_url = current_url;
    prepared_track = t;
    prepared_begin_frame = begin_f;
    prepared_end_frame = end_f;
    prepared_segment_appended = true;
    qCDebug(mpzGapless) << "prepare same-file" << t.uid();
  }

  void Engine::prepareNewFile(const Track &t) {
    prepared_url = t.url();
    prepared_track = t;
    prebuffer_decoder = new TrackDecoder(this);
    connect(prebuffer_decoder, &TrackDecoder::firstFormat, this, &Engine::onPrebufferFirstFormat);
    connect(prebuffer_decoder, &TrackDecoder::pcm, this, &Engine::onPrebufferPcm);
    connect(prebuffer_decoder, &TrackDecoder::finished, this, &Engine::onPrebufferFinished);
    connect(prebuffer_decoder, &TrackDecoder::decodeError, this, &Engine::onPrebufferError);
    prebuffer_decoder->start(prepared_url);
  }

  void Engine::onPrebufferFirstFormat(const QAudioFormat &format) {
    const int rate = format.sampleRate();
    if (rate <= 0) {
      return;
    }
    prepared_format = format;
    prepared_begin_frame = prepared_track.isCue() ? qint64(prepared_track.begin()) * rate / 1000 : 0;
    prepared_end_frame = prepared_track.duration() > 0
                             ? prepared_begin_frame + qint64(prepared_track.duration()) * rate / 1000
                             : -1;
    prepared_cap_bytes = prebufferCapBytes(format);
    cache.setPrebufferEntry(prepared_url, format.bytesPerFrame(), prepared_cap_bytes);
    cache.protect(prepared_url, prepared_begin_frame); // pin the head so the capped ring holds the track start
    const bool continuous = sameFormat(format, sink_format);
    qCDebug(mpzGapless) << "prepare" << (continuous ? "continuous" : "drain-restart") << prepared_url;
    if (continuous) {
      if (decoder_finished) {
        appendPreparedSegment();
      } else {
        prepared_append_deferred = true; // continuous append waits until the current segment closes
      }
    } else {
      prepared_drain_restart = true;
    }
  }

  void Engine::onPrebufferPcm(const QUrl &url, const QByteArray &bytes) {
    if (url != prepared_url || !prebuffer_decoder) {
      return;
    }
    if (crossfade.mixRampEnabled() && prepared_format.isValid()) {
      prepared_trace.add(prepared_format, cache.frontierFrame(url), bytes.constData(),
                         bytes.size() / prepared_format.bytesPerFrame());
    }
    cache.append(url, bytes.constData(), bytes.size());
    feedSink();
    prebuffer_decoder->setPaused(!cache.wantsMoreData(prepared_url));
  }

  void Engine::onPrebufferFinished(const QUrl &url, qint64 total_frames) {
    if (url != prepared_url) {
      return;
    }
    prepared_decoder_finished = true;
    prepared_total_frames = total_frames;
    if (prepared_segment_appended) {
      const int idx = timeline.segmentCount() - 1;
      const qint64 end_abs = timeline.segmentEndAbs(idx);
      const qint64 end_in_file =
          end_abs < 0 ? -1 : timeline.segmentBeginInFile(idx) + (end_abs - timeline.segmentStartAbs(idx));
      if (end_in_file < 0 || end_in_file > total_frames) {
        timeline.closeSegment(idx, total_frames);
      }
    }
  }

  void Engine::onPrebufferError(const QUrl &url, const QString &message) {
    if (url != prepared_url) {
      return;
    }
    qCWarning(mpzGapless) << "prebuffer error" << url << message;
    resetPreparedState(); // next stays unprepared; the current file still advances via EOF
  }

  qint64 Engine::preparedEndFrame() const {
    qint64 end = prepared_end_frame;
    if (prepared_decoder_finished && (end < 0 || end > prepared_total_frames)) {
      end = prepared_total_frames;
    }
    return end;
  }

  void Engine::appendPreparedSegment() {
    if (prepared_segment_appended || prepared_url.isEmpty()) {
      return;
    }
    const int last = timeline.segmentCount() - 1;
    if (last >= 0 && timeline.segmentEndAbs(last) < 0) {
      prepared_append_deferred = true; // current segment still open; retry once it closes
      return;
    }
    const std::optional<Fade> plan = planFade();
    if (!plan) {
      prepared_append_deferred = true; // MixRamp is still measuring the start of the next track
      return;
    }
    const int idx = timeline.appendSegment(prepared_track, prepared_url, prepared_begin_frame + plan->frames,
                                           preparedEndFrame(), resolveReplayGain(prepared_track), plan->frames);
    if (idx < 0) {
      prepared_append_deferred = true;
      return;
    }
    if (plan->frames > 0) {
      fade = *plan;
      fade.segment = idx;
      qCDebug(mpzGapless) << "fade" << (fade.sum ? "mixramp" : "crossfade")
                          << double(fade.frames) / sink_format.sampleRate() << "s into" << prepared_track.uid();
    }
    prepared_segment_appended = true;
    prepared_append_deferred = false;
  }

  std::optional<Engine::Fade> Engine::planFade() const {
    const Fade none;
    const int last = timeline.segmentCount() - 1;
    const int rate = sink_format.sampleRate();
    if (!crossfade.enabled() || stream_mode || last < 0 || rate <= 0 || prepared_url == current_url ||
        timeline.segmentUrl(last) != current_url || !sameFormat(prepared_format, sink_format) ||
        !Crossfade::supportsFormat(sink_format.sampleFormat())) {
      return none;
    }
    if (crossfade.skip_album && Crossfade::isNextAlbumTrack(timeline.segmentTrack(last), prepared_track)) {
      qCDebug(mpzGapless) << "fade skipped: next track of the album" << prepared_track.uid();
      return none;
    }
    const qint64 old_start = timeline.segmentStartAbs(last);
    const qint64 old_end = timeline.segmentEndAbs(last);
    const qint64 old_len = old_end - old_start + timeline.segmentLeadIn(last);
    const qint64 prepared_end = preparedEndFrame();
    const qint64 new_len = prepared_end >= 0 ? prepared_end - prepared_begin_frame
                                             : qint64(prepared_track.duration()) * rate / 1000;
    const qint64 min_len = Crossfade::kMinTrackMs * rate / 1000;
    if (old_len < min_len || new_len < min_len) {
      return none;
    }
    // the incoming head stays in the capped prebuffer until the boundary; keep 1 s for the sink's read-ahead
    const qint64 head_capacity = prepared_cap_bytes / sink_format.bytesPerFrame() - rate;
    Fade plan;
    plan.frames = qint64(crossfade.seconds) * rate;
    if (crossfade.mixramp) {
      const qint64 window = qint64(Crossfade::kMixRampWindowSeconds) * rate;
      const qint64 head_limit = prepared_begin_frame + qMin(qMin(window, head_capacity), new_len);
      const LoudnessTrace::Quiet head = prepared_trace.quietHead(
          prepared_begin_frame, crossfade.mixramp_db - resolveReplayGain(prepared_track), head_limit);
      const bool head_settled = head.kind != LoudnessTrace::Quiet::Unavailable || prepared_decoder_finished ||
                                !cache.wantsMoreData(prepared_url);
      if (!head_settled && read_cursor_frame < old_end - plan.frames - rate) {
        return std::nullopt;
      }
      const qint64 old_end_in_file = timeline.segmentBeginInFile(last) + (old_end - old_start);
      const LoudnessTrace::Quiet tail =
          current_trace.quietTail(old_end_in_file, crossfade.mixramp_db - timeline.segmentGainDb(last),
                                  old_end_in_file - qMin(window, old_len));
      if (head.kind == LoudnessTrace::Quiet::Found && tail.kind == LoudnessTrace::Quiet::Found) {
        plan.frames = qint64(Crossfade::mixRampOverlapSeconds(head.seconds, tail.seconds) * rate);
        plan.sum = true;
      } else if (head.kind != LoudnessTrace::Quiet::Unavailable && tail.kind != LoudnessTrace::Quiet::Unavailable) {
        plan.frames = 0; // a song never crosses the level: gapless, as in MPD
      }
      qCDebug(mpzGapless) << "mixramp head" << head.kind << head.seconds << "tail" << tail.kind << tail.seconds;
    }
    plan.frames = qMin(qMin(plan.frames, qMin(old_len, new_len) / 2), qMin(head_capacity, old_end - read_cursor_frame));
    if (plan.frames < rate / 10) {
      return none;
    }
    return plan;
  }

  qint64 Engine::fadeStartAbs(int segment) const {
    if (fade.frames <= 0 || fade.segment != segment + 1 || fade.segment >= timeline.segmentCount()) {
      return -1;
    }
    return timeline.segmentStartAbs(fade.segment) - fade.frames;
  }

  qint64 Engine::prebufferCapBytes(const QAudioFormat &format) const {
    const int seconds = qMax(kPrebufferSeconds, crossfade.enabled() ? crossfade.windowSeconds() + kFadeHeadMarginSeconds : 0);
    return qMin(cache_budget * 15 / 100, format.bytesForDuration(qint64(seconds) * 1000000));
  }

  void Engine::performDrainRestart() {
    destroySink();
    const QAudioDevice device = outputDevice();
    QAudioFormat chosen = prepared_format;
    if (!device.isFormatSupported(chosen)) {
      chosen = nearestSupported(device, prepared_format);
    }
    const bool reformat = !sameFormat(chosen, prepared_format);
    qCDebug(mpzGapless) << "drain-restart" << prepared_url << "reformat" << reformat;
    cache.promote(prepared_url);
    if (decoder) {
      decoder->disconnect(this);
      decoder->deleteLater();
    }
    decoder = prebuffer_decoder;
    prebuffer_decoder = nullptr;
    decoder->disconnect(this);
    connect(decoder, &TrackDecoder::firstFormat, this, &Engine::onFirstFormat);
    connect(decoder, &TrackDecoder::pcm, this, &Engine::onPcm);
    connect(decoder, &TrackDecoder::finished, this, &Engine::onDecoderFinished);
    connect(decoder, &TrackDecoder::decodeError, this, &Engine::onDecodeError);
    current_trace = std::move(prepared_trace);
    sink_format = chosen;
    current_url = prepared_url;
    current_track = prepared_track;
    current_segment = 0;
    read_cursor_frame = 0;
    epoch_start_frame = 0;
    about_to_finish_emitted = false;
    eof_done = false;
    if (reformat) {
      // prepared native format unsupported on the device: re-decode into the supported format (the prebuffered native PCM and native-rate frames are unusable)
      const int rate = chosen.sampleRate();
      const qint64 begin_f = current_track.isCue() ? qint64(current_track.begin()) * rate / 1000 : 0;
      const qint64 end_f = (current_track.isCue() && current_track.duration() > 0)
                               ? begin_f + qint64(current_track.duration()) * rate / 1000
                               : -1;
      cache.dropEntry(current_url);
      cache.openEntry(current_url, chosen.bytesPerFrame());
      timeline.reset(current_track, current_url, begin_f, end_f, resolveReplayGain(current_track));
      decoder_finished = false;
      decoder_total_frames = 0;
      decoder->stop();
      decoder->requestFormat(chosen);
      decoder->start(current_url);
    } else {
      decoder_finished = prepared_decoder_finished;
      decoder_total_frames = prepared_total_frames;
      timeline.reset(prepared_track, prepared_url, prepared_begin_frame, preparedEndFrame(),
                     resolveReplayGain(prepared_track));
    }
    clearPreparedFlags();
    boundary_adopt_uid = current_track.uid();
    ensureSink();
    emit positionChanged(0);
    QTimer::singleShot(0, this, [this]() { emit nextRequested(); });
  }

  void Engine::resetPreparedState() {
    if (prebuffer_decoder) {
      prebuffer_decoder->disconnect(this);
      prebuffer_decoder->deleteLater();
      prebuffer_decoder = nullptr;
    }
    if (!prepared_url.isEmpty() && prepared_url != current_url) {
      cache.dropEntry(prepared_url);
    }
    if (prepared_segment_appended && timeline.segmentCount() > current_segment + 1) {
      timeline.removeLastSegment();
    }
    clearPreparedFlags();
  }

  void Engine::clearPreparedFlags() {
    prepared_url = QUrl();
    prepared_track = Track();
    prepared_format = QAudioFormat();
    prepared_begin_frame = 0;
    prepared_end_frame = -1;
    prepared_total_frames = 0;
    prepared_cap_bytes = 0;
    prepared_segment_appended = false;
    prepared_append_deferred = false;
    prepared_drain_restart = false;
    prepared_decoder_finished = false;
    fade = Fade();
    prepared_trace.reset();
  }

  void Engine::setOutputDevice(QByteArray id) {
    output_device_id = id;
    preferred_device_missing = false;
    ++device_change_epoch; // invalidate a pending debounced evaluation
    QAudioDevice target = findPreferredDevice();
    if (target.isNull()) {
      preferred_device_missing = !id.isEmpty();
      target = QMediaDevices::defaultAudioOutput();
    }
    updateEffectiveDevice();
    switchSink(target);
  }

  void Engine::updateEffectiveDevice() {
    const QByteArray effective = findPreferredDevice().isNull() ? QByteArray() : output_device_id;
    if (effective == effective_device_id) {
      return;
    }
    effective_device_id = effective;
    emit effectiveOutputDeviceChanged(effective);
  }

  QAudioDevice Engine::findPreferredDevice() const {
    if (output_device_id.isEmpty()) {
      return QAudioDevice();
    }
    const auto devices = QMediaDevices::audioOutputs();
    for (const auto &device : devices) {
      if (device.id() == output_device_id) {
        return device;
      }
    }
    return QAudioDevice();
  }

  void Engine::evaluateAudioDevice() {
    ++device_change_epoch;
    updateEffectiveDevice();
    const QAudioDevice preferred = findPreferredDevice();
    QAudioDevice target;
    if (preferred.isNull()) {
      preferred_device_missing = !output_device_id.isEmpty();
      target = QMediaDevices::defaultAudioOutput();
      if (sink && active_device.id() == target.id()) {
        return; // already following the default
      }
    } else {
      if (!preferred_device_missing && sink && active_device.id() == preferred.id()) {
        return; // unrelated hotplug: don't disturb playback
      }
      preferred_device_missing = false;
      target = preferred;
    }
    const int epoch = device_change_epoch;
    QTimer::singleShot(0, this, [this, epoch, target]() {
      if (epoch != device_change_epoch) {
        return; // superseded by a newer device change
      }
      switchSink(target);
    });
  }

  void Engine::switchSink(const QAudioDevice &device) {
    if (output_recovery_pending) {
      tryRestoreOutput(); // a topology change is the fastest restore signal there is
      return;
    }
    if (device.isNull()) {
      active_device = device;
      if (sink) {
        beginOutputRecovery(QStringLiteral("no audio output device available"));
      }
      return;
    }
    if (!sink) {
      active_device = device; // stopped/no track: createSink re-resolves on the next start
      return;
    }
    if (device.id() == active_device.id()) {
      return;
    }
    qCDebug(mpzGapless) << "device switchSink" << active_device.id() << "->" << device.id();
    const qint64 captured_frame = audibleAbsFrame();
    const qint64 captured_ms = positionMs();
    sink->reset(); // discard buffered audio; do not drain
    read_cursor_frame = captured_frame;
    if (!device.isFormatSupported(sink_format)) {
      const QAudioFormat target = nearestSupported(device, sink_format);
      if (!sameFormat(target, sink_format)) {
        const Track t = current_track;
        hardSwitchTo(t); // rebuild pipeline; onFirstFormat picks the device's supported format at the new rate
        if (t.isStream()) {
          return; // stream: no seek to restore; position restarts at 0
        }
        pending_seek_ms = captured_ms;
        return;
      }
    }
    if (ensureSink()) { // rebuild on the new device; epoch re-anchored to the captured frame
      feedSink();
    }
  }

  void Engine::onPumpTick() {
    if (catchup_target_frame >= 0) {
      maybeFinishCatchUp();
    }
    protectCache();
    if (output_recovery_pending) {
      applyBackPressure(); // PcmCache::append has no cap of its own: keep the decoder in check
      return;
    }
    if (sink && sink->state() == QAudio::StoppedState && sink->error() == QAudio::IOError) {
      beginOutputRecovery(QStringLiteral("audio output device failed")); // backends that never deliver stateChanged
      return;
    }
    if (prepared_append_deferred && decoder_finished && crossfade.mixRampEnabled()) {
      appendPreparedSegment();
    }
    feedSink();
    applyBackPressure();
    maybeEmitAboutToFinish();
    checkSegmentBoundary();
    checkEof();
    if (!stream_mode) {
      checkStalled(); // streams handle stalls via the ring + blocking read, not a restart
    }
  }

  void Engine::checkStalled() {
    if (catchup_target_frame >= 0 || eof_done) {
      stall_timer.invalidate();
      return;
    }
    const qint64 audible = audibleAbsFrame();
    if (audible != stall_last_audible || !stall_timer.isValid()) {
      stall_last_audible = audible;
      stall_timer.restart();
      return;
    }
    if (stall_timer.elapsed() < 10000) {
      return;
    }
    stall_timer.restart();
    qCWarning(mpzGapless) << "stalled at" << audible << current_url
                          << "segment" << current_segment << "of" << timeline.segmentCount()
                          << "read_cursor" << read_cursor_frame
                          << "decoder_finished" << decoder_finished
                          << "cache" << cache.firstFrame(current_url) << ".." << cache.frontierFrame(current_url)
                          << "prepared" << prepared_url
                          << "appended" << prepared_segment_appended << "deferred" << prepared_append_deferred
                          << "drain_restart" << prepared_drain_restart
                          << "sink" << (sink ? sink->state() : QAudio::StoppedState);
    if (audible == stall_recovery_audible) {
      if (!stall_fallback_done) {
        stall_fallback_done = true;
        qCWarning(mpzGapless) << "stall recovery failed, skipping to next track";
        finishPlayback();
      }
      return;
    }
    qCWarning(mpzGapless) << "stall recovery: restarting current track";
    const qint64 ms = positionMs();
    const Track t = current_track;
    const bool adv = advance_on_eof;
    hardSwitchTo(t);
    advance_on_eof = adv; // no play() follows the restart; keep EOF-advance armed
    pending_seek_ms = ms;
    stall_recovery_audible = audible; // after hardSwitchTo: it clears the stall trackers
  }

  void Engine::emitPosition() {
    emit positionChanged(positionMs());
  }

  void Engine::feedSink() {
    if (!sink || !sink_io || current_state != MediaPlayer::PlayingState || catchup_target_frame >= 0) {
      return;
    }
    const int bpf = sink_format.bytesPerFrame();
    if (bpf <= 0) {
      return;
    }
    qint64 free_bytes = sink->bytesFree();
    QByteArray chunk;
    QByteArray head;
    while (free_bytes >= bpf) {
      const Timeline::Pos pos = timeline.map(read_cursor_frame);
      if (pos.segment < 0) {
        break;
      }
      qint64 want = free_bytes / bpf;
      const qint64 seg_end = timeline.segmentEndAbs(pos.segment);
      if (seg_end >= 0) {
        const qint64 room = seg_end - read_cursor_frame;
        if (room <= 0) {
          break;
        }
        want = qMin(want, room);
      }
      const qint64 fade_start = fadeStartAbs(pos.segment);
      const bool fading = fade_start >= 0 && read_cursor_frame >= fade_start;
      if (fade_start >= 0 && !fading) {
        want = qMin(want, fade_start - read_cursor_frame);
      }
      chunk.resize(static_cast<int>(want * bpf));
      qint64 got = cache.read(timeline.segmentUrl(pos.segment), pos.track_frame, chunk.data(), want);
      if (got <= 0) {
        break;
      }
      // Not current_track: it follows the audible clock, a sink buffer behind.
      double gain_db = timeline.segmentGainDb(pos.segment);
      if (fading) {
        const qint64 offset = read_cursor_frame - fade_start;
        head.resize(static_cast<int>(got * bpf));
        got = cache.read(timeline.segmentUrl(fade.segment),
                         timeline.segmentBeginInFile(fade.segment) - fade.frames + offset, head.data(), got);
        if (got <= 0) {
          break;
        }
        mixer.mix(chunk.data(), head.constData(), got, sink_format, offset, fade.frames, gain_db,
                  timeline.segmentGainDb(fade.segment), fade.sum);
        gain_db = 0.0;
      }
      eq.setExtraGainDb(gain_db);
      if (!eq.isPassthrough()) {
        if (read_cursor_frame != last_filtered_frame) {
          eq.reset();
        }
        applyEq(chunk.data(), got);
        last_filtered_frame = read_cursor_frame + got;
      }
      const qint64 wrote = sink_io->write(chunk.constData(), got * bpf);
      if (wrote <= 0) {
        break;
      }
      read_cursor_frame += wrote / bpf;
      free_bytes -= wrote;
      if (wrote < got * bpf) {
        break;
      }
    }
  }

  void Engine::applyEq(char *data, qint64 frames) {
    const int ch = sink_format.channelCount();
    if (frames <= 0 || ch <= 0) {
      return;
    }
    switch (sink_format.sampleFormat()) {
      case QAudioFormat::Float:
        eq.processFloat(reinterpret_cast<float *>(data), static_cast<std::size_t>(frames), ch);
        break;
      case QAudioFormat::Int16:
        eq.processInt16(reinterpret_cast<int16_t *>(data), static_cast<std::size_t>(frames), ch);
        break;
      case QAudioFormat::Int32:
        eq.processInt32(reinterpret_cast<int32_t *>(data), static_cast<std::size_t>(frames), ch);
        break;
      default:
        break; // UInt8 / Unknown: leave untouched rather than corrupt samples
    }
  }

  void Engine::applyBackPressure() {
    maybeCloseCurrentAtFrontier();
    if (!decoder) {
      return;
    }
    if (catchup_target_frame >= 0) {
      decoder->setPaused(false);
      return;
    }
    if (stream_mode) {
      // Keep only a small PCM runway so the decoder pulls the ring at playback rate:
      // the Stream ring then stays near threshold, fills on pause, drains on stall.
      const int rate = sink_format.sampleRate();
      const qint64 runway = cache.frontierFrame(current_url) - inFileFrame(read_cursor_frame);
      const qint64 target = rate > 0 ? qint64(rate) * kStreamRunwaySeconds : 0;
      decoder->setPaused(rate > 0 && runway >= target);
      return;
    }
    decoder->setPaused(!cache.wantsMoreData(current_url));
  }

  qint64 Engine::currentFileNeededEnd() const {
    int last = -1;
    for (int i = 0; i < timeline.segmentCount(); i++) {
      if (timeline.segmentUrl(i) == current_url) {
        last = i;
      }
    }
    if (last < 0) {
      return -1;
    }
    const qint64 end_abs = timeline.segmentEndAbs(last);
    if (end_abs < 0) {
      return -1; // last region of this file still open: a real EOF is still required
    }
    return timeline.segmentBeginInFile(last) + (end_abs - timeline.segmentStartAbs(last));
  }

  void Engine::maybeCloseCurrentAtFrontier() {
    // CUE track ending mid-file with a cross-file next prepared: once the file is decoded up to that track's end there
    // is nothing more to wait for, so synthesize EOF instead of letting back-pressure pause the decoder forever.
    if (decoder_finished || prepared_url.isEmpty() || prepared_url == current_url) {
      return;
    }
    const qint64 needed_end = currentFileNeededEnd();
    const qint64 frontier = cache.frontierFrame(current_url);
    if (needed_end < 0 || frontier < needed_end) {
      return;
    }
    if (decoder) {
      decoder->stop();
    }
    decoder_finished = true;
    decoder_total_frames = frontier;
    if (prepared_append_deferred) {
      appendPreparedSegment();
    }
    checkEof();
  }

  void Engine::protectCache() {
    if (current_url.isEmpty()) {
      return;
    }
    const int rate = sink_format.sampleRate();
    const qint64 reserve = rate > 0 ? qint64(30) * rate : 0;
    // during forward-seek catch-up the sink is frozen; anchor to the seek target so
    // the skipped span is evictable instead of pinned behind the frozen audible frame
    const qint64 anchor = catchup_target_frame >= 0 ? catchup_target_frame : audibleAbsFrame();
    cache.protect(current_url, inFileFrame(anchor) - reserve);
  }

  void Engine::maybeEmitAboutToFinish() {
    if (about_to_finish_emitted) {
      return;
    }
    const qint64 end = timeline.segmentEndAbs(current_segment);
    const int rate = sink_format.sampleRate();
    if (end < 0 || rate <= 0) {
      return;
    }
    const qint64 lead = qint64(kAboutToFinishLeadSeconds + crossfade.windowSeconds()) * rate;
    const qint64 start = timeline.segmentStartAbs(current_segment);
    const qint64 threshold = (end - start <= lead) ? start : end - lead;
    if (audibleAbsFrame() >= threshold) {
      about_to_finish_emitted = true;
      emit aboutToFinish();
    }
  }

  void Engine::checkSegmentBoundary() {
    const qint64 end = timeline.segmentEndAbs(current_segment);
    if (end < 0 || current_segment + 1 >= timeline.segmentCount()) {
      return;
    }
    if (audibleAbsFrame() < end) {
      return;
    }
    const int next = current_segment + 1;
    const bool cross_file = timeline.segmentUrl(next) != current_url;
    if (cross_file && prebuffer_decoder) {
      cache.promote(timeline.segmentUrl(next));
      decoder->disconnect(this);
      decoder->deleteLater();
      decoder = prebuffer_decoder;
      prebuffer_decoder = nullptr;
      decoder->disconnect(this);
      connect(decoder, &TrackDecoder::firstFormat, this, &Engine::onFirstFormat);
      connect(decoder, &TrackDecoder::pcm, this, &Engine::onPcm);
      connect(decoder, &TrackDecoder::finished, this, &Engine::onDecoderFinished);
      connect(decoder, &TrackDecoder::decodeError, this, &Engine::onDecodeError);
      current_trace = std::move(prepared_trace);
      decoder_finished = prepared_decoder_finished;
      decoder_total_frames = prepared_total_frames;
      current_url = timeline.segmentUrl(next);
      current_track = timeline.segmentTrack(next);
    }
    current_segment = next;
    about_to_finish_emitted = false;
    boundary_adopt_uid = timeline.segmentTrack(next).uid();
    if (prepared_segment_appended && next == timeline.segmentCount() - 1) {
      clearPreparedFlags(); // the prepared segment/decoder/entry are now the current ones
    }
    qCDebug(mpzGapless) << "boundary crossing" << (cross_file ? "cross-file" : "same-file") << boundary_adopt_uid;
    const int rate = sink_format.sampleRate();
    emit positionChanged(rate > 0 ? timeline.segmentLeadIn(next) * 1000 / rate : 0);
    QTimer::singleShot(0, this, [this]() { emit nextRequested(); });
  }

  void Engine::checkEof() {
    // An unprepared CUE region may drain while back-pressure pauses the album decoder.
    const bool cue_without_successor = timeline.segmentTrack(current_segment).isCue() && prepared_url.isEmpty();
    if ((!decoder_finished && !cue_without_successor) || eof_done || output_recovery_pending) {
      return;
    }
    if (current_segment + 1 < timeline.segmentCount()) {
      return;
    }
    const qint64 end = timeline.segmentEndAbs(current_segment);
    if (end < 0 || read_cursor_frame < end) {
      return;
    }
    if (sink) {
      if (sink->state() != QAudio::IdleState) {
        return;
      }
      // Converting the sink's whole microseconds back to frames may lose the final frame.
      if (audibleAbsFrame() < end - 1) {
        return;
      }
    }
    if (prepared_drain_restart) {
      // defer out of the sink's own stateChanged callback so we never destroy the sink in-place
      if (!drain_restart_scheduled) {
        drain_restart_scheduled = true;
        QTimer::singleShot(0, this, [this]() {
          drain_restart_scheduled = false;
          if (prepared_drain_restart) {
            performDrainRestart();
          }
        });
      }
      return;
    }
    eof_done = true;
    const bool played_audio = end > timeline.segmentStartAbs(current_segment);
    finishPlayback(played_audio);
  }

  void Engine::finishPlayback(bool reached_track_end) {
    if (advance_on_eof) {
      qCDebug(mpzGapless) << "EOF fallback advance"; // sink stopped: incoming setTrack hard-starts (no adoption)
      pending_track_finished = reached_track_end;
      eof_advance_timer.start(0);
      emit positionChanged(0);
    } else {
      setState(MediaPlayer::StoppedState);
    }
  }

  void Engine::setState(Playback::MediaPlayer::State s) {
    current_state = s;
    if (s == MediaPlayer::PlayingState) {
      advance_on_eof = true;
      stall_timer.invalidate(); // re-arm on the next tick; time paused/stopped must not count
      pump_timer.start();
      position_timer.start();
    } else if (s == MediaPlayer::PausedState) {
      pump_timer.stop();
      position_timer.start();
    } else {
      pump_timer.stop();
      position_timer.stop();
    }
    emit stateChanged(s);
  }

  qint64 Engine::audibleAbsFrame() const {
    if (!sink) {
      return read_cursor_frame;
    }
    const int rate = sink_format.sampleRate();
    if (rate <= 0) {
      return epoch_start_frame;
    }
    qint64 abs = epoch_start_frame + sink->processedUSecs() * qint64(rate) / 1000000;
    if (abs > read_cursor_frame) {
      abs = read_cursor_frame;
    }
    return abs;
  }

  qint64 Engine::inFileFrame(qint64 abs_frame) const {
    const Timeline::Pos pos = timeline.map(abs_frame);
    return pos.segment >= 0 ? pos.track_frame : abs_frame;
  }

  QAudioDevice Engine::outputDevice() const {
    const QAudioDevice preferred = findPreferredDevice();
    return preferred.isNull() ? QMediaDevices::defaultAudioOutput() : preferred;
  }

  QAudioFormat Engine::nearestSupported(const QAudioDevice &device, const QAudioFormat &format) const {
    QAudioFormat candidate = format;
    candidate.setSampleFormat(QAudioFormat::Int16);
    if (device.isFormatSupported(candidate)) {
      return candidate;
    }
    candidate.setSampleFormat(QAudioFormat::Float);
    if (device.isFormatSupported(candidate)) {
      return candidate;
    }
    return device.preferredFormat();
  }

  void Engine::teardownStream() {
    ++stream_epoch; // drop any stale queued StreamSource callbacks
    if (stream_source && decoder) {
      stream_source->releaseRead(); // unblock the demux read before stopping the decoder
    }
    if (stream_mode && decoder) {
      decoder->disconnect(this);
      decoder->stop();
      decoder->deleteLater();
      decoder = nullptr;
    }
    if (stream_source) {
      stream_source->disconnect(this);
      stream_source->shutdown(); // joins the network thread
      stream_source->deleteLater();
      stream_source = nullptr;
    }
    stream_mode = false;
  }

  void Engine::startStreamConnect() {
    ++stream_epoch;
    stream_source = new StreamSource(stream_threshold_bytes, this);
    const int epoch = stream_epoch;
    connect(stream_source, &StreamSource::ringFillChanged, this, [this, epoch](quint32 c, quint32 t) {
      if (epoch != stream_epoch) {
        return;
      }
      onStreamRingFill(c, t);
    });
    connect(stream_source, &StreamSource::metadataChanged, this, &Engine::streamMetaChanged);
    connect(stream_source, &StreamSource::streamError, this, [this, epoch](const QString &m) {
      if (epoch != stream_epoch) {
        return;
      }
      onStreamError(m);
    });
    connect(stream_source, &StreamSource::streamStopped, this, [this, epoch]() {
      if (epoch != stream_epoch) {
        return;
      }
      onStreamStopped();
    });
    qCDebug(mpzGapless) << "stream connect" << current_url << "epoch" << stream_epoch;
    stream_source->startStream(current_url); // may emit streamError synchronously
  }

  void Engine::startStreamDecoder() {
    // Ring reached the configured size (fill-to-threshold, like QMediaPlayer's start_stream); now decode the
    // live device. Forward-runway back-pressure then reads the ring at playback rate, keeping it near threshold.
    newDecoder();
    if (sink && sink_format.isValid()) {
      decoder->requestFormat(sink_format); // sink already up (device switch): match its format
    }
    decoder->start(current_url, stream_source);
  }

  void Engine::onStreamRingFill(quint32 current, quint32 total) {
    emit streamBufferfillChanged(current, total); // raw ring bytes -> status bar
    if (!decoder && current >= total) {
      qCDebug(mpzGapless) << "stream priming" << current_url;
      startStreamDecoder();
    }
  }

  void Engine::onStreamError(const QString &message) {
    qCWarning(mpzGapless) << "stream error" << current_url << message;
    onStreamStopped(); // pre-audio -> advance/stop; mid-stream -> the decoder's EOF advances
  }

  void Engine::onStreamStopped() {
    if (!sink && !output_recovery_pending) {
      // died before any audio (connect failure / instant end): match QMediaPlayer, which advances to the next item (or stops when there is none)
      teardownStream();
      finishPlayback();
    }
    // mid-stream: the StreamSource goes dead, the demux read drains then EOFs, and
    // onDecoderFinished -> checkEof -> finishPlayback advances. Nothing to do here.
  }
}
