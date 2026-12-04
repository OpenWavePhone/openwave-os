#pragma once

#include <QObject>
#include <QThreadPool>

class QImage;
class QQuickWindow;

class Screenshots final : public QObject
{
    Q_OBJECT

public:
    explicit Screenshots(QObject *parent = nullptr);
    ~Screenshots() override;

    Q_INVOKABLE void capture(QQuickWindow *window);
    void save(const QImage &image);

signals:
    void saved(const QString &path);
    void failed();

private:
    QThreadPool m_pool;
};
