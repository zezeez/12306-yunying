#ifndef FROZENTRAINDIALOG_H
#define FROZENTRAINDIALOG_H

#include <QDialog>
#include <QMap>

#include "core/domain/train_identify_key.h"

namespace net { class NetworkExecutor; }
class IQueryService;
class QLabel;
class QPushButton;
class QTableWidget;
class QShowEvent;

// 冻结车次管理对话框：非模态独立窗口，只渲染网络线程经 IQueryService 推来的值快照。
// 不持有权威冻结表副本（权威表在 net::QueryProtocolState，由网络线程 1Hz 推进）；
// 手动解冻请求经 NetworkExecutor 投递回网络线程执行。
class FrozenTrainDialog : public QDialog
{
    Q_OBJECT
public:
    explicit FrozenTrainDialog(net::NetworkExecutor *executor, IQueryService *query,
                               QWidget *parent = nullptr);

public slots:
    void applySnapshot(const QMap<core::TrainIdentifyKey, int> &frozenTrains);
    void refresh();

protected:
    void showEvent(QShowEvent *event) override;

private:
    void updateButtonStates();
    QList<core::TrainIdentifyKey> selectedKeys() const;

    net::NetworkExecutor *m_executor = nullptr;
    IQueryService *m_query = nullptr;
    QLabel *m_statusLabel = nullptr;
    QTableWidget *m_table = nullptr;
    QPushButton *m_unfreezeSelectedBtn = nullptr;
    QPushButton *m_unfreezeAllBtn = nullptr;
};

#endif // FROZENTRAINDIALOG_H
