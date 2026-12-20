#include "dispatch.h"
#include "rnjesus.h"

#include <QEventLoop>
#include <QTimer>

namespace Playback {
  Dispatch::Dispatch(Config::Global &conf, PlaylistsUi::Controller *playlists_ui) :
    QObject(nullptr), global_conf(conf), playlists(playlists_ui) {
  }

  PlayerState &Dispatch::state() {
    return player_state;
  }

  QString Dispatch::playbackOrder(const std::shared_ptr<Playlist::Playlist> &plst) const {
    switch (plst != nullptr ? plst->random() : Playlist::Playlist::None) {
      case Playlist::Playlist::Random:
        return "random";
      case Playlist::Playlist::Sequential:
        return "sequential";
      case Playlist::Playlist::SequentialNoLoop:
        return "sequential (no loop)";
      case Playlist::Playlist::RepeatOne:
        return "repeat one";
      case Playlist::Playlist::None:
        break;
    }
    return global_conf.playbackOrder();
  }

  bool Dispatch::repeatOne() const {
    return playbackOrder(playlists->playlistByTrackUid(player_state.playingTrack())) == "repeat one";
  }

  bool Dispatch::stopAfterCurrent() const {
    return stop_after_current;
  }

  bool Dispatch::isRandomMode(const std::shared_ptr<Playlist::Playlist> &plst) const {
    return playbackOrder(plst) == "random";
  }

  void Dispatch::playTrack(const Track &t) {
    pending_next.clear();
    about_to_finish_uid = 0; // a (re)started track gets its own aboutToFinish from the engine
    random_trail.add(t.uid());
    emit play(t);
  }

  Track Dispatch::computeNextTrack(bool &ok, bool &should_stop) const {
    ok = false;
    should_stop = false;

    auto selected_playlist = playlists->playlistByTrackUid(player_state.selectedTrack());
    quint64 current_track_uid = player_state.playingTrack();
    auto current_playlist = playlists->playlistByTrackUid(current_track_uid);
    if (current_playlist == nullptr || current_playlist->tracks().isEmpty()) {
      return Track();
    }

    if (isRandomMode(selected_playlist)) {
      int playlist_size = current_playlist->tracks().size();
      int current_idx = current_playlist->trackIndex(current_track_uid);
      int avoid_window = qMin(playlist_size - 1, 16);
      int chosen = -1;
      const int attempts = qMin(playlist_size * 4, 64);
      for (int i = 0; i < attempts; i++) {
        int candidate = RNJesus::generate(playlist_size);
        if (playlist_size > 1 && candidate == current_idx) {
          continue;
        }
        Track t = current_playlist->tracks().at(candidate);
        if (random_trail.recentlyPlayed(t.uid(), avoid_window)) {
          continue;
        }
        chosen = candidate;
        break;
      }
      if (chosen < 0) {
        chosen = RNJesus::generate(playlist_size);
        if (playlist_size > 1 && chosen == current_idx) {
          chosen = (chosen + 1) % playlist_size;
        }
      }
      ok = true;
      return current_playlist->tracks().at(chosen);
    }

    int current = current_playlist->trackIndex(current_track_uid);
    auto next = current + 1;
    if (next > current_playlist->tracks().size() - 1) {
      if (playbackOrder(selected_playlist) == "sequential (no loop)") {
        should_stop = true;
        return Track();
      }
      ok = true;
      return current_playlist->tracks().at(0);
    }
    ok = true;
    return current_playlist->tracks().at(next);
  }

  Track Dispatch::followCursorNext() const {
    if (!global_conf.playbackFollowCursor()) {
      return Track();
    }
    auto selected_playlist = playlists->playlistByTrackUid(player_state.selectedTrack());
    if (selected_playlist == nullptr) {
      return Track();
    }
    Track selected_track = selected_playlist->trackBy(player_state.selectedTrack());
    if (!player_state.followedCursor() && player_state.playingTrack() != selected_track.uid()) {
      return selected_track;
    }
    return Track();
  }

