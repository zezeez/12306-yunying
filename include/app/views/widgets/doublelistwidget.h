#ifndef DOUBLELISTWIDGET_H
#define DOUBLELISTWIDGET_H
#include <QObject>
#include <QList>
#include <QPair>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QHBoxLayout>

#include "core/domain/train_identify_key.h"
#include "core/domain/passenger.h"

// 双列移动列表：左边是"未选中"，右边是"已选中"。
//
// 列表内容只有一份：两个 QListWidget 里的条目就是全部状态。
// 以前还并行维护了两个 QStringList 影子表，文本型 add/move 只更新目标侧，
// 源侧影子表留着旧文本，界面与影子表就此分叉。
//
// 条目还可以带一个"键"（KeyRole）：展示文本会随时刻变化，键不会，
// 需要按"同一项"移动或读取时用键，不用文本。车次列表的键是结构化身份
// （core::TrainIdentifyKey），存在 QVariant 里，不经过字符串往返。
class DoubleListWidget: public QWidget
{
    Q_OBJECT
public:
    // 条目携带稳定标识所用的角色。
    static constexpr int KeyRole = Qt::UserRole;

    explicit DoubleListWidget(QWidget *widget = nullptr);
    ~DoubleListWidget();
    QHBoxLayout *layout() const;
    void addLeftItem(const QString &text, enum Qt::MatchFlag flag);
    void delLeftItem(const QString &text, enum Qt::MatchFlag flag);
    void addLeftItem(QListWidgetItem *item);
    void delLeftItem(QListWidgetItem *item);
    void addRightItem(const QString &text, enum Qt::MatchFlag flag);
    void delRightItem(const QString &text, enum Qt::MatchFlag flag);
    void addRightItem(QListWidgetItem *item);
    void delRightItem(QListWidgetItem *item);
    // 乘车人条目：展示串只给人看，身份放在 KeyRole 的结构化 Passenger 里。
    // 搬移/去重按 Passenger::operator==（含证件号+票种），同名不同人不互吞。
    void addLeftItem(const QString &text, const core::Passenger &passenger);
    void addRightItem(const QString &text, const core::Passenger &passenger);
    QList<QListWidgetItem*> findLeftItem(const QString& text, enum Qt::MatchFlag flag);
    QList<QListWidgetItem*> findRightItem(const QString& text, enum Qt::MatchFlag flag);
    bool moveLeftItemToRight(const QString &text, enum Qt::MatchFlag flag);
    bool moveRightItemToLeft(const QString &text, enum Qt::MatchFlag flag);
    // 按键移动：展示文本相同但键不同的项不会被误当成同一项。
    bool moveLeftItemToRightByKey(const core::TrainIdentifyKey &key);
    bool moveRightItemToLeftByKey(const core::TrainIdentifyKey &key);
    void moveCurrentLeftItemToRight();
    void moveCurrentLeftItemToRightAll();
    void moveCurrentRightItemToLeft();
    void moveCurrentRightItemToLeftAll();
    void moveRightItemUp();
    void moveRightItemDown();
    void clearLeftList();
    void clearRightList();
    void clearList();
    // 按 (展示文本, 键) 序列就地刷新两侧：复用现有 item，只改文本和键，
    // 多退少补。用于模型快照重绘——保留 currentItem 与选中行，连续移动
    // 才不会丢焦点。这是纯输出，不发任何列表信号，摘要由调用方刷新。
    void setContent(const QList<QPair<QString, core::TrainIdentifyKey>> &left,
                    const QList<QPair<QString, core::TrainIdentifyKey>> &right);
    const QListWidgetItem *currentLeftItem() const;
    const QListWidgetItem *currentRightItem() const;
    QString leftTitle() const;
    void setLeftTitle(const QString &title);
    QString rightTitle() const;
    void setRightTitle(const QString &title);
    size_t leftListCount() const;
    size_t rightListCount() const;
    bool disableEdit() const;
    void setDisableEdit();
    void setEnableEdit();
    int listMinimumWidth() const;
    void setListMinimumWidth(int width);
    int listMaximumWidth() const;
    void setListMaximumWidth(int width);
    int listMinimumHeight() const;
    void setListMinimumHeight(int height);
    int listMaximumHeight() const;
    void setListMaximumHeight(int height);
    // 两侧条目文本：直接来自控件，没有第二份状态。
    QStringList leftListContent() const;
    QStringList rightListContent() const;
    // 两侧条目携带的键（没有键的条目不计入）。
    QList<core::TrainIdentifyKey> leftListKeys() const;
    QList<core::TrainIdentifyKey> rightListKeys() const;
    // 两侧条目携带的乘车人身份（KeyRole 里是 Passenger 的条目才计入）。
    QList<core::Passenger> leftListPassengers() const;
    QList<core::Passenger> rightListPassengers() const;
    void setLeftCurrentRow(int row);
    void setRightCurrentRow(int row);

Q_SIGNALS:
    void listCountChanged(int leftCount, int rightCount);
    // 只改右列顺序（上移/下移）时广播：条目数量没变，listCountChanged 不该发，
    // 但顺序本身也是选择的一部分（"按选中车次的顺序提交"），必须写回模型。
    void listOrderChanged();

private:
    void updateMoveEnable();

    QListWidget *leftListWidget;
    QListWidget *rightListWidget;
    QPushButton *upButton;
    QPushButton *downButton;
    QPushButton *toLeftButton;
    QPushButton *toRightButton;
    QPushButton *toLeftButtonAll;
    QPushButton *toRightButtonAll;
    QLabel *leftTitleLabel;
    QLabel *rightTitleLabel;
    QHBoxLayout *hlayout;
    bool isEdit;
};

#endif // DOUBLELISTWIDGET_H
