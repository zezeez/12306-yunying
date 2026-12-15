#include "app/presentation/musiccontroller.h"

#include <QAudioOutput>
#include <QMediaPlayer>
#include <QTimer>
#include <QUrl>

#include "core/config/appconfig.h"
#include "core/session/sessiondata.h"

namespace app {

MusicController::MusicController(const ConfigData *config, QObject *parent)
    : QObject(parent)
    , m_config(config)
{
    m_player = new QMediaPlayer(this);
    m_output = new QAudioOutput(this);
    m_player->setAudioOutput(m_output);
    m_output->setVolume(60);
    m_player->setLoops(QMediaPlayer::Infinite);

    m_stopTimer = new QTimer(this);
    m_stopTimer->setSingleShot(true);
    connect(m_stopTimer, &QTimer::timeout, this, &MusicController::toggle);

    m_player->setSource(QUrl::fromLocalFile((*m_config).generalSetting.musicPath));
}

MusicController::~MusicController()
{
    if (m_player) {
        m_player->stop();
    }
}

void MusicController::toggle()
{
    if (m_playing) {
        stop();
        m_playing = false;
    } else {
        if (m_stopTimer->isActive()) {
            m_stopTimer->stop();
        }
        play();
        m_playing = true;
        if ((*m_config).generalSetting.stopAfterTime) {
            m_stopTimer->start(10 * 60 * 1000);
        }
    }
    emit playingChanged(m_playing);
}

void MusicController::playMusic()
{
    if (m_playing) {
        return;
    }
    if (m_stopTimer->isActive()) {
        m_stopTimer->stop();
    }
    play();
    m_playing = true;
    if ((*m_config).generalSetting.stopAfterTime) {
        m_stopTimer->start(10 * 60 * 1000);
    }
    emit playingChanged(m_playing);
}

void MusicController::stopMusic()
{
    if (!m_playing) {
        return;
    }
    stop();
    m_playing = false;
    emit playingChanged(m_playing);
}

void MusicController::play()
{
    QString musicFile = (*m_config).generalSetting.customMusic
                            && !(*m_config).generalSetting.customMusicPath.isEmpty()
                        ? (*m_config).generalSetting.customMusicPath
                        : (*m_config).generalSetting.musicPath;
    // F27：本地文件路径必须按 fromLocalFile 构造 URL；QUrl(路径) 会把 Windows
    // 盘符当 scheme、中文/空格路径不编码，导致播放失败。
    const QUrl fileUrl = QUrl::fromLocalFile(musicFile);
    if (m_player->source() != fileUrl) {
        m_player->setSource(fileUrl);
    }
    m_player->play();
}

void MusicController::stop()
{
    m_player->stop();
    if (m_stopTimer->isActive()) {
        m_stopTimer->stop();
    }
}

} // namespace app
