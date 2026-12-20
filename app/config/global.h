#ifndef GLOBAL_H
#define GLOBAL_H

#include "storage.h"
#include "singleinstanceguard.h"
#include "sort_ui/sortingpresetsdialog.h"
#include "playlist_ui/columnsconfig.h"
#include "radio/station.h"

#include <QPair>
#include <QList>
#include <QVector>
#include <QMap>

#include <optional>

namespace Config {
  class Global : public SingleInstanceGuard<Global> {
  public:
    explicit Global();

    bool sync();

    bool playbackFollowCursor() const;
    void savePlaybackFollowCursor(bool arg);

    QString playbackOrder() const;
    void savePlaybackOrder(const QString &arg);

    bool trayIconEnabled() const;
    void saveTrayIconEnabled(bool arg);

    bool disableAutoUpdateCheck() const;
    void saveDisableAutoUpdateCheck(bool arg);

    int streamBufferSize() const;
    void saveStreamBufferSize(int arg);

    QVector<Radio::Station> radioStations() const;
    bool saveRadioStations(const QVector<Radio::Station> &arg);

    int gaplessCacheSizeMb() const;
    void saveGaplessCacheSizeMb(int arg);

    int crossfadeSeconds() const;
    void saveCrossfadeSeconds(int arg);

    bool crossfadeSkipAlbum() const;
    void saveCrossfadeSkipAlbum(bool arg);

    bool mixRamp() const;
    void saveMixRamp(bool arg);

    std::optional<int> mixRampDb() const;
    void saveMixRampDb(int arg);

    bool minimizeToTray() const;
    void saveMinimizeToTray(bool arg);

    bool disableDockIconAnimation() const;
    void saveDisableDockIconAnimation(bool arg);

    QList<SortingPreset> sortPresets() const;
    bool saveSortPresets(const QList<SortingPreset> &arg);

    QString language() const;
    void saveLanguage(const QString &arg);

    bool singleInstance() const;
    void saveSingleInstance(bool arg);

    int playbackLogSize() const;
    void savePlaybackLogSize(int arg);

    PlaylistUi::ColumnsConfig columnsConfig() const;
    bool saveColumnsConfig(const PlaylistUi::ColumnsConfig &arg);

    bool inhibitSleepWhilePlaying() const;
    void saveInhibitSleepWhilePlaying(bool arg);

    bool stopWhenTrackRemoved() const;
    void saveStopWhenTrackRemoved(bool arg);

    int playlistRowHeight() const;
    void savePlaylistRowHeight(int arg);

    bool showPlaylistHeaders() const;
    void saveShowPlaylistHeaders(bool arg);

    bool waveformDisabled() const;
    void saveWaveformDisabled(bool arg);

    QStringList mprisBlacklist() const;
    bool saveMprisBlacklist(const QStringList &arg);

    bool mpdStopPlayerOnClose() const;
    void saveMpdStopPlayerOnClose(bool arg);

    QStringList lyricsProviders() const;
    bool saveLyricsProviders(const QStringList &arg);

    QStringList coverProviders() const;
    bool saveCoverProviders(const QStringList &arg);

    QString libraryFilterScope() const;
    void saveLibraryFilterScope(const QString &arg);

    bool libraryDeletePermanently() const;
    void saveLibraryDeletePermanently(bool arg);

    QString replayGainMode() const;
    void saveReplayGainMode(const QString &arg);

    QString replayGainStorage() const;
    void saveReplayGainStorage(const QString &arg);

    double replayGainPreampDb() const;
    void saveReplayGainPreampDb(double arg);

    double replayGainFallbackDb() const;
    void saveReplayGainFallbackDb(double arg);

    bool replayGainAllowClipping() const;
    void saveReplayGainAllowClipping(bool arg);

    int replayGainDynamicsPct() const;
    void saveReplayGainDynamicsPct(int arg);

    QMap<QString, QString> shortcuts() const;
    bool saveShortcuts(const QMap<QString, QString> &arg);

  private:
    QStringList providersUnder(const QString &key) const;
    bool saveProvidersUnder(const QString &key, const QStringList &arg);

    Config::Storage storage;
  };
}

#endif // GLOBAL_H
