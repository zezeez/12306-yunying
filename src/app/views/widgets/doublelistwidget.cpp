#include "app/views/widgets/doublelistwidget.h"
#include "app/views/widgets/dpiaware.h"
#include <QAbstractItemModel>
#include <QEvent>
#include <QKeyEvent>
#include <QResizeEvent>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QVariant>

namespace {

QListWidgetItem *firstMatch(QListWidget *list, const QString &text,
                            Qt::MatchFlag flag = Qt::MatchExactly)
{
    const QList<QListWidgetItem *> items = list->findItems(text, flag);
    return items.isEmpty() ? nullptr : items.first();
}

} // namespace

DoubleListWidget::DoubleListWidget(QWidget *widget): QWidget(widget)
{
    // 未注入键语义时：所有键都无效，控件等价于纯文本模式。
    m_keyOps.equals = [](const QVariant &, const QVariant &) { return false; };
    m_keyOps.isEmpty = [](const QVariant &v) { return !v.isValid(); };

    QFont font;
    font.setPointSize(10);

    leftTitleLabel = new QLabel;
    leftListWidget = new QListWidget;
    rightTitleLabel = new QLabel;
    rightListWidget = new QListWidget;
    leftListWidget->setObjectName(QStringLiteral("doubleListLeft"));
    rightListWidget->setObjectName(QStringLiteral("doubleListRight"));

    QVBoxLayout *vLayout = new QVBoxLayout;
    leftTitleLabel->setFont(font);
    vLayout->addWidget(leftTitleLabel);
    vLayout->addWidget(leftListWidget);

    QVBoxLayout *vLayout2 = new QVBoxLayout;
    vLayout2->addStretch();
    // I85：六枚箭头统一注册 @2x 资源，高分屏下按 DPR 取图。
    toRightButton = new QPushButton;
    toRightButton->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/arrow_right.png"), 20));
    toRightButton->setToolTip(tr("将选中项加入右侧"));
    toRightButton->setAccessibleName(tr("加入已选"));
    connect(toRightButton, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentLeftItemToRight);
    toRightButton->setEnabled(false);
    vLayout2->addWidget(toRightButton);

    toLeftButton = new QPushButton;
    toLeftButton->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/arrow_left.png"), 20));
    toLeftButton->setToolTip(tr("将选中项移回左侧"));
    toLeftButton->setAccessibleName(tr("移出已选"));
    connect(toLeftButton, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentRightItemToLeft);
    toLeftButton->setEnabled(false);
    vLayout2->addWidget(toLeftButton);
    vLayout2->addStretch();
    upButton = new QPushButton;
    upButton->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/arrow_up.png"), 20));
    upButton->setToolTip(tr("上移右侧选中项"));
    upButton->setAccessibleName(tr("上移"));
    connect(upButton, &QPushButton::clicked, this, &DoubleListWidget::moveRightItemUp);
    upButton->setEnabled(false);
    vLayout2->addWidget(upButton);
    downButton = new QPushButton;
    downButton->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/arrow_down.png"), 20));
    downButton->setToolTip(tr("下移右侧选中项"));
    downButton->setAccessibleName(tr("下移"));
    connect(downButton, &QPushButton::clicked, this, &DoubleListWidget::moveRightItemDown);
    downButton->setEnabled(false);
    vLayout2->addWidget(downButton);
    vLayout2->addStretch();

    toRightButtonAll = new QPushButton;
    toRightButtonAll->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/double_arrow_right.png"), 20));
    toRightButtonAll->setToolTip(tr("将左侧全部条目加入右侧"));
    toRightButtonAll->setAccessibleName(tr("全部加入"));
    connect(toRightButtonAll, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentLeftItemToRightAll);
    toRightButtonAll->setEnabled(false);
    vLayout2->addWidget(toRightButtonAll);

    toLeftButtonAll = new QPushButton;
    toLeftButtonAll->setIcon(app::dpiAwareIcon(QStringLiteral(":/icon/images/double_arrow_left.png"), 20));
    toLeftButtonAll->setToolTip(tr("将右侧全部条目移回左侧"));
    toLeftButtonAll->setAccessibleName(tr("全部移出"));
    connect(toLeftButtonAll, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentRightItemToLeftAll);
    toLeftButtonAll->setEnabled(false);
    vLayout2->addWidget(toLeftButtonAll);

    // M20：六枚箭头统一套 #iconButton（紧凑方钮、图标 20px、固定 28×28），
    // 不再走全局 min-width:4em 变成约 79×32 的大按钮。
    for (QPushButton *b : {toRightButton, toLeftButton, upButton, downButton,
                           toRightButtonAll, toLeftButtonAll}) {
        b->setObjectName(QStringLiteral("iconButton"));
        b->setIconSize(QSize(20, 20));
        b->setFixedSize(28, 28);
        b->setFocusPolicy(Qt::TabFocus);
    }

    leftListWidget->setToolTip(tr("左侧列表：选中后按 → 或双击加入右侧"));
    rightListWidget->setToolTip(tr("右侧列表：按 ← 移回左侧；Alt+↑/↓ 调整顺序"));

    QVBoxLayout *vLayout3 = new QVBoxLayout;
    rightTitleLabel->setFont(font);
    vLayout3->addWidget(rightTitleLabel);
    vLayout3->addWidget(rightListWidget);

    hlayout = new QHBoxLayout;
    hlayout->addLayout(vLayout);
    hlayout->addLayout(vLayout2);
    hlayout->addLayout(vLayout3);
    setLayout(hlayout);

    // 两列当前行变化都刷新移动按钮启用态，避免"有内容但无选中行"时点击静默失效。
    connect(leftListWidget, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *, QListWidgetItem *) { updateMoveEnable(); });
    connect(rightListWidget, &QListWidget::currentItemChanged, this,
            [this](QListWidgetItem *, QListWidgetItem *) { updateMoveEnable(); });
    // 双击条目即可移动，不必再去点小箭头按钮。
    connect(leftListWidget, &QListWidget::itemDoubleClicked, this,
            [this]() { moveCurrentLeftItemToRight(); });
    connect(rightListWidget, &QListWidget::itemDoubleClicked, this,
            [this]() { moveCurrentRightItemToLeft(); });

    // 上移/下移是否可用取决于右列当前行：用户改选、搬移或重绘后都要重算，
    // 否则按钮会一直停在构造时的禁用态。
    connect(rightListWidget, &QListWidget::currentRowChanged,
            this, &DoubleListWidget::updateMoveEnable);

    // M20：空列表占位文案（直接叠在各自 viewport 上，对鼠标透明不挡点击）与
    // 键盘方向键支持（左列 → 加入、右列 ← 移回、右列 Alt+↑/↓ 排序）。
    leftEmptyLabel = new QLabel(tr("暂无可选项目"), leftListWidget->viewport());
    leftEmptyLabel->setObjectName(QStringLiteral("leftEmptyHint"));
    rightEmptyLabel = new QLabel(tr("尚未选择，从左侧加入"), rightListWidget->viewport());
    for (QLabel *hint : {leftEmptyLabel, rightEmptyLabel}) {
        hint->setObjectName(QStringLiteral("listEmptyHint"));
        hint->setAlignment(Qt::AlignCenter);
        hint->setWordWrap(true);
        hint->setAttribute(Qt::WA_TransparentForMouseEvents, true);
    }
    auto hookList = [this](QListWidget *list) {
        list->installEventFilter(this);
        list->viewport()->installEventFilter(this);
        QAbstractItemModel *model = list->model();
        connect(model, &QAbstractItemModel::rowsInserted, this, [this]() { refreshEmptyHints(); });
        connect(model, &QAbstractItemModel::rowsRemoved, this, [this]() { refreshEmptyHints(); });
        connect(model, &QAbstractItemModel::modelReset, this, [this]() { refreshEmptyHints(); });
    };
    hookList(leftListWidget);
    hookList(rightListWidget);
    refreshEmptyHints();

    isEdit = true;
}

