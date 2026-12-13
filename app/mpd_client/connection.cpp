#include "connection.h"

#include <QDebug>

#include <algorithm>
#include <functional>
#include <vector>

#define MPD_TIMEOUT 8000
constexpr int MPD_DEFAULT_PORT = 6600;

class TimerStarter {
public:
  explicit TimerStarter(QTimer *tmr) : timer(tmr) {
    timer->stop();
  }
  ~TimerStarter() {
    timer->start();
  }
  TimerStarter(const TimerStarter &) = delete;
  TimerStarter &operator=(const TimerStarter &) = delete;
private:
  QTimer *timer;
};

namespace MpdClient {
  QString formatMpdError(struct mpd_connection *conn) {
    const QString msg = QString::fromUtf8(mpd_connection_get_error_message(conn));
    switch (mpd_connection_get_error(conn)) {
      case MPD_ERROR_TIMEOUT:  return QObject::tr("timeout: %1").arg(msg);
      case MPD_ERROR_RESOLVER: return QObject::tr("host not found: %1").arg(msg);
      case MPD_ERROR_CLOSED:   return QObject::tr("connection closed by server: %1").arg(msg);
      case MPD_ERROR_SERVER:
        switch (mpd_connection_get_server_error(conn)) {
          case MPD_SERVER_ERROR_PASSWORD:   return QObject::tr("authentication failed: %1").arg(msg);
          case MPD_SERVER_ERROR_PERMISSION: return QObject::tr("permission denied: %1").arg(msg);
          default: return msg;
        }
      default: return msg;
    }
  }

  Connection::Connection() : QObject{nullptr} {
  }

  // Reads the error and clears it. libmpdclient keeps a failed command's error on the connection, and every later command on it fails until it is cleared.
  QString Connection::takeError() {
    if (!conn) {
      return "";
    }
    const QString msg = QString::fromUtf8(mpd_connection_get_error_message(conn));
    mpd_connection_clear_error(conn);
    return msg;
  }

  // mpd_response_finish leaves a server-side error set the same way.
  bool Connection::finishResponse() {
    if (!conn) {
      return false;
    }
    if (!mpd_response_finish(conn)) {
      qWarning() << "mpd:" << takeError();
      return false;
    }
    return true;
  }

  void Connection::initConnTimer() {
    if (conn_timer) {
      return;
    }
    conn_timer = new QTimer(this);
    conn_timer->setInterval(MPD_TIMEOUT + 500);
    connect(conn_timer, &QTimer::timeout, this, &Connection::on_timeout);
  }

  QUrl Connection::currentUrl() const {
    return current_connection_url;
  }

  QVector<Entity> Connection::lsDir(const QString &path) {
    QVector<Entity> result;

    if (!conn) {
      return result;
    }

    if (!mpd_send_list_meta(conn, path.toUtf8().constData())) {
      qWarning() << "mpd_send_list_all:" << takeError();
      return result;
    }

    struct mpd_entity* entity;
    while ((entity = mpd_recv_entity(conn)) != nullptr) {
      result.append(Entity(entity));
      mpd_entity_free(entity);
    }
    finishResponse();

    return result;
  }

  MpdClient::Status Connection::status() {
    Status result;

    if (!conn) {
      return result;
    }

    mpd_status *status = mpd_run_status(conn);
    if (!status) {
      qWarning() << "mpd_run_status: " << takeError();
      return result;
    }

    result = Status(status);
    mpd_status_free(status);

    return result;
  }

  QVector<Song> Connection::lsPlaylistSongs(const QString &playlist_name) {
    QVector<Song> result;
    if (!conn) {
      return result;
    }

    if (!mpd_send_list_playlist_meta(conn, playlist_name.toUtf8().constData())) {
      qWarning() << "mpd_send_list_playlist_meta:" << takeError();
      return result;
    }

    struct mpd_song *song;
    while ((song = mpd_recv_song(conn)) != nullptr) {
      result.append(Song(song));
      mpd_song_free(song);
    }

    finishResponse();

    return result;
  }

  QVector<Song> Connection::lsDirsSongs(const QStringList &paths) {
    QVector<Song> result;
    if (!conn) {
      return result;
    }

    for (const auto &path : std::as_const(paths)) {
      if (!mpd_send_list_all_meta(conn, path.toUtf8().constData())) {
        qWarning() << "mpd_send_list_all_meta: " << takeError();
        finishResponse();
        return result;
      }

      struct mpd_song *song;
      while ((song = mpd_recv_song(conn)) != nullptr) {
        result.append(Song(song));
        mpd_song_free(song);
      }

      finishResponse();
    }

    return result;
  }

