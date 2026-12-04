#include "AlbumDb.h"
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSqlError>
#include <QSqlQuery>
#include <QUuid>
#include <QVariant>
#include <QDebug>

namespace {
constexpr int SchemaVersion = 1;
constexpr qint64 MaximumImportBytes = 4 * 1024 * 1024;
}

AlbumDb::~AlbumDb() { close(); }

void AlbumDb::close()
{
    m_usable = false;
    if (m_connection.isEmpty()) return;
    m_db.close();
    m_db = QSqlDatabase();
    QSqlDatabase::removeDatabase(m_connection);
    m_connection.clear();
}

bool AlbumDb::open(const QString &directory)
{
    close();
    const QString file = directory + QStringLiteral("/albums.db");
    m_connection = QStringLiteral("albums-") + QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_db = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connection);
    m_db.setDatabaseName(file);
    if (!m_db.open()) {
        qWarning().noquote() << "Gallery album database:" << m_db.lastError().text();
        close();
        return false;
    }
    QFile::setPermissions(file, QFile::ReadOwner | QFile::WriteOwner);
    if (!run(QStringLiteral("PRAGMA busy_timeout = 2000")) || !run(QStringLiteral("PRAGMA foreign_keys = ON"))
        || !prepareSchema(directory)) {
        close();
        return false;
    }
    m_usable = true;
    return true;
}

bool AlbumDb::run(const QString &statement, const QVariantList &values)
{
    QSqlQuery query(m_db);
    bool ok = query.prepare(statement);
    if (ok) {
        for (const QVariant &value : values) query.addBindValue(value);
        ok = query.exec();
    }
    if (!ok) qWarning().noquote() << "Gallery album database:" << query.lastError().text();
    return ok;
}

template<typename Work> bool AlbumDb::transact(Work work)
{
    if (!m_db.isOpen() || !m_db.transaction()) return false;
    if (work() && m_db.commit()) return true;
    m_db.rollback();
    return false;
}

bool AlbumDb::prepareSchema(const QString &directory)
{
    int version = -1;
    {
        QSqlQuery query(m_db);
        if (query.exec(QStringLiteral("PRAGMA user_version")) && query.next()) version = query.value(0).toInt();
    }
    if (version == SchemaVersion) return true;
    if (version != 0) return false;
    const QString state = directory + QStringLiteral("/library.json");
    const QString backup = state + QStringLiteral(".before-albumdb");
    if (QFile::exists(state) && !QFile::exists(backup) && !QFile::copy(state, backup)) return false;
    return transact([this, &state] {
        return run(QStringLiteral("CREATE TABLE albums(id INTEGER PRIMARY KEY AUTOINCREMENT, "
                                  "name TEXT NOT NULL UNIQUE, created INTEGER NOT NULL)"))
            && run(QStringLiteral("CREATE TABLE album_photos(id INTEGER PRIMARY KEY, "
                                  "album INTEGER NOT NULL REFERENCES albums(id) ON DELETE CASCADE, "
                                  "path TEXT NOT NULL, UNIQUE(album, path))"))
            && run(QStringLiteral("CREATE TABLE favourites(path TEXT PRIMARY KEY NOT NULL) WITHOUT ROWID"))
            && importState(state)
            && run(QStringLiteral("PRAGMA user_version = %1").arg(SchemaVersion));
    });
}

bool AlbumDb::importState(const QString &file)
{
    QFile input(file);
    if (!input.exists()) return true;
    if (!input.open(QIODevice::ReadOnly)) return false;
    if (input.size() > MaximumImportBytes) return true;
    const QJsonObject state = QJsonDocument::fromJson(input.readAll()).object();
    for (const auto &value : state.value(QStringLiteral("favourites")).toArray())
        if (value.isString() && !run(QStringLiteral("INSERT OR IGNORE INTO favourites(path) VALUES(?)"), {value.toString()}))
            return false;
    for (const auto &value : state.value(QStringLiteral("albums")).toArray()) {
        const QJsonObject album = value.toObject();
        const QString name = album.value(QStringLiteral("name")).toString();
        if (name.isEmpty() || albumId(name) >= 0) continue;
        if (!run(QStringLiteral("INSERT INTO albums(name, created) VALUES(?, ?)"), {name, QDateTime::currentSecsSinceEpoch()}))
            return false;
        QStringList paths;
        for (const auto &path : album.value(QStringLiteral("photos")).toArray())
            if (path.isString()) paths << path.toString();
        if (!insertPhotos(albumId(name), paths)) return false;
    }
    return true;
}