DoubleListWidget::~DoubleListWidget()
{
    // 子控件（模型/占位标签）由基类析构逐个销毁；销毁模型时可能发出 rowsRemoved 等信号，
    // 提前断开模型发到本对象的连接，避免析构中途回调访问正在拆除的子对象。
    // 限定 receiver=this（不做无参 disconnect 通配），不影响 QListWidget 内部视图与 destroyed 信号。
    if (leftListWidget != nullptr && leftListWidget->model() != nullptr) {
        QObject::disconnect(leftListWidget->model(), nullptr, this, nullptr);
    }
    if (rightListWidget != nullptr && rightListWidget->model() != nullptr) {
        QObject::disconnect(rightListWidget->model(), nullptr, this, nullptr);
    }
}

QHBoxLayout *DoubleListWidget::layout() const
{
    return hlayout;
}

void DoubleListWidget::setLeftEmptyText(const QString &text)
{
    if (leftEmptyLabel != nullptr) {
        leftEmptyLabel->setText(text);
    }
}

void DoubleListWidget::setKeyOps(KeyOps ops)
{
    m_keyOps.equals = ops.equals
        ? std::move(ops.equals)
        : decltype(ops.equals){[](const QVariant &, const QVariant &) { return false; }};
    m_keyOps.isEmpty = ops.isEmpty
        ? std::move(ops.isEmpty)
        : decltype(ops.isEmpty){[](const QVariant &v) { return !v.isValid(); }};
}

