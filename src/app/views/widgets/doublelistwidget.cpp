#include "app/views/widgets/doublelistwidget.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QVariant>

namespace {

// 按键找条目：没有键的条目永远不匹配（空键不是有效标识）。
// 键是结构化身份，存在 QVariant 里，比较的是字段而不是拼出来的串。
QListWidgetItem *findItemByKey(QListWidget *list, const core::TrainIdentifyKey &key)
{
    if (key.isEmpty()) {
        return nullptr;
    }
    for (int row = 0; row < list->count(); ++row) {
        QListWidgetItem *item = list->item(row);
        const QVariant keyData = item->data(DoubleListWidget::KeyRole);
        if (keyData.userType() == qMetaTypeId<core::TrainIdentifyKey>() &&
            keyData.value<core::TrainIdentifyKey>() == key) {
            return item;
        }
    }
    return nullptr;
}

// 按键找乘车人条目：KeyRole 里必须是 Passenger 才参与比较，避免把车次键
// 误读成乘客。比较走 Passenger::operator==（姓名+证件号+票种），不做字符串往返。
QListWidgetItem *findItemByPassenger(QListWidget *list, const core::Passenger &passenger)
{
    if (passenger.isEmpty()) {
        return nullptr;
    }
    for (int row = 0; row < list->count(); ++row) {
        QListWidgetItem *item = list->item(row);
        const QVariant keyData = item->data(DoubleListWidget::KeyRole);
        if (keyData.userType() == qMetaTypeId<core::Passenger>() &&
            keyData.value<core::Passenger>() == passenger) {
            return item;
        }
    }
    return nullptr;
}

} // namespace

DoubleListWidget::DoubleListWidget(QWidget *widget): QWidget(widget)
{
    QFont font;
    font.setPointSize(10);

    leftTitleLabel = new QLabel;
    leftListWidget = new QListWidget;
    rightTitleLabel = new QLabel;
    rightListWidget = new QListWidget;

    QVBoxLayout *vLayout = new QVBoxLayout;
    leftTitleLabel->setFont(font);
    vLayout->addWidget(leftTitleLabel);
    vLayout->addWidget(leftListWidget);

    QVBoxLayout *vLayout2 = new QVBoxLayout;
    vLayout2->addStretch();
    toRightButton = new QPushButton;
    toRightButton->setIcon(QIcon(QStringLiteral(":/icon/images/arrow_right.png")));
    toRightButton->setToolTip(tr("将选中项加入右侧"));
    toRightButton->setAccessibleName(tr("加入已选"));
    connect(toRightButton, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentLeftItemToRight);
    toRightButton->setEnabled(false);
    vLayout2->addWidget(toRightButton);

    toLeftButton = new QPushButton;
    toLeftButton->setIcon(QIcon(QStringLiteral(":/icon/images/arrow_left.png")));
    toLeftButton->setToolTip(tr("将选中项移回左侧"));
    toLeftButton->setAccessibleName(tr("移出已选"));
    connect(toLeftButton, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentRightItemToLeft);
    toLeftButton->setEnabled(false);
    vLayout2->addWidget(toLeftButton);
    vLayout2->addStretch();
    upButton = new QPushButton;
    upButton->setIcon(QIcon(QStringLiteral(":/icon/images/arrow_up.png")));
    upButton->setToolTip(tr("上移右侧选中项"));
    upButton->setAccessibleName(tr("上移"));
    connect(upButton, &QPushButton::clicked, this, &DoubleListWidget::moveRightItemUp);
    upButton->setEnabled(false);
    vLayout2->addWidget(upButton);
    downButton = new QPushButton;
    downButton->setIcon(QIcon(QStringLiteral(":/icon/images/arrow_down.png")));
    downButton->setToolTip(tr("下移右侧选中项"));
    downButton->setAccessibleName(tr("下移"));
    connect(downButton, &QPushButton::clicked, this, &DoubleListWidget::moveRightItemDown);
    downButton->setEnabled(false);
    vLayout2->addWidget(downButton);
    vLayout2->addStretch();

    toRightButtonAll = new QPushButton;
    toRightButtonAll->setIcon(QIcon(QStringLiteral(":/icon/images/double_arrow_right.png")));
    toRightButtonAll->setToolTip(tr("将左侧全部条目加入右侧"));
    toRightButtonAll->setAccessibleName(tr("全部加入"));
    connect(toRightButtonAll, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentLeftItemToRightAll);
    toRightButtonAll->setEnabled(false);
    vLayout2->addWidget(toRightButtonAll);

    toLeftButtonAll = new QPushButton;
    toLeftButtonAll->setIcon(QIcon(QStringLiteral(":/icon/images/double_arrow_left.png")));
    toLeftButtonAll->setToolTip(tr("将右侧全部条目移回左侧"));
    toLeftButtonAll->setAccessibleName(tr("全部移出"));
    connect(toLeftButtonAll, &QPushButton::clicked, this, &DoubleListWidget::moveCurrentRightItemToLeftAll);
    toLeftButtonAll->setEnabled(false);
    vLayout2->addWidget(toLeftButtonAll);


    QVBoxLayout *vLayout3 = new QVBoxLayout;
    rightTitleLabel->setFont(font);
    vLayout3->addWidget(rightTitleLabel);
    vLayout3->addWidget(rightListWidget);

    hlayout = new QHBoxLayout;
    hlayout->addLayout(vLayout);
    hlayout->addLayout(vLayout2);
    hlayout->addLayout(vLayout3);
    setLayout(hlayout);

    // 双击条目即可移动，不必再去点小箭头按钮。
    connect(leftListWidget, &QListWidget::itemDoubleClicked, this,
            [this]() { moveCurrentLeftItemToRight(); });
    connect(rightListWidget, &QListWidget::itemDoubleClicked, this,
            [this]() { moveCurrentRightItemToLeft(); });

    isEdit = true;
}

