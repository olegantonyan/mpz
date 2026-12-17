#include "mediaplayer.h"
#include "playlist/mpdloader.h"

namespace Playback {
  namespace Mpd {
  MediaPlayer::MediaPlayer(quint32 stream_buffer_size, QByteArray outdevid, MpdClient::Client &cl, QObject *parent) : Playback::MediaPlayer{stream_buffer_size, outdevid, parent}, client(cl) {
      connect(&client, &MpdClient::Client::playerStateChanged, this, &MediaPlayer::on_playerStateChanged);
      progress_timer.setInterval(500);
      connect(&progress_timer, &QTimer::timeout, this, &MediaPlayer::updateProgressNow);
      connect(&client, &MpdClient::Client::disconnected, &progress_timer, &QTimer::stop);
      connect(&client, &MpdClient::Client::connected, this, [=] {
        auto status = client.status();
        auto st = stateByStatus(status);
        last_status = status;
        seeking_to_start = false;
        if (st != StoppedState) {
          if (st == PlayingState) {
            progress_timer.start();
            elapsed_clock.start();
          }
          last_song = client.currentSong();
          if (!last_song.filepath.isEmpty()) {
            emit trackChanged(last_song.filepath);
          }
          emit stateChanged(st);
          updateProgressNow();
        }
      });
    }

    MediaPlayer::State MediaPlayer::state() {
      return stateByStatus(client.status());
    }

    int MediaPlayer::volume() {
      int volume = qMax(client.status().volume, 0);
      return volume;
    }

    qint64 MediaPlayer::position() {
      return client.status().elapsedMs;
    }

    void MediaPlayer::pause() {
      if (state() == PausedState) {
        client.unpause();
      } else {
        client.pause();
      }
    }

    void MediaPlayer::play() {
      if (!track_changed && state() == PausedState) {
        client.unpause();
        return;
      }
      if (current_track.playlist_name().isEmpty()) {
        return;
      }

      auto playlist_tracks = Playlist::MpdLoader(client).playlistTracks(current_track.playlist_name());
      int pos = -1;
      for (int i = 0; i < playlist_tracks.size(); i++) {
        if (playlist_tracks.at(i).uid() == current_track.uid()) {
          pos = i;
          break;
        }
      }

      if (pos < 0) {
        qWarning() << QString("File not found in playlist: %1").arg(current_track.path());
        return;
      }
      client.play(current_track.playlist_name(), pos);
      track_changed = false;
    }

    void MediaPlayer::stop() {
      client.stop();
    }

    void MediaPlayer::setPosition(qint64 position) {
      const int seconds = position / 1000;
      seeking_to_start = seconds == 0;
      client.setPosition(seconds);
    }

    void MediaPlayer::setVolume(int volume) {
      client.setVolume(volume);
    }

    void MediaPlayer::setTrack(const Track &track) {
      current_track = track;
      track_changed = true;
    }

    void MediaPlayer::clearTrack() {
      current_track = Track();
    }

    void MediaPlayer::next() {
      client.next();
    }

    void MediaPlayer::prev() {
      client.prev();
    }

    MediaPlayer::State MediaPlayer::stateByStatus(const MpdClient::Status &status) {
      State new_state = StoppedState;
      switch (status.state) {
      case MpdClient::Status::State::Play:
        new_state = PlayingState;
        break;
      case MpdClient::Status::State::Pause:
        new_state = PausedState;
        break;
      default:
        new_state = StoppedState;
        break;
      }
      return new_state;
    }

    void MediaPlayer::on_playerStateChanged() {
      auto status = client.status();
      auto st = stateByStatus(status);
      const auto previous = last_status;
      last_status = status;
      const bool sought_to_start = seeking_to_start;
      seeking_to_start = false;
      if (st == PlayingState) {
        const bool same_song = previous.state == status.state && previous.songId == status.songId;
        // MPD's last player event may have been at the start of the previous pass.
        const qint64 previous_ms = previous.elapsedMs + (elapsed_clock.isValid() ? elapsed_clock.elapsed() : 0);
        const bool near_end = previous_ms >= qint64(status.totalTime) * 1000 - 1000;
        const bool restarted = status.repeat && status.single == MpdClient::Status::SingleOn &&
                               !sought_to_start && near_end && status.elapsedMs < 1000 &&
                               previous_ms > status.elapsedMs;
        elapsed_clock.start();
        if (current_track.isStream()) {
          emit streamMetaChanged(StreamMetaData(client.currentSong().title));
        }
        if (!same_song || restarted) {
          auto this_song = client.currentSong();
          if (this_song.id != last_song.id && this_song.filepath != last_song.filepath) {
            emit trackChanged(this_song.filepath);
          }
          last_song = this_song;
          progress_timer.start();
          emit stateChanged(st);
          emit audioFormatUpdated(status.audioFormat.sampleRate, status.audioFormat.channels, status.audioFormat.bits);
        }
        updateProgressNow();
      } else  {
        progress_timer.stop();
        emit stateChanged(st);
      }
    }

    void MediaPlayer::updateProgressNow() {
      const qint64 extra = progress_timer.isActive() ? elapsed_clock.elapsed() : 0;
      const qint64 pos = last_status.elapsedMs + extra;
      emit positionChanged(pos);
      emit durationChanged(last_status.totalTime * 1000);
    }
  }
}
