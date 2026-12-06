#include "app/views/widgets/completeredit.h"

#include "app/presentation/station_completion_index.h"

#include <QAbstractItemView>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QStringList>
#include <utility>

InputCompleter::InputCompleter(std::shared_ptr<const StationCompletionIndex> index, QObject *parent)
    : QCompleter(parent),
      m_index(std::move(index)),
      m_model(this)
{
    // 候选已经由 StationCompletionIndex 过滤，不能再让 QCompleter 按输入前缀二次过滤。
    setModel(&m_model);
    setCompletionMode(QCompleter::UnfilteredPopupCompletion);
}

InputCompleter::~InputCompleter() = default;

void InputCompleter::update(const QByteArray &word)
{
    if (word == m_word)
    {
        return;
    }
    m_word = word;
    m_model.setStringList(m_index ? m_index->complete(word) : QStringList{});
    // 没有关联输入控件时没有可弹出的位置（单测/无界面场景）。
    if (widget())
    {
        complete();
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
    if (c)
    {
        c->noteActivated(completion);
    }
    const int space = static_cast<int>(completion.indexOf(' '));
    setText(space < 0 ? completion : completion.left(space));
    selectAll();
}

void CompleteEdit::keyPressEvent(QKeyEvent *event)
{
    if (c && c->popup()->isVisible()) {
        switch (event->key()) {
        case Qt::Key_Enter:
        case Qt::Key_Return:
        case Qt::Key_Escape:
        case Qt::Key_Tab:
        case Qt::Key_Backtab:
            event->ignore();
            return;
        default:
            break;
        }
    }
    QLineEdit::keyPressEvent(event);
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
