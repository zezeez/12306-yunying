#include "app/views/widgets/completeredit.h"

#include "app/presentation/station_completion_index.h"

#include <QAbstractItemModel>
#include <QAbstractItemView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QStringList>
#include <utility>

// L51：占位行置 NoItemFlags（灰显、不可选中），鼠标与键盘都不会把它当成站名提交。
class StationCompletionModel : public QStringListModel
{
public:
    explicit StationCompletionModel(QObject *parent = nullptr) : QStringListModel(parent) {}
    void setPlaceholder(bool placeholder) { m_placeholder = placeholder; }
    Qt::ItemFlags flags(const QModelIndex &index) const override
    {
        if (m_placeholder && index.row() == 0) {
            return Qt::NoItemFlags;
        }
        return QStringListModel::flags(index);
    }

private:
    bool m_placeholder = false;
};

namespace {
// L51：弹层最小宽度 260px，长站名不再被 100–110px 的输入框宽度截断。
constexpr int kPopupMinWidth = 260;

// 取弹层当前高亮行（无高亮回退第 0 行）的展示文本，供 Enter/Tab 提交。
QString popupCompletionText(InputCompleter *c)
{
    if (c == nullptr || c->popup() == nullptr) {
        return QString();
    }
    QAbstractItemModel *cm = c->completionModel();
    if (cm == nullptr || cm->rowCount() <= 0) {
        return QString();
    }
    int row = c->popup()->currentIndex().isValid() ? c->popup()->currentIndex().row()
                                                   : c->currentRow();
    if (row < 0 || row >= cm->rowCount()) {
        row = 0;
    }
    const QModelIndex idx = cm->index(row, c->completionColumn());
    if (!cm->flags(idx).testFlag(Qt::ItemIsEnabled) || c->isPlaceholderVisible()) {
        return QString();
    }
    return cm->data(idx, Qt::DisplayRole).toString();
}
} // namespace

InputCompleter::InputCompleter(std::shared_ptr<const StationCompletionIndex> index, QObject *parent)
    : QCompleter(parent),
      m_index(std::move(index)),
      m_model(new StationCompletionModel(this))
{
    // 候选已经由 StationCompletionIndex 过滤，不能再让 QCompleter 按输入前缀二次过滤。
    setModel(m_model);
    setCompletionMode(QCompleter::UnfilteredPopupCompletion);
}

QString InputCompleter::placeholderText() const
{
    return tr("无匹配车站，请更换关键字");
}

InputCompleter::~InputCompleter() = default;

void InputCompleter::update(const QByteArray &word)
{
    if (word == m_word)
    {
        return;
    }
    m_word = word;
    QStringList items = m_index ? m_index->complete(word) : QStringList{};
    // L51：输入非空但零匹配时也弹出不可选中占位项，而不是静默收起弹层。
    m_placeholder = !word.isEmpty() && items.isEmpty();
    m_model->setPlaceholder(m_placeholder);
    if (m_placeholder) {
        items.append(placeholderText());
    }
    m_model->setStringList(items);
    // 没有关联输入控件时没有可弹出的位置（单测/无界面场景）。
    if (widget())
    {
        if (popup() != nullptr) {
            popup()->setMinimumWidth(kPopupMinWidth);
        }
        if (word.isEmpty() && items.isEmpty()) {
            popup()->hide();
            return;
        }
        complete();
        // M18：UnfilteredPopupCompletion 在 complete() 里用 setCurrentIndex(idx, false)
        // 只设 currentIndex、不做选中（NoUpdate），用户看不到真正选中态。这里显式选中第 0 行。
        if (popup() != nullptr && popup()->isVisible() && m_model->rowCount() > 0
            && !m_placeholder) {
            const QModelIndex first = completionModel()->index(0, 0);
            setCurrentRow(0);
            if (first.isValid()) {
                popup()->setCurrentIndex(first);
            }
        }
    }
}

CompleteEdit::CompleteEdit(QWidget *parent)
    : QLineEdit(parent)
{
    connect(this, &QLineEdit::textEdited, this, &CompleteEdit::onTextEdited);
}

CompleteEdit::~CompleteEdit() = default;

void CompleteEdit::setCompleter(InputCompleter *completer)
{
    if (c == completer)
    {
        return;
    }

    if (c) {
        QObject::disconnect(c, nullptr, this, nullptr);
        delete c;
    }

    c = completer;
    if (!c)
    {
        return;
    }

    c->setWidget(this);
    if (c->popup() != nullptr) {
        c->popup()->setMinimumWidth(kPopupMinWidth);
        // 弹层是独立顶层窗口，不会从输入框继承应用字体（实测回落 9pt，小于应用 10pt）。
        c->popup()->setFont(QGuiApplication::font());
    }
    connect(c, qOverload<const QString &>(&InputCompleter::activated),
            this, &CompleteEdit::insertCompletion);
}

