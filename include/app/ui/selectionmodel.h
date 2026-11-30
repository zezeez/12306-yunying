#ifndef APP_UI_SELECTIONMODEL_H
#define APP_UI_SELECTIONMODEL_H

#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

// 界面层「用户当前选了什么」的唯一来源。
//
// 以前主窗口要同时问三个对话框（getSelectedPassenger / getSelectedSeatType /
// getSelectedTrainList…），抢票流程还得在界面线程里反复取值再投递到网络线程。
// 现在对话框在列表变化时把结果写进来，主窗口、选车算法与网络快照都只读这里：
// 数据只有一份，读取方不必知道它来自哪个对话框。
class SelectionModel : public QObject
{
    Q_OBJECT
public:
    explicit SelectionModel(QObject *parent = nullptr);

    const QStringList &passengers() const;
    const QList<QString> &seatTypes() const;
    const QList<QString> &trainList() const;
    const QSet<QString> &trainSet() const;

public slots:
    // 只有内容真的变了才发信号，避免列表批量填充时刷出大量重复通知。
    void setPassengers(const QStringList &names);
    void setSeatTypes(const QList<QString> &seatTypes);
    void setTrains(const QList<QString> &trainList, const QSet<QString> &trainSet);

signals:
    void passengersChanged();
    void seatTypesChanged();
    void trainsChanged();

private:
    QStringList m_passengers;
    QList<QString> m_seatTypes;
    QList<QString> m_trainList;
    QSet<QString> m_trainSet;
};

#endif  // APP_UI_SELECTIONMODEL_H