QListWidgetItem *DoubleListWidget::findItemByKey(QListWidget *list, const QVariant &key) const
{
    // 空键不是有效标识：任何条目都不该被它匹配到。
    if (!key.isValid() || m_keyOps.isEmpty(key)) {
        return nullptr;
    }
    for (int row = 0; row < list->count(); ++row) {
        if (m_keyOps.equals(list->item(row)->data(KeyRole), key)) {
            return list->item(row);
        }
    }
    return nullptr;
}

void DoubleListWidget::addLeftItem(const QString &text, enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *item = firstMatch(rightListWidget, text, flag);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        // 右侧已有同名项：把它搬回左侧，不留第二份。
        rightListWidget->takeItem(rightListWidget->row(item));
    }
    item->setText(text);
    addLeftItem(item);
}

void DoubleListWidget::addLeftItem(const QString &text, const QVariant &key)
{
    if (!isEdit) {
        return;
    }
    // 对侧若已有同一身份，按键搬回左侧，不留第二份。
    // 这里绝不按展示串回退：同名不同证件/票种是两个人，必须各自成条。
    QListWidgetItem *item = findItemByKey(rightListWidget, key);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        rightListWidget->takeItem(rightListWidget->row(item));
    }
    item->setText(text);
    if (key.isValid()) {
        item->setData(KeyRole, key);
    }
    addLeftItem(item);
}

void DoubleListWidget::delLeftItem(const QString &text, enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return;
    }
    QList<QListWidgetItem *> itemList = leftListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        return;
    }
    delLeftItem(itemList[0]);
}

void DoubleListWidget::addLeftItem(QListWidgetItem *item)
{
    if (!isEdit) {
        return;
    }
    leftListWidget->addItem(item);
    leftListWidget->setCurrentItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::delLeftItem(QListWidgetItem *item)
{
    if (!isEdit) {
        return;
    }
    leftListWidget->takeItem(leftListWidget->row(item));
    delete item;
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::addRightItem(const QString &text,  enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *item = firstMatch(leftListWidget, text, flag);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        leftListWidget->takeItem(leftListWidget->row(item));
    }
    item->setText(text);
    addRightItem(item);
}

void DoubleListWidget::addRightItem(const QString &text, const QVariant &key)
{
    if (!isEdit) {
        return;
    }
    // 对侧若已有同一身份，按键搬到右侧，不留第二份。
    // 这里绝不按展示串回退：同名不同证件/票种是两个人，必须各自成条。
    QListWidgetItem *item = findItemByKey(leftListWidget, key);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        leftListWidget->takeItem(leftListWidget->row(item));
    }
    item->setText(text);
    if (key.isValid()) {
        item->setData(KeyRole, key);
    }
    addRightItem(item);
}

void DoubleListWidget::delRightItem(const QString &text, enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return;
    }
    QList<QListWidgetItem *> itemList = rightListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        return;
    }
    delRightItem(itemList[0]);
}