DoubleListWidget::~DoubleListWidget()
{

}

QHBoxLayout *DoubleListWidget::layout() const
{
    return hlayout;
}

void DoubleListWidget::addLeftItem(const QString &text, enum Qt::MatchFlag flag)
{
    QListWidgetItem *item;
    QList<QListWidgetItem *> itemList = rightListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        item = new QListWidgetItem;
    } else {
        // 右侧已有同名项：把它搬回左侧，不留第二份。
        item = rightListWidget->takeItem(rightListWidget->row(itemList[0]));
    }
    item->setText(text);
    addLeftItem(item);
}

void DoubleListWidget::addLeftItem(const QString &text, const core::Passenger &passenger)
{
    // 对侧（已选）若已有同一乘车人，按身份搬回左侧，不留第二份。
    QListWidgetItem *item = findItemByPassenger(rightListWidget, passenger);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        rightListWidget->takeItem(rightListWidget->row(item));
    }
    item->setText(text);
    item->setData(KeyRole, QVariant::fromValue(passenger));
    addLeftItem(item);
}

void DoubleListWidget::delLeftItem(const QString &text, enum Qt::MatchFlag flag)
{
    QList<QListWidgetItem *> itemList = leftListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        return;
    }
    delLeftItem(itemList[0]);
}

