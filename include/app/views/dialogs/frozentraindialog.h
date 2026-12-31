#ifndef FROZENTRAINDIALOG_H
#define FROZENTRAINDIALOG_H

#include <QDialog>
#include <QMap>

#include "core/domain/train_identify_key.h"
#include "net/contracts/ifrozentrainservice.h"

namespace net { class NetworkExecutor; }
class QLabel;
class QPushButton;
class QTableWidget;
class QShowEvent;
class QTimer;

// 冻结车次管理对话框：非模态独立窗口，只渲染网络线程经 IFrozenTrainService 推来的值快照。
// 不持有权威冻结表副本（权威表在 net::QueryProtocolState，由网络线程 1Hz 推进）；
// 手动解冻请求经 NetworkExecutor 投递回网络线程执行。
class FrozenTrainDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FrozenTrainDialog(net::NetworkExecutor *executor, IFrozenTrainService *query,
                               QWidget *parent = nullptr);

public slots:
    void applySnapshot(const QMap<core::TrainIdentifyKey, int> &frozenTrains);
    void refresh();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void updateButtonStates();
    QList<core::TrainIdentifyKey> selectedKeys() const;
    // 网络侧只在车次被移除时广播快照；对话框本地每秒递减剩余秒数展示，
    // 到期行的正式移除仍以网络快照为准。
    void tickLocalCountdown();

    net::NetworkExecutor *m_executor = nullptr;
    IFrozenTrainService *m_query = nullptr;
    QLabel *m_statusLabel = nullptr;
    QTableWidget *m_table = nullptr;
    QPushButton *m_unfreezeSelectedBtn = nullptr;
    QPushButton *m_unfreezeAllBtn = nullptr;
    QTimer *m_countdownTimer = nullptr;
};

#endif // FROZENTRAINDIALOG_H