  bool Connection::appendSongsToPlaylist(const QStringList &paths, const QString &playlist_name) {
    if (!conn) {
      return false;
    }

    if (!mpd_command_list_begin(conn, true)) {
      qWarning() << "mpd_send_list_all_meta: " << takeError();
      return false;
    }

    bool ok = true;
    for (const auto &path : std::as_const(paths)) {
      if (!mpd_send_playlist_add(conn, playlist_name.toUtf8().constData(), path.toUtf8().constData())) {
        qWarning() << "mpd_send_playlist_add: " << takeError();
        ok = false;
      }
    }

    if (!mpd_command_list_end(conn)) {
      qWarning() << "mpd_send_playlist_add: " << takeError();
      ok = false;
    }

    if (!finishResponse()) {
      qWarning() << "mpd_send_playlist_add: " << takeError();
      ok = false;
    }
    return ok;
  }

  bool Connection::removeSongsFromPlaylist(const QVector<int> &indecies, const QString &playlist_name) {
    if (!conn) {
      return false;
    }

    if (!mpd_command_list_begin(conn, true)) {
      qWarning() << "mpd_command_list_begin:" << takeError();
      finishResponse();
      return false;
    }

    // Each delete shifts everything after it down, so remove from the back.
    QVector<int> ordered = indecies;
    std::sort(ordered.begin(), ordered.end(), std::greater<int>());

    for (int i : ordered) {
      if (!mpd_send_playlist_delete(conn, playlist_name.toUtf8().constData(), i)) {
        qWarning() << "mpd_command_list_end:" << takeError();
        finishResponse();
        return false;
      }
    }

    if (!mpd_command_list_end(conn)) {
      qWarning() << "mpd_command_list_end:" << takeError();
      return false;
    }
    if (!finishResponse()) {
      qWarning() << "mpd_response_finish:" << takeError();
      return false;
    }
    return true;
  }

  QVector<MpdClient::Entity> Connection::playlists() {
    QVector<Entity> result;
    if (!conn) {
      return result;
    }

    if (!mpd_send_list_playlists(conn)) {
      qWarning() << "mpd_send_list_playlists:" << takeError();
      return result;
    }

    struct mpd_playlist *pl;
    while ((pl = mpd_recv_playlist(conn)) != nullptr) {
      result.append(Entity(pl));
      mpd_playlist_free(pl);
    }
    finishResponse();

    return result;
  }