  void Dispatch::on_nextRequested(bool no_progress) {
    Track follow = followCursorNext();
    if (follow.uid() != 0) {
      consecutive_skips = 0;
      playTrack(follow);
      return;
    }

    if (no_progress) {
      // Bound automatic retries even when the playlist wraps or shuffles.
      const auto playlist = playlists->playlistByTrackUid(player_state.playingTrack());
      ++consecutive_skips;
      if (!playlist || consecutive_skips >= playlist->tracks().size()) {
        emit stop();
        return;
      }
    } else {
      consecutive_skips = 0;
    }

    if (pending_next.validFor(player_state.playingTrack())) {
      bool ok = false;
      bool should_stop = false;
      Track fresh = computeNextTrack(ok, should_stop);
      if (should_stop) {
        pending_next.clear(); // order changed to no-loop at the very end: end-of-track semantics win
        emit stop();
        return;
      }
      auto selected_playlist = playlists->playlistByTrackUid(player_state.selectedTrack());
      if (isRandomMode(selected_playlist) != pending_random_mode) {
        pending_next.clear(); // random-mode toggled in the final seconds: use the fresh pick
        if (ok) {
          playTrack(fresh);
        }
        return;
      }
      Track pending_track = pending_next.take();
      if (playlists->playlistByTrackUid(pending_track.uid()) != nullptr) {
        playTrack(pending_track);
        return;
      }
    }

    bool ok = false;
    bool should_stop = false;
    Track t = computeNextTrack(ok, should_stop);
    if (should_stop || !ok) {
      emit stop(); // nothing left to play: stopping beats sitting silent in a playing state
      return;
    }
    playTrack(t);
  }

  void Dispatch::on_trackFinished() {
    consecutive_skips = 0;
    if (stop_after_current) {
      emit stop();
      return;
    }
    if (repeatOne()) {
      const quint64 uid = player_state.playingTrack();
      auto playlist = playlists->playlistByTrackUid(uid);
      if (playlist != nullptr) {
        const Track track = playlist->trackBy(uid);
        if (track.uid() != 0 && !track.isStream()) {
          playTrack(track);
          return;
        }
      }
    }
    on_nextRequested();
  }

  void Dispatch::on_repeatOneEnabled() {
    pending_next.clear();
    emit prepareNext(Track());
  }

  void Dispatch::on_repeatOneDisabled() {
    const quint64 uid = player_state.playingTrack();
    if (uid != 0 && about_to_finish_uid == uid) {
      // the engine signals aboutToFinish once per track and repeat one ignored it: prepare the boundary now
      on_aboutToFinish();
    }
  }

  void Dispatch::setStopAfterCurrent(bool on) {
    if (stop_after_current == on) {
      return;
    }
    stop_after_current = on;
    emit stopAfterCurrentChanged(on);
    if (on) {
      pending_next.clear();
      emit prepareNext(Track());
      return;
    }
    const quint64 uid = player_state.playingTrack();
    if (uid != 0 && about_to_finish_uid == uid) {
      on_aboutToFinish();
    }
  }

  void Dispatch::on_aboutToFinish() {
    about_to_finish_uid = player_state.playingTrack();
    if (repeatOne() || stop_after_current) {
      return;
    }

    Track candidate = followCursorNext();
    bool ok = candidate.uid() != 0;
    bool should_stop = false;
    if (!ok) {
      candidate = computeNextTrack(ok, should_stop);
    }
    if (ok && !should_stop) {
      pending_next.set(player_state.playingTrack(), candidate);
      pending_random_mode = isRandomMode(playlists->playlistByTrackUid(player_state.selectedTrack()));
      emit prepareNext(candidate);
    } else {
      pending_next.clear();
      emit prepareNext(Track());
    }
  }

  void Dispatch::on_prevRequested() {
    consecutive_skips = 0;
    pending_next.clear();
    quint64 current_track_uid = player_state.playingTrack();
    auto current_playlist = playlists->playlistByTrackUid(current_track_uid);
    if (current_playlist == nullptr || current_playlist->tracks().isEmpty()) {
      return;
    }

    auto selected_playlist = playlists->playlistByTrackUid(player_state.selectedTrack());
    if (isRandomMode(selected_playlist)) {
      auto prev_uid = random_trail.goPrev();
      if (prev_uid != 0) {
        auto prev_playlist = playlists->playlistByTrackUid(prev_uid);
        if (prev_playlist == nullptr) {
          prev_playlist = current_playlist;
        }
        int prev_index = prev_playlist->trackIndex(prev_uid);
        if (prev_index >= 0) {
          Track t = prev_playlist->tracks().at(prev_index);
          // Navigate without re-adding: goPrev already moved the cursor.
          emit play(t);
          return;
        }
      }
    }

    int current = current_playlist->trackIndex(current_track_uid);
    auto prev = current - 1;
    if (prev < 0) {
      auto max = current_playlist->tracks().size() - 1;
      Track t = current_playlist->tracks().at(max);
      playTrack(t);
    } else {
      Track t = current_playlist->tracks().at(prev);
      playTrack(t);
    }
  }