void DoubleListWidget::addRightItem(QListWidgetItem *item)
{
    if (!isEdit) {
        return;
    }
    rightListWidget->addItem(item);
    rightListWidget->setCurrentItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::delRightItem(QListWidgetItem *item)
{
    if (!isEdit) {
        return;
    }
    rightListWidget->takeItem(rightListWidget->row(item));
    delete item;
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

QList<QListWidgetItem*> DoubleListWidget::findLeftItem(const QString& text, enum Qt::MatchFlag flag)
{
    QList<QListWidgetItem *> itemList = leftListWidget->findItems(text, flag);

    return itemList;
}

QList<QListWidgetItem*> DoubleListWidget::findRightItem(const QString& text, enum Qt::MatchFlag flag)
{
    QList<QListWidgetItem *> itemList = rightListWidget->findItems(text, flag);

    return itemList;
}

bool DoubleListWidget::moveLeftItemToRight(const QString &text, enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return false;
    }
    QList<QListWidgetItem *> itemList = leftListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        // 没找到不算错误：调用方还要再用别的匹配串试一次。
        return false;
    }
    QListWidgetItem *item = leftListWidget->takeItem(leftListWidget->row(itemList[0]));
    rightListWidget->addItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    return true;
}

bool DoubleListWidget::moveRightItemToLeft(const QString &text, enum Qt::MatchFlag flag)
{
    if (!isEdit) {
        return false;
    }
    QList<QListWidgetItem *> itemList = rightListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        return false;
    }
    QListWidgetItem *item = rightListWidget->takeItem(rightListWidget->row(itemList[0]));
    leftListWidget->addItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    return true;
}

bool DoubleListWidget::moveLeftItemToRightByKey(const QVariant &key)
{
    if (!isEdit) {
        return false;
    }
    QListWidgetItem *item = findItemByKey(leftListWidget, key);
    if (item == nullptr) {
        return false;
    }
    leftListWidget->takeItem(leftListWidget->row(item));
    if (findItemByKey(rightListWidget, key) != nullptr) {
        // 右侧已经有同一项：丢弃重复项，界面上不留两条一样的记录。
        delete item;
    } else {
        rightListWidget->addItem(item);
        rightListWidget->setCurrentItem(item);
    }
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    return true;
}

bool DoubleListWidget::moveRightItemToLeftByKey(const QVariant &key)
{
    if (!isEdit) {
        return false;
    }
    QListWidgetItem *item = findItemByKey(rightListWidget, key);
    if (item == nullptr) {
        return false;
    }
    rightListWidget->takeItem(rightListWidget->row(item));
    if (findItemByKey(leftListWidget, key) != nullptr) {
        delete item;
    } else {
        leftListWidget->addItem(item);
        leftListWidget->setCurrentItem(item);
    }
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    return true;
}

void DoubleListWidget::moveCurrentLeftItemToRight()
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *leftItem = leftListWidget->currentItem();

    if (leftItem) {
        const int row = leftListWidget->currentRow();
        QListWidgetItem *item = leftListWidget->takeItem(row);
        // 焦点留在左列的下一项（到末尾则退回上一行）：连续点箭头即可
        // 依次把条目移过去。随后模型广播触发 setContent，会按键保住这个焦点。
        const int next = (row < leftListWidget->count())
                             ? row : leftListWidget->count() - 1;
        if (next >= 0) {
            leftListWidget->setCurrentRow(next);
        }
        // 有键就按键判重；纯文本条目仍按展示串判重。同名不同身份不会被吞。
        const QVariant key = item->data(KeyRole);
        const bool hasKey = key.isValid() && !m_keyOps.isEmpty(key);
        QListWidgetItem *dup = hasKey
            ? findItemByKey(rightListWidget, key)
            : firstMatch(rightListWidget, item->text());
        if (dup == nullptr) {
            rightListWidget->addItem(item);
            rightListWidget->setCurrentItem(item);
        } else {
            delete item;
        }
        updateMoveEnable();
        emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    }
}

