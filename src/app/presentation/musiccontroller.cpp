#include "app/presentation/musiccontroller.h"

#include <QAudioOutput>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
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
    // T10：到点只停止，不通过 toggle() 重新起播；出错时同步停掉自动停止定时器。
    connect(m_stopTimer, &QTimer::timeout, this, &MusicController::stopMusic);

    // 解码/源错误：只在确实处于播放态时上报。构造期不预加载音源，避免首次启动
    // 因预设文件缺失/后端初始化失败而在用户未播放时弹出失败提示；未播放时的
    // 迟到错误也不应打断界面。播放态出错则复位标志，避免按钮停在“停止音乐”。
    connect(m_player, &QMediaPlayer::errorOccurred, this,
            [this](QMediaPlayer::Error error, const QString &errorString) {
                Q_UNUSED(error)
                if (!m_playing) {
                    return;
                }
                m_stopTimer->stop();
                m_playing = false;
                emit playingChanged(false);
                emit playbackFailed(errorString.isEmpty() ? tr("提示音乐播放失败")
                                                          : tr("提示音乐播放失败：%1")
                                                                .arg(errorString));
            });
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
        m_playing = play();
        if (m_playing && (*m_config).generalSetting.stopAfterTime) {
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
    m_playing = play();
    if (m_playing && (*m_config).generalSetting.stopAfterTime) {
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

QString MusicController::resolvedMusicPath() const
{
    const auto &setting = (*m_config).generalSetting;
    QString path = setting.customMusic && !setting.customMusicPath.isEmpty()
                       ? setting.customMusicPath
                       : setting.musicPath;
    // 预设是相对路径 music/preset0.mp3：按应用目录解析，而不是工作目录。
    if (!path.isEmpty() && QDir::isRelativePath(path)) {
        path = QDir(QCoreApplication::applicationDirPath()).filePath(path);
    }
    return path;
}

bool MusicController::play()
{
    const QString musicFile = resolvedMusicPath();
    // 文件不存在时直接给出事实，不等 QMediaPlayer 静默失败。
    if (musicFile.isEmpty() || !QFileInfo::exists(musicFile)) {
        emit playbackFailed(tr("找不到提示音乐文件：%1，请在 设置→一般设置 重新选择")
                                .arg(musicFile));
        return false;
    }
    // F27：本地文件路径必须按 fromLocalFile 构造 URL；QUrl(路径) 会把 Windows
    // 盘符当 scheme、中文/空格路径不编码，导致播放失败。
    const QUrl fileUrl = QUrl::fromLocalFile(musicFile);
    if (m_player->source() != fileUrl) {
        m_player->setSource(fileUrl);
    }
    m_player->play();
    return true;
}

void MusicController::stop()
{
    m_player->stop();
    if (m_stopTimer->isActive()) {
        m_stopTimer->stop();
    }
}

} // namespace app
