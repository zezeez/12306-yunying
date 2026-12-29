#ifndef DOUBLELISTWIDGET_H
#define DOUBLELISTWIDGET_H
#include <QObject>
#include <QList>
#include <QPair>
#include <QVariant>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QPointer>
#include <QHBoxLayout>
#include <functional>

// 双列移动列表：左边是"未选中"，右边是"已选中"。
//
// 本控件只负责搬移与排序，不认识任何业务类型。条目的稳定标识以 QVariant
// 存在 KeyRole 里；"两个键是否同一项""键是否有效"由使用方通过 setKeyOps
// 注入。车次身份（core::TrainIdentifyKey）、乘车人身份（core::Passenger）
// 等具体类型统一走下面的 DoubleListKeyAdapter<T> 模板适配层。
//
// 列表内容只有一份：两个 QListWidget 里的条目就是全部状态，没有影子表。
// 展示文本会随时刻变化，键不会；需要按"同一项"搬移或读取时用键，不用文本。
class DoubleListWidget: public QWidget
{
    Q_OBJECT
public:
    // 条目携带稳定标识所用的角色。
    static constexpr int KeyRole = Qt::UserRole;

    // 键语义：控件只把 KeyRole 里的 QVariant 交给这两个函数，不解读其类型。
    // equals(a, b) 为 true 表示同一项；isEmpty(v) 为 true 表示该键不参与搬移。
    struct KeyOps {
        std::function<bool(const QVariant &, const QVariant &)> equals;
        std::function<bool(const QVariant &)> isEmpty;
    };

    explicit DoubleListWidget(QWidget *widget = nullptr);
    ~DoubleListWidget();
    QHBoxLayout *layout() const;
    // M21：左列空态提示可按业务定制（如乘车人去 12306 添加引导）。
    void setLeftEmptyText(const QString &text);

    // 注入键语义。使用带键接口前必须调用；未注入时键一律视为无效，
    // 控件退化为纯文本模式（席别对话框就是这种用法）。
    void setKeyOps(KeyOps ops);

    // 纯文本条目：只按展示串在对侧找同名项搬回，不带身份。
    void addLeftItem(const QString &text, enum Qt::MatchFlag flag);
    void delLeftItem(const QString &text, enum Qt::MatchFlag flag);
    void addLeftItem(QListWidgetItem *item);
    void delLeftItem(QListWidgetItem *item);
    void addRightItem(const QString &text, enum Qt::MatchFlag flag);
    void delRightItem(const QString &text, enum Qt::MatchFlag flag);
    void addRightItem(QListWidgetItem *item);
    void delRightItem(QListWidgetItem *item);
    QList<QListWidgetItem*> findLeftItem(const QString& text, enum Qt::MatchFlag flag);
    QList<QListWidgetItem*> findRightItem(const QString& text, enum Qt::MatchFlag flag);
    bool moveLeftItemToRight(const QString &text, enum Qt::MatchFlag flag);
    bool moveRightItemToLeft(const QString &text, enum Qt::MatchFlag flag);

