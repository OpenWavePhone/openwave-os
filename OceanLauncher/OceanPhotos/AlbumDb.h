#pragma once
#include <QList>
#include <QSet>
#include <QSqlDatabase>
#include <QString>
#include <QStringList>

class AlbumDb
{
public:
    struct Album { QString name; QStringList paths; };
    AlbumDb() = default;
    ~AlbumDb();
    AlbumDb(const AlbumDb &) = delete;
    AlbumDb &operator=(const AlbumDb &) = delete;
    bool open(const QString &directory);
    bool read(QSet<QString> &favourites, QList<Album> &albums);
    bool setFavourites(const QStringList &paths, bool favourite);
    bool create(const QString &name, const QStringList &paths);
    bool add(const QString &name, const QStringList &paths);
    bool removePhotos(const QString &name, const QStringList &paths);
    bool rename(const QString &from, const QString &to);
    bool remove(const QString &name);

private:
    template<typename Work> bool transact(Work work);
    bool run(const QString &statement, const QVariantList &values = {});
    qint64 albumId(const QString &name);
    bool insertPhotos(qint64 album, const QStringList &paths);
    bool prepareSchema(const QString &directory);
    bool importState(const QString &file);
    void close();
    QSqlDatabase m_db;
    QString m_connection;
    bool m_usable = false;
};
