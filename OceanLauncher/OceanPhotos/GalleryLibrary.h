#pragma once
#include "AlbumDb.h"
#include <QDateTime>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QUrl>
#include <QVariantList>
#include <QTemporaryDir>

struct GalleryExif
{
    QDateTime taken;
    QString camera;
    QString exposure;
};

class GalleryLibrary : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantList photos READ photos NOTIFY changed)
    Q_PROPERTY(QVariantList albums READ albums NOTIFY changed)
    Q_PROPERTY(QStringList supportedFormats READ supportedFormats CONSTANT)
    Q_PROPERTY(QStringList supportedMimeTypes READ supportedMimeTypes CONSTANT)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(bool libraryAvailable READ libraryAvailable NOTIFY changed)
    Q_PROPERTY(bool scanning READ scanning NOTIFY changed)
public:
    explicit GalleryLibrary(QObject *parent = nullptr);
    explicit GalleryLibrary(const QString &storagePath, QObject *parent = nullptr);
    QVariantList photos() const { return m_photos; }
    QVariantList albums() const;
    QStringList supportedFormats() const;
    QStringList supportedMimeTypes() const;
    QString error() const { return m_error; }
    bool libraryAvailable() const { return !m_root.isEmpty(); }
    bool scanning() const { return m_scanning; }
    void setLibraryRoot(const QString &home);
    void scanNow();
    Q_INVOKABLE void refresh();
    Q_INVOKABLE bool loadFolder(const QUrl &folder);
    Q_INVOKABLE int openImage(const QUrl &image);
    Q_INVOKABLE int importImage(const QUrl &image, const QString &name);
    Q_INVOKABLE void toggleFavorite(const QString &path);
    Q_INVOKABLE void setFavorites(const QStringList &paths, bool favorite);
    Q_INVOKABLE bool createAlbum(const QString &name, const QStringList &paths);
    Q_INVOKABLE bool addToAlbum(const QString &name, const QStringList &paths);
    Q_INVOKABLE bool removeFromAlbum(const QString &name, const QStringList &paths);
    Q_INVOKABLE bool renameAlbum(const QString &from, const QString &to);
    Q_INVOKABLE bool deleteAlbum(const QString &name);
    Q_INVOKABLE QStringList userAlbums() const;
    Q_INVOKABLE void removePaths(const QStringList &paths);
    Q_INVOKABLE int indexOfPath(const QString &path) const;
    bool loadSampleLibrary(const QString &path);
    static GalleryExif readExif(const QString &path);
signals:
    void changed();
private:
    struct Folder { QString path; QString album; };
    static QList<Folder> libraryFolders(const QString &root);
    static QVariantList scanFolders(const QList<Folder> &folders, const QStringList &imports);
    static QVariantMap describe(const QString &path, const QString &album, const QString &date);
    QStringList importedFiles() const;
    void applyScan(QVariantList photos);
    void decorate(QVariantMap &photo) const;
    void redecorate();
    void loadState();
    bool reloadState();
    void exportState() const;
    bool stored(bool saved);
    QStringList knownPaths(const QStringList &paths) const;
    int appendImage(const QString &path, const QString &album = {}, const QString &date = {});
    QVariantList m_photos;
    QString m_error;
    QTemporaryDir m_imports;
    QString m_storage;
    QString m_root;
    AlbumDb m_db;
    QSet<QString> m_favorites;
    QHash<QString, QStringList> m_albums;
    QStringList m_albumOrder;
    bool m_scanning = false;
    bool m_rescan = false;
};
