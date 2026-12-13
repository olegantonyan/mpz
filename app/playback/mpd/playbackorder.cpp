#include "playbackorder.h"

namespace Playback {
  namespace Mpd {
  PlaybackOrder::PlaybackOrder(Config::Global &global_c, MpdClient::Client &cl, PlaylistsUi::Controller *playlists_ui, Dispatch *disptch, QObject *parent) : QObject{parent}, global_conf(global_c), client(cl), playlists(playlists_ui), dispatch(disptch) {
      connect(&client, &MpdClient::Client::optionsChanged, this, &PlaybackOrder::onOptionsChanged);
    }

    void PlaybackOrder::updateByTrack(const Track &current_track) {
      if (current_track.isMpd()) {
        updateByTrackUid(current_track.uid());
      }
    }

    void PlaybackOrder::updateByTrackUid(quint64 track_uid) {
      auto playlist = playlists->playlistByTrackUid(track_uid);

      // MPD keeps playing the queue even after the stored playlist is removed.
      const auto order = global_conf.playbackOrder();
      const bool rng = (playlist && playlist->random() == Playlist::Playlist::Random) || order == "random";
      const bool norepeat = (playlist && playlist->random() == Playlist::Playlist::SequentialNoLoop) || order == "sequential (no loop)";
      const bool repeat_one = order == "repeat one";

      client.setRepeat(repeat_one || !norepeat);
      client.setSingle(repeat_one);
      client.setRandom(!repeat_one && rng);
      if (playlist) {
        client.resetAllPriorities(); // in case of playback follows cursor
      }
    }

    void PlaybackOrder::onOrderChanged() {
      // mpd does not have separate per playlist setting
      // load these only when track starts
      /*quint64 uid = dispatch->state().playingTrack();
      if (uid > 0) {
        QMetaObject::invokeMethod(
          this,
          "updateByTrackUid",
          Qt::QueuedConnection,
          Q_ARG(quint64, uid)
        );
      }*/
    }

    void PlaybackOrder::onTrackSelected(const Track &track) {
      if (global_conf.playbackOrder() == "repeat one") {
        return;
      }
      if (global_conf.playbackFollowCursor() && track.isMpd() && dispatch->state().selectedTrack() != dispatch->state().playingTrack()) {
        auto songs = client.lsQueueSongs();
        for (const auto &it : std::as_const(songs)) {
          if (it.filepath == track.path()) {
            // qDebug() << "set next" << track.path();
            client.resetAllPriorities();
            client.setPriority(it.id, 255);
            client.setRandom(true);
            break;
          }
        }
      }
    }

    void PlaybackOrder::onOptionsChanged() {
      // auto status = client.status();
    }
  }
}