void DoubleListWidget::moveCurrentLeftItemToRightAll()
{
    if (!isEdit) {
        return;
    }
    if (leftListWidget->count()) {
        leftListWidget->setCurrentRow(leftListWidget->count() - 1);
        while (leftListWidget->count()) {
            QListWidgetItem *item = leftListWidget->takeItem(leftListWidget->currentRow());
            const QVariant key = item->data(KeyRole);
            if (key.isValid() && findItemByKey(rightListWidget, key) != nullptr) {
                delete item;
                continue;
            }
            rightListWidget->addItem(item);
        }
        rightListWidget->setCurrentRow(0);
        updateMoveEnable();
        emit listCountChanged(0, rightListWidget->count());
    }
}

void DoubleListWidget::moveCurrentRightItemToLeft()
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *rightItem = rightListWidget->currentItem();

    if (rightItem) {
        const int row = rightListWidget->currentRow();
        QListWidgetItem *item = rightListWidget->takeItem(row);
        // 与左→右对称：焦点留在右列的下一项，方便连续移回。
        const int next = (row < rightListWidget->count())
                             ? row : rightListWidget->count() - 1;
        if (next >= 0) {
            rightListWidget->setCurrentRow(next);
        }
        const QVariant key = item->data(KeyRole);
        const bool hasKey = key.isValid() && !m_keyOps.isEmpty(key);
        QListWidgetItem *dup = hasKey
            ? findItemByKey(leftListWidget, key)
            : firstMatch(leftListWidget, item->text());
        if (dup == nullptr) {
            leftListWidget->addItem(item);
            leftListWidget->setCurrentItem(item);
        } else {
            delete item;
        }
        updateMoveEnable();
        emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    }
}

void DoubleListWidget::moveCurrentRightItemToLeftAll()
{
    if (!isEdit) {
        return;
    }
    if (rightListWidget->count()) {
        rightListWidget->setCurrentRow(rightListWidget->count() - 1);
        while (rightListWidget->count()) {
            QListWidgetItem *item = rightListWidget->takeItem(rightListWidget->currentRow());
            const QVariant key = item->data(KeyRole);
            if (key.isValid() && findItemByKey(leftListWidget, key) != nullptr) {
                delete item;
                continue;
            }
            leftListWidget->addItem(item);
        }
        leftListWidget->setCurrentRow(0);
        updateMoveEnable();
        emit listCountChanged(leftListWidget->count(), 0);
    }
}

void DoubleListWidget::moveRightItemUp()
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *item = rightListWidget->currentItem();
    if (item) {
        int row = rightListWidget->row(item);
        if (row > 0) {
            rightListWidget->takeItem(row);
            rightListWidget->insertItem(row - 1, item);
            rightListWidget->setCurrentItem(item);
            // 计数没变、只有顺序变了：发专门的信号，别让摘要按"数量变化"刷新。
            emit listOrderChanged();
        }
    }
}

void DoubleListWidget::moveRightItemDown()
{
    if (!isEdit) {
        return;
    }
    QListWidgetItem *item = rightListWidget->currentItem();
    if (item) {
        int row = rightListWidget->row(item);
        if (row < rightListWidget->count() - 1) {
            rightListWidget->takeItem(row);
            rightListWidget->insertItem(row + 1, item);
            rightListWidget->setCurrentItem(item);
            emit listOrderChanged();
        }
    }
}

void DoubleListWidget::clearLeftList()
{
    if (!isEdit) {
        return;
    }
    if (leftListWidget->count()) {
        leftListWidget->setCurrentRow(leftListWidget->count() - 1);
        while (leftListWidget->count()) {
            QListWidgetItem *item = leftListWidget->takeItem(leftListWidget->currentRow());
            delete item;
        }
        updateMoveEnable();
        emit listCountChanged(0, rightListWidget->count());
    }
}

void DoubleListWidget::clearRightList()
{
    if (!isEdit) {
        return;
    }
    if (rightListWidget->count()) {
        rightListWidget->setCurrentRow(rightListWidget->count() - 1);
        while (rightListWidget->count()) {
            QListWidgetItem *item = rightListWidget->takeItem(rightListWidget->currentRow());
            delete item;
        }
        updateMoveEnable();
        emit listCountChanged(leftListWidget->count(), 0);
    }
}

