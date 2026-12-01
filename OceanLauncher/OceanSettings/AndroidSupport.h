#pragma once

#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class OpenWavePortals;
typedef struct _GDBusConnection GDBusConnection;

class AndroidSupport : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool installed READ installed NOTIFY changed)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(bool startOnBoot READ startOnBoot NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString operation READ operation NOTIFY changed)
    Q_PROPERTY(QVariantMap info READ info NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    explicit AndroidSupport(OpenWavePortals *portals, QObject *parent = nullptr);
    ~AndroidSupport() override;

    bool available() const { return m_available; }
    bool installed() const { return m_installed; }
    QString state() const { return m_state; }
    bool startOnBoot() const { return m_startOnBoot; }
    bool busy() const { return m_agentBusy || !m_operation.isEmpty(); }
    QString operation() const { return m_operation; }
    QVariantMap info() const { return m_info; }
    QString error() const { return m_error; }

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void start();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void setStartOnBoot(bool enabled);
    Q_INVOKABLE void chooseAndInstall();
    Q_INVOKABLE void uninstall(bool deleteData);
    Q_INVOKABLE QVariantList licenses() const;
    Q_INVOKABLE QVariantList androidLicenses() const;
    Q_INVOKABLE QString licenseText(const QString &file) const;

    void applyState(const QVariantMap &state);

signals:
    void changed();
    void finished(const QString &operation, bool success, const QString &message);

private:
    bool call(const char *method, const char *parameterType, bool value, QString *failure);
    void install(int descriptor, const QString &name);
    void runPackage(const QString &operation, int descriptor, const QString &name, bool deleteData);
    void setError(const QString &message);

    OpenWavePortals *m_portals;
    GDBusConnection *m_bus = nullptr;
    unsigned m_subscription = 0;
    QTimer m_poll;
    bool m_available = false;
    bool m_installed = false;
    bool m_startOnBoot = true;
    bool m_agentBusy = false;
    bool m_awaitingFile = false;
    QString m_state = QStringLiteral("not-installed");
    QString m_operation;
    QVariantMap m_info;
    QString m_error;
};