    // 带键条目（通用）：key 必须是已注册元类型，比较走注入的 KeyOps。
    void addLeftItem(const QString &text, const QVariant &key);
    void addRightItem(const QString &text, const QVariant &key);
    // 按键移动：展示文本相同但键不同的项不会被误当成同一项。
    bool moveLeftItemToRightByKey(const QVariant &key);
    bool moveRightItemToLeftByKey(const QVariant &key);
    void moveCurrentLeftItemToRight();
    void moveCurrentLeftItemToRightAll();
    void moveCurrentRightItemToLeft();
    void moveCurrentRightItemToLeftAll();
    void moveRightItemUp();
    void moveRightItemDown();
    void clearLeftList();
    void clearRightList();
    void clearList();
    // H4：程序性状态重置（注销/会话失效）专用的强制清空，不受抢票编辑锁限制。
    void clearListForced();
    // 按 (展示文本, 键) 序列就地刷新两侧：复用现有 item，只改文本和键，
    // 多退少补。用于模型快照重绘——保留 currentItem 与选中行，连续移动
    // 才不会丢焦点。这是纯输出，不发任何列表信号，摘要由调用方刷新。
    void setContent(const QList<QPair<QString, QVariant> > &left,
                    const QList<QPair<QString, QVariant> > &right);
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
    // 两侧条目携带的有效键（空键/无键条目不计入）。
    QList<QVariant> leftListKeys() const;
    QList<QVariant> rightListKeys() const;
    void setLeftCurrentRow(int row);
    void setRightCurrentRow(int row);

Q_SIGNALS:
    void listCountChanged(int leftCount, int rightCount);
    // 只改右列顺序（上移/下移）时广播：条目数量没变，listCountChanged 不该发，
    // 但顺序本身也是选择的一部分（"按选中车次的顺序提交"），必须写回模型。
    void listOrderChanged();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QListWidgetItem *findItemByKey(QListWidget *list, const QVariant &key) const;
    void updateMoveEnable();
    void refreshEmptyHints();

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
    QPointer<QLabel> leftEmptyLabel;
    QPointer<QLabel> rightEmptyLabel;
    QHBoxLayout *hlayout;
    bool isEdit;
    KeyOps m_keyOps;
};

// 模板适配层：把具体身份类型 T 翻译成通用 QVariant 键。
// 业务类型只出现在调用方，DoubleListWidget 本身保持零业务依赖。
//
// T 需要：已 Q_DECLARE_METATYPE（QVariant::fromValue 可用）、可比较的
// operator==、以及 isEmpty()。空键不会写进 KeyRole，天然不参与搬移。
template <typename T>
struct DoubleListKeyAdapter
{
    using Content = QList<QPair<QString, T> >;

    static QVariant variant(const T &key)
    {
        return key.isEmpty() ? QVariant() : QVariant::fromValue(key);
    }

    static DoubleListWidget::KeyOps keyOps()
    {
        return DoubleListWidget::KeyOps{
            [](const QVariant &a, const QVariant &b) {
                return a.userType() == qMetaTypeId<T>() &&
                       b.userType() == qMetaTypeId<T>() &&
                       a.value<T>() == b.value<T>();
            },
            [](const QVariant &v) {
                return v.userType() != qMetaTypeId<T>() || v.value<T>().isEmpty();
            }};
    }

    static void install(DoubleListWidget *widget)
    {
        widget->setKeyOps(keyOps());
    }

    static void addLeftItem(DoubleListWidget *widget, const QString &text, const T &key)
    {
        widget->addLeftItem(text, variant(key));
    }

    static void addRightItem(DoubleListWidget *widget, const QString &text, const T &key)
    {
        widget->addRightItem(text, variant(key));
    }

    static bool moveLeftItemToRightByKey(DoubleListWidget *widget, const T &key)
    {
        return widget->moveLeftItemToRightByKey(variant(key));
    }

    static bool moveRightItemToLeftByKey(DoubleListWidget *widget, const T &key)
    {
        return widget->moveRightItemToLeftByKey(variant(key));
    }

    static QList<T> keys(const QList<QVariant> &raw)
    {
        QList<T> result;
        for (const QVariant &v : raw) {
            if (v.userType() == qMetaTypeId<T>()) {
                result.append(v.value<T>());
            }
        }
        return result;
    }

    static QList<T> leftListKeys(const DoubleListWidget *widget)
    {
        return keys(widget->leftListKeys());
    }

    static QList<T> rightListKeys(const DoubleListWidget *widget)
    {
        return keys(widget->rightListKeys());
    }

    static void setContent(DoubleListWidget *widget, const Content &left, const Content &right)
    {
        QList<QPair<QString, QVariant> > rawLeft;
        rawLeft.reserve(left.size());
        for (const QPair<QString, T> &entry : left) {
            rawLeft.append(qMakePair(entry.first, variant(entry.second)));
        }
        QList<QPair<QString, QVariant> > rawRight;
        rawRight.reserve(right.size());
        for (const QPair<QString, T> &entry : right) {
            rawRight.append(qMakePair(entry.first, variant(entry.second)));
        }
        widget->setContent(rawLeft, rawRight);
    }
};

#endif // DOUBLELISTWIDGET_H