void DoubleListWidget::clearList()
{
    if (!isEdit) {
        return;
    }
    clearLeftList();
    clearRightList();
    emit listCountChanged(0, 0);
}

void DoubleListWidget::clearListForced()
{
    // H4：注销/会话失效是程序性重置，与用户编辑锁无关。抢票锁定期间必须
    // 清空上一账号的名单，否则解锁后一次箭头点击就会把旧名单写回模型。
    if (leftListWidget->count()) {
        leftListWidget->setCurrentRow(leftListWidget->count() - 1);
        while (leftListWidget->count()) {
            delete leftListWidget->takeItem(leftListWidget->currentRow());
        }
    }
    if (rightListWidget->count()) {
        rightListWidget->setCurrentRow(rightListWidget->count() - 1);
        while (rightListWidget->count()) {
            delete rightListWidget->takeItem(rightListWidget->currentRow());
        }
    }
    updateMoveEnable();
    emit listCountChanged(0, 0);
}

// 就地刷新一侧：按索引把已有 item 的 text/key 改成目标值，多退少补。
// 不调用 addLeftItem/delLeftItem 那套带广播的接口，避免每项一次信号；
// 也不 setCurrentItem，保住用户当下的选中行（级联移动时要接着用）。
static void refreshList(QListWidget *list,
                        const QList<QPair<QString, QVariant> > &content)
{
    const int target = content.size();
    while (list->count() > target) {
        delete list->takeItem(list->count() - 1);
    }
    while (list->count() < target) {
        list->addItem(new QListWidgetItem);
    }
    for (int row = 0; row < target; ++row) {
        QListWidgetItem *item = list->item(row);
        const QString &wanted = content.at(row).first;
        // 仅按展示文本判断：文本相同就整行跳过（连键都不重设），文本变化
        // 时才把文本和键一起重写。键的类型由注入的 KeyOps 决定。
        if (item->text() != wanted) {
            item->setText(wanted);
            const QVariant key = content.at(row).second;
            if (key.isValid()) {
                item->setData(DoubleListWidget::KeyRole, key);
            }
        }
    }
}

void DoubleListWidget::setContent(
    const QList<QPair<QString, QVariant> > &left,
    const QList<QPair<QString, QVariant> > &right)
{
    // 两侧行数可能变化（左减右增），先把 currentItem 的键记下来，刷新后
    // 按键把焦点放回同一项——它可能已经从左侧挪到了右侧。
    const QVariant leftKey = currentLeftItem()
        ? currentLeftItem()->data(KeyRole) : QVariant();
    const QVariant rightKey = currentRightItem()
        ? currentRightItem()->data(KeyRole) : QVariant();

    refreshList(leftListWidget, left);
    refreshList(rightListWidget, right);

    auto focusByKey = [this](QListWidget *list, const QVariant &key) {
        if (!key.isValid() || m_keyOps.isEmpty(key)) {
            return;
        }
        for (int row = 0; row < list->count(); ++row) {
            if (m_keyOps.equals(list->item(row)->data(KeyRole), key)) {
                list->setCurrentRow(row);
                return;
            }
        }
    };
    focusByKey(leftListWidget, leftKey);
    focusByKey(rightListWidget, rightKey);

    if (leftListWidget->count() > 0 && leftListWidget->currentRow() < 0) {
        leftListWidget->setCurrentRow(0);
    }
    if (rightListWidget->count() > 0 && rightListWidget->currentRow() < 0) {
        rightListWidget->setCurrentRow(0);
    }
    updateMoveEnable();
    // 纯输出：不在这里发 listCountChanged。调用方（renderFromSnapshot）包了
    // QSignalBlocker 并自己刷新摘要；若这里再发信号，等价于把刚画出来的列表
    // 当成用户操作，重新打开"渲染 → 回写模型"的回路。
}

const QListWidgetItem *DoubleListWidget::currentLeftItem() const
{
    return leftListWidget->currentItem();
}

