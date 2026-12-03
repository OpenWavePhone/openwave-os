#include "DropletInput.h"

#include <QCoreApplication>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <optional>

namespace {
constexpr int ReleaseDelayMs = 150;
std::optional<QByteArray> previousModule;
std::optional<QByteArray> previousModules;

std::optional<QByteArray> environment(const char *name)
{
    if (!qEnvironmentVariableIsSet(name))
        return std::nullopt;
    return qgetenv(name);
}

void restore(const char *name, const std::optional<QByteArray> &value)
{
    if (value)
        qputenv(name, *value);
    else
        qunsetenv(name);
}
}

DropletInput *DropletInput::instance()
{
    static DropletInput *input = new DropletInput(QCoreApplication::instance());
    return input;
}

void DropletInput::selectInputMethod()
{
    previousModule = environment("QT_IM_MODULE");
    previousModules = environment("QT_IM_MODULES");
    qputenv("QT_IM_MODULE", "droplet");
    qunsetenv("QT_IM_MODULES");
}

void DropletInput::restoreEnvironment()
{
    restore("QT_IM_MODULE", previousModule);
    restore("QT_IM_MODULES", previousModules);
}

DropletInput::DropletInput(QObject *parent)
    : QObject(parent)
{
    m_release.setSingleShot(true);
    m_release.setInterval(ReleaseDelayMs);
    connect(&m_release, &QTimer::timeout, this, [this] {
        if (m_wanted && accepts())
            return;
        m_wanted = false;
        apply(false);
    });
}

QQuickItem *DropletInput::field() const
{
    return qobject_cast<QQuickItem *>(m_focus.data());
}

void DropletInput::setFocusObject(QObject *object)
{
    if (m_focus == object)
        return;
    m_focus = object;
    m_hadCursor = false;
    m_left = false;
    inspect();
    emit fieldChanged();
    emit cursorChanged();
    evaluate();
}

void DropletInput::update(Qt::InputMethodQueries queries)
{
    if (queries & (Qt::ImEnabled | Qt::ImHints | Qt::ImCursorRectangle)) {
        const bool numeric = m_numeric;
        const QRectF cursor = m_cursor;
        inspect();
        if (numeric != m_numeric)
            emit fieldChanged();
        if (cursor != m_cursor)
            emit cursorChanged();
    }
    if (queries & (Qt::ImEnabled | Qt::ImCursorRectangle))
        evaluate();
}

void DropletInput::request(bool wanted)
{
    m_wanted = wanted;
    if (!wanted) {
        m_release.stop();
        apply(false);
        return;
    }
    inspect();
    emit cursorChanged();
    evaluate();
}

void DropletInput::release()
{
    m_wanted = false;
    if (m_open)
        m_release.start();
}

void DropletInput::commit(const QString &text)
{
    if (!m_focus || text.isEmpty() || !accepts())
        return;
    QInputMethodEvent event;
    event.setCommitString(text);
    QCoreApplication::sendEvent(m_focus, &event);
}

void DropletInput::press(int key)
{
    if (!m_focus || !accepts())
        return;
    QPointer<QObject> target = m_focus;
    QKeyEvent down(QEvent::KeyPress, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &down);
    if (!target)
        return;
    QKeyEvent up(QEvent::KeyRelease, key, Qt::NoModifier);
    QCoreApplication::sendEvent(target, &up);
}

void DropletInput::dismiss()
{
    request(false);
}

void DropletInput::setKeyboardRect(const QRectF &rect)
{
    if (m_keyboard == rect)
        return;
    m_keyboard = rect;
    emit keyboardRectChanged();
}

bool DropletInput::accepts() const
{
    if (!m_focus || m_left)
        return false;
    QInputMethodQueryEvent query(Qt::ImEnabled);
    QCoreApplication::sendEvent(m_focus, &query);
    return query.value(Qt::ImEnabled).toBool();
}

void DropletInput::inspect()
{
    if (!m_focus) {
        m_numeric = false;
        m_cursor = QRectF();
        return;
    }
    QInputMethodQueryEvent query(Qt::ImEnabled | Qt::ImHints | Qt::ImCursorRectangle);
    QCoreApplication::sendEvent(m_focus, &query);
    if (!query.value(Qt::ImEnabled).toBool())
        return;
    const auto hints = Qt::InputMethodHints(query.value(Qt::ImHints).toInt());
    m_numeric = hints & (Qt::ImhDigitsOnly | Qt::ImhFormattedNumbersOnly
                         | Qt::ImhDialableCharactersOnly | Qt::ImhPreferNumbers);
    const QRectF cursor = query.value(Qt::ImCursorRectangle).toRectF();
    m_left = cursor.isNull() && m_hadCursor;
    if (m_left)
        return;
    m_hadCursor = m_hadCursor || !cursor.isNull();
    m_cursor = cursor;
}

void DropletInput::evaluate()
{
    if (accepts()) {
        if (!m_wanted)
            return;
        m_release.stop();
        apply(true);
    } else if (m_open || m_wanted) {
        m_release.start();
    }
}

void DropletInput::apply(bool open)
{
    if (m_open == open)
        return;
    m_open = open;
    emit openChanged();
}

DropletInputContext::DropletInputContext()
{
    auto *input = DropletInput::instance();
    connect(input, &DropletInput::openChanged, this, [this] {
        emitKeyboardRectChanged();
        emitInputPanelVisibleChanged();
    });
    connect(input, &DropletInput::keyboardRectChanged, this, [this] { emitKeyboardRectChanged(); });
}

void DropletInputContext::setFocusObject(QObject *object)
{
    DropletInput::instance()->setFocusObject(object);
}

void DropletInputContext::update(Qt::InputMethodQueries queries)
{
    DropletInput::instance()->update(queries);
}

void DropletInputContext::showInputPanel()
{
    DropletInput::instance()->request(true);
}

void DropletInputContext::hideInputPanel()
{
    DropletInput::instance()->release();
}

bool DropletInputContext::isInputPanelVisible() const
{
    return DropletInput::instance()->isOpen();
}

QRectF DropletInputContext::keyboardRect() const
{
    return DropletInput::instance()->keyboardRect();
}

QPlatformInputContext *DropletInputContextPlugin::create(const QString &key, const QStringList &)
{
    return key.compare(QStringLiteral("droplet"), Qt::CaseInsensitive) == 0 ? new DropletInputContext : nullptr;
}
