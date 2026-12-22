#ifndef APP_UI_WIDGET_MUSICCONTROLLER_H
#define APP_UI_WIDGET_MUSICCONTROLLER_H

#include <QObject>
#include <QString>

class ConfigData;
class QAudioOutput;
class QMediaPlayer;
class QTimer;

namespace app {

// 抓票提示音的播放控制。
//
// 播放器、循环方式、自定义音乐与“播放 10 分钟后自动停止”全部收在这里；
// 界面只需要在 playingChanged() 里改按钮文案，不再自己判断配置。
class MusicController : public QObject
{
    Q_OBJECT
public:
    explicit MusicController(const ConfigData *config, QObject *parent = nullptr);
    ~MusicController() override;

    bool isPlaying() const { return m_playing; }

public slots:
    // 播放中则停止，否则开始播放（并视配置启动 10 分钟自动停止）。
    void toggle();
    // 幂等入口：成功通知只表达“该播放了”，不依赖排队时的当前状态。
    void playMusic();
    void stopMusic();

signals:
    void playingChanged(bool playing);
    // 播放失败（文件不存在/解码失败）的事实，reason 不含敏感路径细节由拼接方给。
    void playbackFailed(const QString &reason);

private:
    bool play();  // 成功启动返回 true；文件缺失返回 false（不置 playing 标志）
    void stop();
    QString resolvedMusicPath() const;

    const ConfigData *m_config = nullptr;
    QMediaPlayer *m_player = nullptr;
    QAudioOutput *m_output = nullptr;
    QTimer *m_stopTimer = nullptr;
    bool m_playing = false;
};

} // namespace app

#endif // APP_UI_WIDGET_MUSICCONTROLLER_H