  void Dispatch::on_startFromPlaylistRequested(const std::shared_ptr<Playlist::Playlist> plst) {
    consecutive_skips = 0;
    if (plst != nullptr && !plst->tracks().isEmpty()) {
      Track t = plst->tracks().first();
      playTrack(t);
    }
  }

  void Dispatch::on_trackChangedQuery(const QString &track_path, const QString &playlist_name_hint) {
    if (playlists->playlistsCount() == 0) {
      // on initial load there might no playlists yet
      QEventLoop loop;
      QTimer timer;
      auto conn_loop = connect(playlists, &PlaylistsUi::Controller::asyncLoadFinished, &loop, &QEventLoop::quit);
      auto conn_tmr = connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
      timer.setSingleShot(true);
      timer.start(666);
      loop.exec();
      disconnect(conn_loop);
      disconnect(conn_tmr);
    }

    auto current_playlist = playlists->playlistByName(playlist_name_hint);
    if (!current_playlist) {
      current_playlist = playlists->currentPlaylist();
      if (!current_playlist) {
        return;
      }
    }
    if (current_playlist->tracks().isEmpty()) {
      // on initial app open current playlist may not be loaded yet
      // but mpd is playing
      // wait a bit for playlist load
      for (int i = 0; i < 15; i++) {
        QEventLoop loop;
        QTimer timer;
        connect(&timer, &QTimer::timeout, &loop, &QEventLoop::quit);
        timer.setSingleShot(true);
        timer.start(50);
        loop.exec();
        if (!current_playlist->tracks().isEmpty()) {
          break;
        }
      }
    }
    for (const auto &it : current_playlist->tracks()) {
      if (it.path() == track_path) {
        emit trackChangedQueryComplete(it);
        break;
      }
    }
  }

  void Dispatch::on_startRequested() {
    consecutive_skips = 0;
    quint64 selected_track_uid = player_state.selectedTrack();
    auto selected_playlist = playlists->playlistByTrackUid(selected_track_uid);
    if (selected_playlist == nullptr) {
      auto current = playlists->currentPlaylist();
      if (current == nullptr || current->tracks().isEmpty()) {
        emit noTrackToStart();
        return;
      }
      on_startFromPlaylistRequested(current);
      return;
    }
    Track t = selected_playlist->trackBy(selected_track_uid);
    playTrack(t);
  }

  void Dispatch::on_started(const Track &t) {
    if (about_to_finish_uid != t.uid()) {
      about_to_finish_uid = 0;
    }
    // started also fires on resume and on a repeat-one replay: only a different track fulfils the cursor
    if (t.uid() != player_state.playingTrack()) {
      player_state.setFollowedCursor();
    }
    player_state.setPlaying(t.uid());
  }

  void Dispatch::on_stopped() {
    consecutive_skips = 0;
    pending_next.clear();
    about_to_finish_uid = 0;
    player_state.resetPlaying();
    if (stop_after_current) {
      stop_after_current = false;
      emit stopAfterCurrentChanged(false);
    }
  }

  void Dispatch::on_playlistContentChanged() {
    const quint64 uid = player_state.playingTrack();
    const bool was_prepared = pending_next.validFor(uid);
    const bool prepared_survived =
        was_prepared && playlists->playlistByTrackUid(pending_next.peek().uid()) != nullptr;
    if (!prepared_survived) {
      pending_next.clear();
      emit prepareNext(Track()); // clear the engine's prepared segment (removed track must not play at the boundary)
    }
    if (uid == 0) {
      return;
    }
    if (playlists->playlistByTrackUid(uid) == nullptr) {
      if (global_conf.stopWhenTrackRemoved()) {
        emit stop();
        emit unloadPlaylistView();
      }
      return;
    }
    if (was_prepared && !prepared_survived) {
      // the engine is already past aboutToFinish and will not ask again: re-arm the
      // boundary with a fresh pick, or it reaches the end of the track with nothing queued
      on_aboutToFinish();
    }
  }
}