void DoubleListWidget::addLeftItem(QListWidgetItem *item)
{
    leftListWidget->addItem(item);
    leftListWidget->setCurrentItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::delLeftItem(QListWidgetItem *item)
{
    leftListWidget->takeItem(leftListWidget->row(item));
    delete item;
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::addRightItem(const QString &text,  enum Qt::MatchFlag flag)
{
    QListWidgetItem *item;
    QList<QListWidgetItem *> itemList = leftListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        item = new QListWidgetItem;
    } else {
        item = leftListWidget->takeItem(leftListWidget->row(itemList[0]));
    }
    item->setText(text);
    addRightItem(item);
}

void DoubleListWidget::addRightItem(const QString &text, const core::Passenger &passenger)
{
    // 对侧（未选）若已有同一乘车人，按身份搬到右侧，不留第二份。
    QListWidgetItem *item = findItemByPassenger(leftListWidget, passenger);
    if (item == nullptr) {
        item = new QListWidgetItem;
    } else {
        leftListWidget->takeItem(leftListWidget->row(item));
    }
    item->setText(text);
    item->setData(KeyRole, QVariant::fromValue(passenger));
    addRightItem(item);
}

void DoubleListWidget::delRightItem(const QString &text, enum Qt::MatchFlag flag)
{
    QList<QListWidgetItem *> itemList = rightListWidget->findItems(text, flag);
    if (itemList.isEmpty()) {
        return;
    }
    delRightItem(itemList[0]);
}

void DoubleListWidget::addRightItem(QListWidgetItem *item)
{
    rightListWidget->addItem(item);
    rightListWidget->setCurrentItem(item);
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
}

void DoubleListWidget::delRightItem(QListWidgetItem *item)
{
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

bool DoubleListWidget::moveLeftItemToRightByKey(const core::TrainIdentifyKey &key)
{
    QListWidgetItem *item = findItemByKey(leftListWidget, key);
    if (item == nullptr) {
        return false;
    }
    leftListWidget->takeItem(leftListWidget->row(item));
    if (findItemByKey(rightListWidget, key) != nullptr) {
        // 右侧已经有同一项：丢弃重复项，界面上不留两条一样的车次。
        delete item;
    } else {
        rightListWidget->addItem(item);
        rightListWidget->setCurrentItem(item);
    }
    updateMoveEnable();
    emit listCountChanged(leftListWidget->count(), rightListWidget->count());
    return true;
}

bool DoubleListWidget::moveRightItemToLeftByKey(const core::TrainIdentifyKey &key)
{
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
    QListWidgetItem *leftItem = leftListWidget->currentItem();

    if (leftItem) {
        const int row = leftListWidget->currentRow();
        QListWidgetItem *item = leftListWidget->takeItem(row);
        // 焦点留在左列的下一趟车（到末尾则退回上一行）：连续点箭头即可
        // 依次把车次移过去。随后模型广播触发 setContent，会按键保住这个焦点。
        const int next = (row < leftListWidget->count())
                             ? row : leftListWidget->count() - 1;
        if (next >= 0) {
            leftListWidget->setCurrentRow(next);
        }
        QList<QListWidgetItem *> itemList = rightListWidget->findItems(item->text(), Qt::MatchExactly);
        if (itemList.isEmpty()) {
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
    QListWidgetItem *item;

    if (leftListWidget->count()) {
        leftListWidget->setCurrentRow(leftListWidget->count() - 1);
        while (leftListWidget->count()) {
            item = leftListWidget->takeItem(leftListWidget->currentRow());
            const core::TrainIdentifyKey key = item->data(KeyRole).value<core::TrainIdentifyKey>();
            if (!key.isEmpty() && findItemByKey(rightListWidget, key) != nullptr) {
                // 右侧已经有同一项：丢掉重复项，别让界面上出现两条一样的车次。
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
        QList<QListWidgetItem *> itemList = leftListWidget->findItems(item->text(), Qt::MatchExactly);
        if (itemList.isEmpty()) {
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
    QListWidgetItem *item;

    if (rightListWidget->count()) {
        rightListWidget->setCurrentRow(rightListWidget->count() - 1);
        while (rightListWidget->count()) {
            item = rightListWidget->takeItem(rightListWidget->currentRow());
            const core::TrainIdentifyKey key = item->data(KeyRole).value<core::TrainIdentifyKey>();
            if (!key.isEmpty() && findItemByKey(leftListWidget, key) != nullptr) {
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
    clearLeftList();
    clearRightList();
    emit listCountChanged(0, 0);
}

// 就地刷新一侧：按索引把已有 item 的 text/key 改成目标值，多退少补。
// 不调用 addLeftItem/delLeftItem 那套带广播的接口，避免每项一次信号；
// 也不 setCurrentItem，保住用户当下的选中行（级联移动时要接着用）。
static void refreshList(QListWidget *list,
                        const QList<QPair<QString, core::TrainIdentifyKey> > &content)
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
        // 时才把文本和键一起重写。这里不比较 KeyRole。
        if (item->text() != wanted) {
            item->setText(wanted);
            item->setData(DoubleListWidget::KeyRole,
                          QVariant::fromValue(content.at(row).second));
        }
    }
}

void DoubleListWidget::setContent(
    const QList<QPair<QString, core::TrainIdentifyKey> > &left,
    const QList<QPair<QString, core::TrainIdentifyKey> > &right)
{
    // 两侧行数可能变化（左减右增），先把 currentItem 的键记下来，刷新后
    // 按键把焦点放回同一趟车——它可能已经从左侧挪到了右侧。
    const core::TrainIdentifyKey leftKey = currentLeftItem()
        ? currentLeftItem()->data(KeyRole).value<core::TrainIdentifyKey>()
        : core::TrainIdentifyKey();
    const core::TrainIdentifyKey rightKey = currentRightItem()
        ? currentRightItem()->data(KeyRole).value<core::TrainIdentifyKey>()
        : core::TrainIdentifyKey();

    refreshList(leftListWidget, left);
    refreshList(rightListWidget, right);

    auto focusByKey = [](QListWidget *list, const core::TrainIdentifyKey &key) {
        if (key.isEmpty()) {
            return;
        }
        for (int row = 0; row < list->count(); ++row) {
            if (list->item(row)->data(KeyRole).value<core::TrainIdentifyKey>() == key) {
                list->setCurrentRow(row);
                return;
            }
        }
    };
    focusByKey(leftListWidget, leftKey);
    focusByKey(rightListWidget, rightKey);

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
    toLeftButton->setEnabled(rightListWidget->count() != 0);
    toLeftButtonAll->setEnabled(rightListWidget->count() != 0);
    toRightButton->setEnabled(leftListWidget->count() != 0);
    toRightButtonAll->setEnabled(leftListWidget->count() != 0);
    upButton->setEnabled(true);
    downButton->setEnabled(true);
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

QList<core::TrainIdentifyKey> DoubleListWidget::leftListKeys() const
{
    QList<core::TrainIdentifyKey> keys;
    for (int row = 0; row < leftListWidget->count(); ++row) {
        const QVariant keyData = leftListWidget->item(row)->data(KeyRole);
        if (keyData.userType() != qMetaTypeId<core::TrainIdentifyKey>()) {
            continue;
        }
        const core::TrainIdentifyKey key = keyData.value<core::TrainIdentifyKey>();
        if (!key.isEmpty()) {
            keys.append(key);
        }
    }
    return keys;
}

QList<core::TrainIdentifyKey> DoubleListWidget::rightListKeys() const
{
    QList<core::TrainIdentifyKey> keys;
    for (int row = 0; row < rightListWidget->count(); ++row) {
        const QVariant keyData = rightListWidget->item(row)->data(KeyRole);
        if (keyData.userType() != qMetaTypeId<core::TrainIdentifyKey>()) {
            continue;
        }
        const core::TrainIdentifyKey key = keyData.value<core::TrainIdentifyKey>();
        if (!key.isEmpty()) {
            keys.append(key);
        }
    }
    return keys;
}

QList<core::Passenger> DoubleListWidget::leftListPassengers() const
{
    QList<core::Passenger> passengers;
    for (int row = 0; row < leftListWidget->count(); ++row) {
        const QVariant keyData = leftListWidget->item(row)->data(KeyRole);
        if (keyData.userType() != qMetaTypeId<core::Passenger>()) {
            continue;
        }
        const core::Passenger passenger = keyData.value<core::Passenger>();
        if (!passenger.isEmpty()) {
            passengers.append(passenger);
        }
    }
    return passengers;
}

QList<core::Passenger> DoubleListWidget::rightListPassengers() const
{
    QList<core::Passenger> passengers;
    for (int row = 0; row < rightListWidget->count(); ++row) {
        const QVariant keyData = rightListWidget->item(row)->data(KeyRole);
        if (keyData.userType() != qMetaTypeId<core::Passenger>()) {
            continue;
        }
        const core::Passenger passenger = keyData.value<core::Passenger>();
        if (!passenger.isEmpty()) {
            passengers.append(passenger);
        }
    }
    return passengers;
}

void DoubleListWidget::updateMoveEnable()
{
    if (isEdit) {
        toLeftButton->setEnabled(rightListWidget->count() != 0);
        toLeftButtonAll->setEnabled(rightListWidget->count() != 0);
        toRightButton->setEnabled(leftListWidget->count() != 0);
        toRightButtonAll->setEnabled(leftListWidget->count() != 0);
    }
}

void DoubleListWidget::setLeftCurrentRow(int row)
{
    leftListWidget->setCurrentRow(row);
}

void DoubleListWidget::setRightCurrentRow(int row)
{
    rightListWidget->setCurrentRow(row);
}