qint64 AlbumDb::albumId(const QString &name)
{
    QSqlQuery query(m_db);
    query.prepare(QStringLiteral("SELECT id FROM albums WHERE name = ?"));
    query.addBindValue(name);
    return query.exec() && query.next() ? query.value(0).toLongLong() : -1;
}

bool AlbumDb::insertPhotos(qint64 album, const QStringList &paths)
{
    if (album < 0) return false;
    for (const QString &path : paths)
        if (!run(QStringLiteral("INSERT OR IGNORE INTO album_photos(album, path) VALUES(?, ?)"), {album, path}))
            return false;
    return true;
}

bool AlbumDb::read(QSet<QString> &favourites, QList<Album> &albums)
{
    if (!m_usable) return false;
    QSet<QString> liked;
    QList<Album> result;
    QSqlQuery query(m_db);
    if (!query.exec(QStringLiteral("SELECT path FROM favourites"))) return false;
    while (query.next()) liked.insert(query.value(0).toString());
    if (!query.exec(QStringLiteral("SELECT albums.id, albums.name, album_photos.path FROM albums "
                                   "LEFT JOIN album_photos ON album_photos.album = albums.id "
                                   "ORDER BY albums.id, album_photos.id")))
        return false;
    qint64 previous = -1;
    while (query.next()) {
        const qint64 id = query.value(0).toLongLong();
        if (id != previous) { result.append({query.value(1).toString(), {}}); previous = id; }
        if (!query.value(2).isNull()) result.last().paths << query.value(2).toString();
    }
    favourites = liked;
    albums = result;
    return true;
}

bool AlbumDb::setFavourites(const QStringList &paths, bool favourite)
{
    return m_usable && transact([&] {
        const QString statement = favourite ? QStringLiteral("INSERT OR IGNORE INTO favourites(path) VALUES(?)")
                                            : QStringLiteral("DELETE FROM favourites WHERE path = ?");
        for (const QString &path : paths)
            if (!run(statement, {path})) return false;
        return true;
    });
}

bool AlbumDb::create(const QString &name, const QStringList &paths)
{
    return m_usable && albumId(name) < 0 && transact([&] {
        return run(QStringLiteral("INSERT INTO albums(name, created) VALUES(?, ?)"), {name, QDateTime::currentSecsSinceEpoch()})
            && insertPhotos(albumId(name), paths);
    });
}

bool AlbumDb::add(const QString &name, const QStringList &paths)
{
    if (!m_usable) return false;
    if (albumId(name) < 0) return create(name, paths);
    return transact([&] { return insertPhotos(albumId(name), paths); });
}

bool AlbumDb::removePhotos(const QString &name, const QStringList &paths)
{
    const qint64 album = m_usable ? albumId(name) : -1;
    return album >= 0 && transact([&] {
        for (const QString &path : paths)
            if (!run(QStringLiteral("DELETE FROM album_photos WHERE album = ? AND path = ?"), {album, path}))
                return false;
        return true;
    });
}

bool AlbumDb::rename(const QString &from, const QString &to)
{
    return m_usable && albumId(from) >= 0 && albumId(to) < 0
        && run(QStringLiteral("UPDATE albums SET name = ? WHERE name = ?"), {to, from});
}

bool AlbumDb::remove(const QString &name)
{
    return m_usable && albumId(name) >= 0 && run(QStringLiteral("DELETE FROM albums WHERE name = ?"), {name});
}
