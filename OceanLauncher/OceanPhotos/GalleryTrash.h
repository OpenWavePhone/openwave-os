#pragma once
#include <QObject>
#include <QStringList>
#include <QThreadPool>
#include <QVariantList>

class GalleryTrash : public QObject
{
    Q_OBJECT
public:
    explicit GalleryTrash(QObject *parent = nullptr);
    ~GalleryTrash() override;
    Q_INVOKABLE void trash(const QStringList &paths);
    Q_INVOKABLE void restore(const QString &token);
signals:
    void trashed(const QString &token, const QStringList &moved);
    void restored(int count);
    void failed(const QString &message);
private:
    QThreadPool m_pool;
    bool m_busy = false;
};