  bool Connection::removePlaylist(const QString &playlist_name) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_rm(conn, playlist_name.toUtf8().constData())) {
      qWarning() << "error deleting mpd playlist:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::createPlaylist(const QStringList &song_paths, const QString &playlist_name) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_save(conn, playlist_name.toUtf8().constData())) {
      // mpd 0.24 refuses to save over an existing playlist where 0.23 replaced it. The clear and
      // add below are what actually fill the playlist, so an existing one is not an error here.
      const bool exists = mpd_connection_get_error(conn) == MPD_ERROR_SERVER &&
                          mpd_connection_get_server_error(conn) == MPD_SERVER_ERROR_EXIST;
      if (!exists) {
        qWarning() << "mpd_run_save: " << playlist_name << takeError();
        return false;
      }
      mpd_connection_clear_error(conn);
    }
    if (!mpd_run_playlist_clear(conn, playlist_name.toUtf8().constData())) {
      qWarning() << "mpd_run_playlist_clear: " << playlist_name << takeError();
      return false;
    }
    for (const auto &path : std::as_const(song_paths)) {
      if (!mpd_run_playlist_add(conn, playlist_name.toUtf8().constData(), path.toUtf8().constData())) {
        qWarning() << "mpd_run_playlist_add: " << path << takeError();
        return false;
      }
    }

    /*if (!mpd_run_clear(conn)) {
      qWarning() << "mpd_run_clear: " << takeError();
      return false;
    }

    for (const auto &path : std::as_const(song_paths)) {
      if (!mpd_run_add(conn, path.toUtf8().constData())) {
        qWarning() << "mpd_run_add: " << takeError();
        return false;
      }
    }
    if (!mpd_run_save(conn, playlist_name.toUtf8().constData())) {
      qWarning() << "mpd_run_save: " << takeError();
      return false;
    }*/

    return true;
  }

  bool Connection::play(const QString &playlist_name, int position) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_clear(conn)) {
      qWarning() << "mpd_run_clear:" << takeError();
      return false;
    }
    if (!mpd_run_load(conn, playlist_name.toUtf8().constData())) {
      qWarning() << "mpd_run_load:" << takeError();
      return false;
    }

    if (!mpd_run_idle_mask(conn, MPD_IDLE_QUEUE)) {
      qWarning() << "mpd_run_idle_mask:" << takeError();
      return false;
    }

    if (!mpd_run_play_pos(conn, position)) {
      qWarning() << "mpd_run_play_pos:" << takeError();
      return false;
    }

    return true;
  }

  bool Connection::pause() {
    if (!conn) {
      return false;
    }

    if (!mpd_run_pause(conn, true)) {
      qWarning() << "mpd_run_pause:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::unpause() {
    if (!conn) {
      return false;
    }

    if (!mpd_run_pause(conn, false)) {
      qWarning() << "mpd_run_pause:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::stop() {
    if (!conn) {
      return false;
    }

    if (!mpd_run_stop(conn)) {
      qWarning() << "mpd_run_stop:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::next() {
    if (!conn) {
      return false;
    }

    const auto st = status();
    if (st.state == Status::UnknownState) {
      return false;
    }
    // With single + repeat, MPD can select the current song as its own successor.
    if (st.repeat && st.single == Status::SingleOn && st.consume == Status::ConsumeOff &&
        !st.random && st.songPos >= 0 && st.songPos < st.queueLength) {
      const int next_pos = (st.songPos + 1) % st.queueLength;
      if (!mpd_run_play_pos(conn, next_pos)) {
        qWarning() << "mpd_run_play_pos:" << takeError();
        return false;
      }
      return true;
    }

    if (!mpd_run_next(conn)) {
      qWarning() << "mpd_run_next:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::prev() {
    if (!conn) {
      return false;
    }

    if (!mpd_run_previous(conn)) {
      qWarning() << "mpd_run_previous:" << takeError();
      return false;
    }
    return true;
  }

  Song Connection::currentSong() {
    Song result;
    if (!conn) {
      return result;
    }

    auto *song = mpd_run_current_song(conn);
    if (song) {
      result = Song(song);
      mpd_song_free(song);
    }

    return result;
  }

  bool Connection::setVolume(int volume) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_set_volume(conn, volume)) {
      qWarning() << "mpd_run_set_volume:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::setPosition(int pos) {
    if (!conn) {
      return false;
    }

    struct mpd_status *st = mpd_run_status(conn);
    if (!st) {
      return false;
    }
    int id = mpd_status_get_song_id(st);
    mpd_status_free(st);
    if (!mpd_run_seek_id(conn, id, pos)) {
      qWarning() << "mpd_run_seek_id:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::setRepeat(bool repeat) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_repeat(conn, repeat)) {
      qWarning() << "mpd_run_repeat:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::setSingle(bool single) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_single(conn, single)) {
      qWarning() << "mpd_run_single:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::setRandom(bool rand) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_random(conn, rand)) {
      qWarning() << "mpd_run_random:" << takeError();
      return false;
    }
    return true;
  }

  QVector<Output> Connection::outputs() {
    QVector<Output> result;
    if (!conn) {
      return result;
    }

    if (!mpd_send_outputs(conn)) {
      qWarning() << "mpd_send_outputs:" << takeError();
      return result;
    }

    struct mpd_output *output;
    while ((output = mpd_recv_output(conn)) != nullptr) {
      result.append(Output(output));
      mpd_output_free(output);
    }
    finishResponse();
    return result;
  }

  bool Connection::setPriority(int song_id, int prio) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_prio_id(conn, prio, song_id)) {
      qWarning() << "mpd_run_prio_pos:" << takeError();
      return false;
    }
    return true;
  }

  bool Connection::resetAllPriorities() {
    if (!conn) {
      return false;
    }

    struct mpd_status *status = mpd_run_status(conn);
    if (status != nullptr) {
      unsigned int queue_len = mpd_status_get_queue_length(status);
      mpd_status_free(status);

      if (queue_len > 0) {
        // The range end is exclusive, so queue_len - 1 would skip the last song.
        if (!mpd_run_prio_range(conn, 0, 0, queue_len)) {
          qWarning() << "mpd_run_prio_range:" << takeError();
          return false;
        }
      }
    }
    return true;
  }

  QVector<MpdClient::Song> MpdClient::Connection::lsQueueSongs() {
    QVector<Song> result;
    if (!conn) {
      return result;
    }

    mpd_send_list_queue_meta(conn);

    struct mpd_song *song;
    while ((song = mpd_recv_song(conn)) != nullptr) {
      result << Song(song);
      mpd_song_free(song);
    }
    finishResponse();

    return result;
  }

  bool Connection::updateDb() {
    if (!conn) {
      return false;
    }
    if (!mpd_run_update(conn, nullptr)) {
      qWarning() << "mpd_run_update:" << takeError();
      return false;
    }
    return true;
  }

  static const int MAX_COVER_BYTES = 32 * 1024 * 1024;

  QByteArray Connection::albumArt(const QString &filepath) {
    QByteArray result;
    if (!conn) {
      return result;
    }

    const size_t BUF_SIZE = 1024 * 1024;
    std::vector<char> buffer(BUF_SIZE);
    int offset = 0;

    while (true) {
      int n = mpd_run_albumart(conn, filepath.toUtf8().constData(), offset, buffer.data(), BUF_SIZE);
      if (n < 0) {
        mpd_connection_clear_error(conn);
        result.clear();
        return result;
      }
      if (n == 0) {
        break;
      }

      result.append(buffer.data(), n);
      offset += n;
      if (result.size() > MAX_COVER_BYTES) {
        qWarning() << "albumArt exceeded" << MAX_COVER_BYTES << "bytes, aborting";
        result.clear();
        return result;
      }
    }

    return result;
  }

  QByteArray MpdClient::Connection::readPicture(const QString &filepath) {
    QByteArray result;
    if (!conn) {
      return result;
    }

    const size_t BUF_SIZE = 1024 * 1024;
    std::vector<char> buffer(BUF_SIZE);
    int offset = 0;

    while (true) {
      int n = mpd_run_readpicture(conn, filepath.toUtf8().constData(), offset, buffer.data(), BUF_SIZE);
      if (n < 0) {
        mpd_connection_clear_error(conn);
        result.clear();
        return result;
      }
      if (n == 0) {
        break;
      }

      result.append(buffer.data(), n);
      offset += n;
      if (result.size() > MAX_COVER_BYTES) {
        qWarning() << "readPicture exceeded" << MAX_COVER_BYTES << "bytes, aborting";
        result.clear();
        return result;
      }
    }

    return result;
  }

  bool Connection::renamePlaylist(const QString &old_name, const QString &new_name) {
    if (!conn) {
      return false;
    }

    if (!mpd_run_rename(conn, old_name.toUtf8().constData(), new_name.toUtf8().constData())) {
      qWarning() << "mpd_run_rename:" << takeError();
      return false;
    }

    return true;
  }

  bool Connection::ping() {
    if (!conn) {
      return false;
    }
    struct mpd_status *status = mpd_run_status(conn);
    if (!status) {
      return false;
    }
    mpd_status_free(status);
    return true;
  }

  bool Connection::open(const QUrl &url) {
    if (url.isEmpty()) {
      return false;
    }

    const QUrl previous = current_connection_url;
    const bool was_connected = conn != nullptr;
    if (url != previous) {
      ever_connected = false;
    }

    current_connection_url = url;
    initConnTimer();
    TimerStarter tmr(conn_timer);

    destroy();
    if (was_connected && url != previous) {
      emit disconnected(previous);
    }
    auto new_conn = mpd_connection_new(url.host().toUtf8().constData(), url.port(MPD_DEFAULT_PORT), MPD_TIMEOUT);
    if (!new_conn) {
      qWarning() << "error allocation mpd connection";
      emit error(url);
      return false;
    }
    if (mpd_connection_get_error(new_conn) != MPD_ERROR_SUCCESS) {
      auto err = formatMpdError(new_conn);
      qWarning() << "error connecting to mpd:" << err;
      mpd_connection_free(new_conn);
      emit error(url, err);
      return false;
    }
    if (!url.password().isEmpty()) {
      if (!mpd_run_password(new_conn, url.password().toUtf8().constData())) {
        auto err = formatMpdError(new_conn);
        qWarning() << "password auth error:" << err;
        mpd_connection_free(new_conn);
        emit error(url, err);
        return false;
      }
    }
    if (!establish_idle(url)) {
      mpd_connection_free(new_conn);
      ever_connected = false;
      emit error(url, "cannot establish idle connection");
      return false;
    }
    qDebug() << "connected to mpd at" << url;
    conn = new_conn;
    ever_connected = true;
    emit connected(url);
    return true;
  }

  void Connection::close() {
    destroy();
    auto url = current_connection_url;
    current_connection_url = QUrl();
    if (conn_timer) {
      conn_timer->stop();
    }
    emit disconnected(url);
  }

  QPair<bool, QString> Connection::probe(const QUrl &url) {
    QPair<bool, QString> result(true, "");

    auto probed_conn = mpd_connection_new(url.host().toUtf8().constData(), url.port(MPD_DEFAULT_PORT), MPD_TIMEOUT);
    if (!probed_conn) {
      result.first = false;
      result.second = "out of memory allocating mpd connection";
      return result;
    }
    if (mpd_connection_get_error(probed_conn) != MPD_ERROR_SUCCESS) {
      result.first = false;
      result.second = formatMpdError(probed_conn);
      mpd_connection_free(probed_conn);
      return result;
    }
    if (!url.password().isEmpty()) {
      if (!mpd_run_password(probed_conn, url.password().toUtf8().constData())) {
        result.first = false;
        result.second = formatMpdError(probed_conn);
        mpd_connection_free(probed_conn);
        return result;
      }
    }

    const unsigned int *ver = mpd_connection_get_server_version(probed_conn);
    auto version = QString("protocol version %1.%2.%3").arg(ver[0]).arg(ver[1]).arg(ver[2]);

    if (!mpd_send_stats(probed_conn)) {
      result.first = false;
      result.second = formatMpdError(probed_conn);
      mpd_connection_free(probed_conn);
      return result;
    }

    struct mpd_stats *stats = mpd_recv_stats(probed_conn);
    if (!stats) {
      result.first = false;
      result.second = formatMpdError(probed_conn);
      mpd_connection_free(probed_conn);
      return result;
    }

    unsigned int songs = mpd_stats_get_number_of_songs(stats);
    mpd_stats_free(stats);
    mpd_response_finish(probed_conn);
    mpd_connection_free(probed_conn);

    result.second = QString("%1, %2 songs").arg(version).arg(songs);
    return result;
  }

  bool Connection::establish_idle(const QUrl &url) {
    if (url.isEmpty()) {
      return false;
    }

    idle_conn = mpd_connection_new(url.host().toUtf8().constData(), url.port(MPD_DEFAULT_PORT), MPD_TIMEOUT);
    if (!idle_conn) {
      qWarning() << "error allocation mpd idle connection";
      return false;
    }
    if (mpd_connection_get_error(idle_conn) != MPD_ERROR_SUCCESS) {
      qWarning() << "error establishing idle connection" << formatMpdError(idle_conn);
      mpd_connection_free(idle_conn);
      idle_conn = nullptr;
      return false;
    }
    if (!url.password().isEmpty()) {
      if (!mpd_run_password(idle_conn, url.password().toUtf8().constData())) {
        qWarning() << "password auth error idle:" << formatMpdError(idle_conn);
        mpd_connection_free(idle_conn);
        idle_conn = nullptr;
        return false;
      }
    }
    mpd_send_idle(idle_conn);

    int fd = mpd_connection_get_fd(idle_conn);
    idle_notifier = new QSocketNotifier(fd, QSocketNotifier::Read, this);
    connect(idle_notifier, &QSocketNotifier::activated, this, &Connection::on_idle_readable);
    return true;
  }

  void Connection::on_idle_readable() {
    enum mpd_idle event = mpd_recv_idle(idle_conn, false);
    if (event == 0 || mpd_connection_get_error(idle_conn) != MPD_ERROR_SUCCESS) {
      qWarning() << "idle connection lost:" << formatMpdError(idle_conn);
      idle_notifier->setEnabled(false);
      idle_notifier->deleteLater();
      idle_notifier = nullptr;
      mpd_connection_free(idle_conn);
      idle_conn = nullptr;
      establish_idle(current_connection_url);
      return;
    }
    emit idleEvent(event);
    mpd_send_idle(idle_conn);
  }

  void Connection::on_timeout() {
    // A url that never connected has nothing to reconnect to; retrying it would re-emit error every interval forever.
    if (currentUrl().isEmpty() || !ever_connected) {
      return;
    }
    if (!ping() || !idle_conn) {
      qWarning() << "mpd connection lost with" << currentUrl();
      emit error(currentUrl(), "mpd connection lost");
      emit disconnected(currentUrl());
      open(currentUrl());
    }
  }

  void Connection::destroy() {
    if (conn) {
      mpd_response_finish(conn);
      mpd_connection_free(conn);
      conn = nullptr;
    }
    if (idle_notifier) {
      idle_notifier->setEnabled(false);
      delete idle_notifier;
      idle_notifier = nullptr;
    }
    if (idle_conn) {
      mpd_connection_free(idle_conn);
      idle_conn = nullptr;
    }
  }

  Connection::~Connection() {
    close();
  }

}