const QListWidgetItem *DoubleListWidget::currentRightItem() const
{
    return rightListWidget->currentItem();
}

QString DoubleListWidget::leftTitle() const
{
    return leftTitleLabel->text();
}

void DoubleListWidget::setLeftTitle(const QString &text)
{
    leftTitleLabel->setText(text);
}

QString DoubleListWidget::rightTitle() const
{
    return rightTitleLabel->text();
}

void DoubleListWidget::setRightTitle(const QString &text)
{
    rightTitleLabel->setText(text);
}

size_t DoubleListWidget::leftListCount() const
{
    return leftListWidget->count();
}

size_t DoubleListWidget::rightListCount() const
{
    return rightListWidget->count();
}

bool DoubleListWidget::disableEdit() const
{
    return !isEdit;
}

void DoubleListWidget::setDisableEdit()
{
    isEdit = false;
    // L60：禁用的六枚箭头按钮与列表在悬停/键盘聚焦时给出锁定原因（Qt 默认可对禁用控件出提示，
    // 显式打开 WA_AlwaysShowToolTips 更稳妥），解冻后恢复原提示。
    const QString suffix = tr("（抢票进行中已锁定，停止抢票后可修改）");
    for (QWidget *w : {static_cast<QWidget *>(toLeftButton), static_cast<QWidget *>(toLeftButtonAll),
                       static_cast<QWidget *>(toRightButton), static_cast<QWidget *>(toRightButtonAll),
                       static_cast<QWidget *>(upButton), static_cast<QWidget *>(downButton),
                       static_cast<QWidget *>(leftListWidget), static_cast<QWidget *>(rightListWidget)}) {
        if (w == nullptr) {
            continue;
        }
        w->setAttribute(Qt::WA_AlwaysShowToolTips, true);
        if (!w->toolTip().contains(suffix)) {
            w->setToolTip(w->toolTip() + suffix);
        }
    }
    toLeftButton->setEnabled(false);
    toLeftButtonAll->setEnabled(false);
    toRightButton->setEnabled(false);
    toRightButtonAll->setEnabled(false);
    upButton->setEnabled(false);
    downButton->setEnabled(false);
}

void DoubleListWidget::setEnableEdit()
{
    isEdit = true;
    const QString suffix = tr("（抢票进行中已锁定，停止抢票后可修改）");
    for (QWidget *w : {static_cast<QWidget *>(toLeftButton), static_cast<QWidget *>(toLeftButtonAll),
                       static_cast<QWidget *>(toRightButton), static_cast<QWidget *>(toRightButtonAll),
                       static_cast<QWidget *>(upButton), static_cast<QWidget *>(downButton),
                       static_cast<QWidget *>(leftListWidget), static_cast<QWidget *>(rightListWidget)}) {
        if (w != nullptr && w->toolTip().endsWith(suffix)) {
            w->setToolTip(w->toolTip().left(w->toolTip().size() - suffix.size()));
        }
    }
    updateMoveEnable();
}

int DoubleListWidget::listMinimumWidth() const
{
    return leftListWidget->minimumWidth();
}

void DoubleListWidget::setListMinimumWidth(int width)
{
    leftListWidget->setMinimumWidth(width);
    rightListWidget->setMinimumWidth(width);
}

int DoubleListWidget::listMaximumWidth() const
{
    return leftListWidget->maximumWidth();
}

void DoubleListWidget::setListMaximumWidth(int width)
{
    leftListWidget->setMaximumWidth(width);
    rightListWidget->setMaximumWidth(width);
}

int DoubleListWidget::listMinimumHeight() const
{
    return leftListWidget->minimumHeight();
}

void DoubleListWidget::setListMinimumHeight(int height)
{
    leftListWidget->setMinimumHeight(height);
    rightListWidget->setMinimumHeight(height);
}

int DoubleListWidget::listMaximumHeight() const
{
    return leftListWidget->maximumHeight();
}

void DoubleListWidget::setListMaximumHeight(int height)
{
    leftListWidget->setMaximumHeight(height);
    rightListWidget->setMaximumHeight(height);
}