void InputCompleter::noteActivated(const QString &completion)
{
    if (!m_index)
    {
        return;
    }
    const QByteArray name = m_index->nameOf(completion);
    if (!name.isEmpty())
    {
        emit stationActivated(name);
    }
}

void CompleteEdit::onTextEdited(const QString &text)
{
    if (c)
    {
        c->update(text.toUtf8());
    }
}

void CompleteEdit::insertCompletion(const QString &completion)
{
    // L51：占位提示绝不写回输入框，也不触发查询/编辑完成。
    if (completion.isEmpty() || (c != nullptr && completion == c->placeholderText())) {
        return;
    }
    if (c)
    {
        c->noteActivated(completion);
    }
    const int space = static_cast<int>(completion.indexOf(' '));
    setText(space < 0 ? completion : completion.left(space));
    selectAll();
    // M18：选中补全候选等同于一次有效提交，通知外部（QueryPanel 据此解析三字码）。
    emit editingFinished();
}

void CompleteEdit::keyPressEvent(QKeyEvent *event)
{
    if (c != nullptr && c->popup() != nullptr && c->popup()->isVisible()) {
        // 注意：CompleteEdit 未调用 QLineEdit::setCompleter，QLineEdit 内部不知道补全弹层；
        // 对弹层可见时的 Enter/Esc/Tab 直接在这里收口，不能 event->ignore() 空转。
        switch (event->key()) {
        case Qt::Key_Enter:
        case Qt::Key_Return: {
            // 占位行（无匹配）可见时吞掉回车：不能把未匹配文本当成有效提交发查询。
            if (c->isPlaceholderVisible()) {
                c->popup()->hide();
                event->accept();
                return;
            }
            const QString completion = popupCompletionText(c);
            c->popup()->hide();
            if (!completion.isEmpty()) {
                insertCompletion(completion); // 内部已发 editingFinished
                emit returnPressed();
            }
            event->accept();
            return;
        }
        case Qt::Key_Escape:
            c->popup()->hide();
            event->accept(); // 只关弹层、保留已输入文本，且不冒泡触发外层对话框关闭
            return;
        case Qt::Key_Down:
        case Qt::Key_Up: {
            // 占位提示不可选中：上下键直接吞掉，不把高亮移到占位行上。
            if (c->isPlaceholderVisible()) {
                event->accept();
                return;
            }
            QAbstractItemModel *cm = c->completionModel();
            const int count = cm != nullptr ? cm->rowCount() : 0;
            if (count > 0) {
                int row = c->popup()->currentIndex().isValid()
                    ? c->popup()->currentIndex().row() : -1;
                if (row < 0) {
                    row = (event->key() == Qt::Key_Down) ? count - 1 : 0;
                }
                const int next = (event->key() == Qt::Key_Down)
                    ? (row + 1) % count : (row - 1 + count) % count;
                c->setCurrentRow(next);
                c->popup()->setCurrentIndex(cm->index(next, 0));
            }
            event->accept();
            return;
        }
        default:
            break;
        }
    }
    QLineEdit::keyPressEvent(event);
}

bool CompleteEdit::event(QEvent *e)
{
    if (e != nullptr && e->type() == QEvent::KeyPress
        && c != nullptr && c->popup() != nullptr && c->popup()->isVisible()) {
        auto *ke = static_cast<QKeyEvent *>(e);
        if (ke->key() == Qt::Key_Tab || ke->key() == Qt::Key_Backtab) {
            // QWidget::event 会在调 keyPressEvent 之前直接 focusNextPrevChild；
            // 在这里先提交高亮补全并收起弹层，随后把事件交回基类做正常焦点转移（popup 已隐藏）。
            const QString completion = popupCompletionText(c);
            c->popup()->hide();
            if (!completion.isEmpty()) {
                insertCompletion(completion);
            }
            return QLineEdit::event(e);
        }
    }
    return QLineEdit::event(e);
}

void CompleteEdit::inputMethodEvent(QInputMethodEvent *event)
{
    const QString preedit = event->preeditString();
    QLineEdit::inputMethodEvent(event);

    if (!c)
    {
        return;
    }
    // 预编辑阶段 text() 还是旧内容，要用 preeditString 才能实时跟随输入法候选。
    c->update(preedit.isEmpty() ? text().toUtf8() : preedit.toUtf8());
}
