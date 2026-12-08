#include "app/views/widgets/doublelistwidget.h"
#include <QVBoxLayout>
#include <QHBoxLayout>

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
        if (item->data(DoubleListWidget::KeyRole).value<core::TrainIdentifyKey>() == key) {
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
        QListWidgetItem *item = leftListWidget->takeItem(leftListWidget->currentRow());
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
        QListWidgetItem *item = rightListWidget->takeItem(rightListWidget->currentRow());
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
        const core::TrainIdentifyKey key = leftListWidget->item(row)->data(KeyRole)
                                               .value<core::TrainIdentifyKey>();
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
        const core::TrainIdentifyKey key = rightListWidget->item(row)->data(KeyRole)
                                               .value<core::TrainIdentifyKey>();
        if (!key.isEmpty()) {
            keys.append(key);
        }
    }
    return keys;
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