QStringList DoubleListWidget::leftListContent() const
{
    QStringList content;
    for (int row = 0; row < leftListWidget->count(); ++row) {
        content.append(leftListWidget->item(row)->text());
    }
    return content;
}

QStringList DoubleListWidget::rightListContent() const
{
    QStringList content;
    for (int row = 0; row < rightListWidget->count(); ++row) {
        content.append(rightListWidget->item(row)->text());
    }
    return content;
}

QList<QVariant> DoubleListWidget::leftListKeys() const
{
    QList<QVariant> keys;
    for (int row = 0; row < leftListWidget->count(); ++row) {
        const QVariant key = leftListWidget->item(row)->data(KeyRole);
        if (!key.isValid() || m_keyOps.isEmpty(key)) {
            continue;
        }
        keys.append(key);
    }
    return keys;
}

QList<QVariant> DoubleListWidget::rightListKeys() const
{
    QList<QVariant> keys;
    for (int row = 0; row < rightListWidget->count(); ++row) {
        const QVariant key = rightListWidget->item(row)->data(KeyRole);
        if (!key.isValid() || m_keyOps.isEmpty(key)) {
            continue;
        }
        keys.append(key);
    }
    return keys;
}

void DoubleListWidget::updateMoveEnable()
{
    if (!isEdit) {
        return;
    }
    // 单箭头按钮必须有选中行才可用；全量箭头按列表是否非空启用。
    toLeftButton->setEnabled(rightListWidget->currentItem() != nullptr);
    toLeftButtonAll->setEnabled(rightListWidget->count() != 0);
    toRightButton->setEnabled(leftListWidget->currentItem() != nullptr);
    toRightButtonAll->setEnabled(leftListWidget->count() != 0);
    // 上移/下移只在右列确有选中行、且该行还有相邻行时可用。
    const int row = rightListWidget->currentRow();
    upButton->setEnabled(row > 0);
    downButton->setEnabled(row >= 0 && row < rightListWidget->count() - 1);
}

void DoubleListWidget::refreshEmptyHints()
{
    struct HintEntry { QPointer<QLabel> hint; QPointer<QListWidget> list; };
    for (const HintEntry &entry : {HintEntry{leftEmptyLabel, leftListWidget},
                                   HintEntry{rightEmptyLabel, rightListWidget}}) {
        if (entry.hint.isNull() || entry.list.isNull()) {
            continue;
        }
        QWidget *vp = entry.list->viewport();
        entry.hint->setGeometry(vp->rect().adjusted(8, 4, -8, -4));
        entry.hint->setVisible(entry.list->count() == 0);
        if (entry.hint->isVisible()) {
            entry.hint->raise();
        }
    }
}

bool DoubleListWidget::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::Resize) {
        for (QListWidget *list : {leftListWidget, rightListWidget}) {
            if (watched == list->viewport()) {
                refreshEmptyHints();
                break;
            }
        }
    } else if (event->type() == QEvent::KeyPress && isEdit) {
        auto *key = static_cast<QKeyEvent *>(event);
        const int k = key->key();
        const Qt::KeyboardModifiers mods = key->modifiers();
        const bool fromLeft = (watched == leftListWidget || watched == leftListWidget->viewport());
        const bool fromRight = (watched == rightListWidget || watched == rightListWidget->viewport());
        if (fromLeft && k == Qt::Key_Right && mods == Qt::NoModifier) {
            moveCurrentLeftItemToRight();
            return true;
        }
        if (fromRight) {
            if (k == Qt::Key_Left && mods == Qt::NoModifier) {
                moveCurrentRightItemToLeft();
                return true;
            }
            if (mods.testFlag(Qt::AltModifier) && (k == Qt::Key_Up || k == Qt::Key_Down)) {
                if (k == Qt::Key_Up) {
                    moveRightItemUp();
                } else {
                    moveRightItemDown();
                }
                return true;
            }
        }
    }
    return QWidget::eventFilter(watched, event);
}

void DoubleListWidget::setLeftCurrentRow(int row)
{
    leftListWidget->setCurrentRow(row);
}

void DoubleListWidget::setRightCurrentRow(int row)
{
    rightListWidget->setCurrentRow(row);
}
