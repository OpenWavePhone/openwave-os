#pragma once

#include <QObject>
#include <QPointer>
#include <QQuickItem>
#include <QRectF>
#include <QTimer>
#include <qpa/qplatforminputcontext.h>
#include <qpa/qplatforminputcontextplugin_p.h>

class DropletInput final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool open READ isOpen NOTIFY openChanged)
    Q_PROPERTY(bool numeric READ isNumeric NOTIFY fieldChanged)
    Q_PROPERTY(QQuickItem *field READ field NOTIFY fieldChanged)
    Q_PROPERTY(QRectF cursor READ cursor NOTIFY cursorChanged)

public:
    static DropletInput *instance();
    static void selectInputMethod();
    static void restoreEnvironment();

    bool isOpen() const { return m_open; }
    bool isNumeric() const { return m_numeric; }
    QQuickItem *field() const;
    QRectF cursor() const { return m_cursor; }
    QRectF keyboardRect() const { return m_open ? m_keyboard : QRectF(); }

    void setFocusObject(QObject *object);
    void update(Qt::InputMethodQueries queries);
    void request(bool wanted);
    void release();

    Q_INVOKABLE void commit(const QString &text);
    Q_INVOKABLE void press(int key);
    Q_INVOKABLE void dismiss();
    Q_INVOKABLE void setKeyboardRect(const QRectF &rect);

signals:
    void openChanged();
    void fieldChanged();
    void cursorChanged();
    void keyboardRectChanged();

private:
    explicit DropletInput(QObject *parent = nullptr);
    bool accepts() const;
    void evaluate();
    void apply(bool open);
    void inspect();

    QPointer<QObject> m_focus;
    QTimer m_release;
    QRectF m_cursor;
    QRectF m_keyboard;
    bool m_wanted = false;
    bool m_open = false;
    bool m_numeric = false;
    bool m_hadCursor = false;
    bool m_left = false;
};

class DropletInputContext final : public QPlatformInputContext
{
    Q_OBJECT

public:
    DropletInputContext();
    bool isValid() const override { return true; }
    void setFocusObject(QObject *object) override;
    void update(Qt::InputMethodQueries queries) override;
    void showInputPanel() override;
    void hideInputPanel() override;
    bool isInputPanelVisible() const override;
    QRectF keyboardRect() const override;
};

class DropletInputContextPlugin final : public QPlatformInputContextPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QPlatformInputContextFactoryInterface_iid FILE "droplet.json")

public:
    QPlatformInputContext *create(const QString &key, const QStringList &parameters) override;
};
