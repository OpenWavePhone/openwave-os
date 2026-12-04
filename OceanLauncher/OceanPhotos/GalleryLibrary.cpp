#include "GalleryLibrary.h"
#include <QDateTime>
#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QImageIOHandler>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QMetaObject>
#include <QSaveFile>
#include <QRegularExpression>
#include <QThreadPool>
#include <algorithm>
#include <memory>

namespace {
constexpr int MaximumPhotos = 20000;
constexpr int MaximumDepth = 6;
constexpr int MaximumAlbumName = 64;

bool validAlbumName(const QString &name)
{
    return !name.isEmpty() && name.size() <= MaximumAlbumName;
}

bool newestFirst(const QVariant &a, const QVariant &b)
{
    return a.toMap().value("date").toLongLong() > b.toMap().value("date").toLongLong();
}

struct Tiff
{
    QByteArray data;
    bool little = true;
    bool has(qsizetype offset, qsizetype size) const { return offset >= 0 && size >= 0 && offset <= data.size() - size; }
    quint16 u16(qsizetype offset) const {
        if (!has(offset, 2)) return 0;
        const auto *p = reinterpret_cast<const uchar *>(data.constData()) + offset;
        return little ? quint16(p[0] | p[1] << 8) : quint16(p[0] << 8 | p[1]);
    }
    quint32 u32(qsizetype offset) const {
        if (!has(offset, 4)) return 0;
        return little ? quint32(u16(offset)) | quint32(u16(offset + 2)) << 16 : quint32(u16(offset)) << 16 | quint32(u16(offset + 2));
    }
    qsizetype entry(qsizetype directory, quint16 tag) const {
        const int count = u16(directory);
        for (int i = 0; i < count && i < 512; ++i) {
            const qsizetype at = directory + 2 + i * 12;
            if (!has(at, 12)) return -1;
            if (u16(at) == tag) return at;
        }
        return -1;
    }
    QString text(qsizetype at) const {
        if (at < 0) return {};
        const quint32 count = u32(at + 4);
        const qsizetype offset = count <= 4 ? at + 8 : qsizetype(u32(at + 8));
        if (count == 0 || count > 256 || !has(offset, count)) return {};
        return QString::fromLatin1(data.mid(offset, count)).remove(QChar(0)).trimmed();
    }
    double rational(qsizetype at) const {
        if (at < 0) return 0;
        const qsizetype offset = qsizetype(u32(at + 8));
        const quint32 numerator = u32(offset), denominator = u32(offset + 4);
        return denominator ? double(numerator) / denominator : 0;
    }
};
}

GalleryExif GalleryLibrary::readExif(const QString &path)
{
    GalleryExif result;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return result;
    const QByteArray head = file.read(256 * 1024);
    if (head.size() < 4 || uchar(head[0]) != 0xff || uchar(head[1]) != 0xd8) return result;
    qsizetype offset = 2;
    Tiff tiff;
    while (offset + 4 <= head.size() && uchar(head[offset]) == 0xff) {
        const uchar marker = uchar(head[offset + 1]);
        const int length = uchar(head[offset + 2]) << 8 | uchar(head[offset + 3]);
        if (marker == 0xda || length < 2) break;
        if (marker == 0xe1 && head.mid(offset + 4, 6) == QByteArray("Exif\0\0", 6)) {
            tiff.data = head.mid(offset + 10, length - 8);
            break;
        }
        offset += 2 + length;
    }
    if (tiff.data.size() < 8) return result;
    tiff.little = tiff.data.startsWith("II");
    const qsizetype first = tiff.u32(4);
    const QString make = tiff.text(tiff.entry(first, 0x010f)), model = tiff.text(tiff.entry(first, 0x0110));
    result.camera = model.startsWith(make, Qt::CaseInsensitive) ? model : QStringList{make, model}.join(' ').trimmed();
    const qsizetype pointer = tiff.entry(first, 0x8769);
    if (pointer < 0) return result;
    const qsizetype exif = tiff.u32(pointer + 8);
    result.taken = QDateTime::fromString(tiff.text(tiff.entry(exif, 0x9003)), QStringLiteral("yyyy:MM:dd HH:mm:ss"));
    QStringList exposure;
    const double aperture = tiff.rational(tiff.entry(exif, 0x829d));
    const double time = tiff.rational(tiff.entry(exif, 0x829a));
    const qsizetype iso = tiff.entry(exif, 0x8827);
    const double focal = tiff.rational(tiff.entry(exif, 0x920a));
    if (focal > 0) exposure << QStringLiteral("%1 mm").arg(focal, 0, 'g', 3);
    if (aperture > 0) exposure << QStringLiteral("f/%1").arg(aperture, 0, 'g', 2);
    if (time > 0) exposure << (time < 1 ? QStringLiteral("1/%1 s").arg(qRound(1 / time)) : QStringLiteral("%1 s").arg(time, 0, 'g', 2));
    if (iso >= 0 && tiff.u16(iso + 8)) exposure << QStringLiteral("ISO %1").arg(tiff.u16(iso + 8));
    result.exposure = exposure.join(QStringLiteral(" · "));
    return result;
}

QVariantMap GalleryLibrary::describe(const QString &path, const QString &album, const QString &date)
{
    const QFileInfo file(path);
    if (!file.isFile() || !file.isReadable()) return {};
    QImageReader reader(file.absoluteFilePath());
    reader.setAutoTransform(true);
    if (!reader.canRead()) return {};
    QSize size = reader.size();
    if (reader.transformation() & QImageIOHandler::TransformationRotate90) size.transpose();
    const GalleryExif exif = readExif(file.absoluteFilePath());
    QDateTime taken = !date.isEmpty() ? QDateTime::fromString(date, Qt::ISODate) : exif.taken.isValid() ? exif.taken : file.lastModified();
    if (!taken.isValid()) taken = file.lastModified();
    taken = taken.toLocalTime();
    const QDate day = taken.date();
    const QLocale locale;
    const QDate today = QDate::currentDate();
    const QString label = day == today ? tr("Today")
        : day == today.addDays(-1) ? tr("Yesterday") : locale.toString(day, QLocale::LongFormat);
    const QString canonical = file.canonicalFilePath();
    return QVariantMap{
        {"url", QUrl::fromLocalFile(canonical)}, {"path", canonical}, {"title", file.fileName()},
        {"album", album.isEmpty() ? file.dir().dirName() : album},
        {"date", taken.toMSecsSinceEpoch()}, {"dateLabel", label},
        {"monthLabel", day.year() == today.year() ? locale.standaloneMonthName(day.month())
                                                  : locale.standaloneMonthName(day.month()) + ' ' + QString::number(day.year())},
        {"yearLabel", QString::number(day.year())},
        {"timestamp", locale.toString(taken, QLocale::LongFormat)},
        {"format", QString::fromLatin1(reader.format()).toUpper()},
        {"dimensions", size.isValid() ? tr("%1 × %2").arg(size.width()).arg(size.height()) : tr("Unknown dimensions")},
        {"aspect", size.isValid() && size.height() > 0 ? double(size.width()) / size.height() : 1.0},
        {"size", locale.formattedDataSize(file.size())}, {"animated", reader.supportsAnimation()},
        {"camera", exif.camera}, {"exposure", exif.exposure}
    };
}

QList<GalleryLibrary::Folder> GalleryLibrary::libraryFolders(const QString &root)
{
    return {{root + "/Pictures", tr("Pictures")}, {root + "/Downloads", tr("Downloads")}, {root + "/Documents", tr("Documents")},
            {root + "/AndroidData/DCIM", tr("Camera")}, {root + "/AndroidData/Pictures", tr("Android pictures")},
            {root + "/AndroidData/Download", tr("Android downloads")}};
}

QVariantList GalleryLibrary::scanFolders(const QList<Folder> &folders, const QStringList &imports)
{
    QStringList filters;
    for (const auto &format : QImageReader::supportedImageFormats()) {
        const QString suffix = QString::fromLatin1(format);
        filters << "*." + suffix.toLower() << "*." + suffix.toUpper();
    }
    QVariantList photos;
    for (const Folder &folder : folders) {
        const QFileInfo base(folder.path);
        if (!base.isDir() || base.isSymLink()) continue;
        QList<QPair<QString, int>> pending{{folder.path, 0}};
        while (!pending.isEmpty() && photos.size() < MaximumPhotos) {
            const auto current = pending.takeFirst();
            const QDir directory(current.first);
            const QString album = current.second == 0 ? folder.album : directory.dirName();
            for (const QFileInfo &file : directory.entryInfoList(filters, QDir::Files | QDir::Readable | QDir::NoSymLinks)) {
                const QVariantMap photo = describe(file.absoluteFilePath(), album, {});
                if (!photo.isEmpty()) photos.append(photo);
                if (photos.size() >= MaximumPhotos) break;
            }
            if (current.second >= MaximumDepth) continue;
            for (const QFileInfo &child : directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks))
                if (!child.fileName().startsWith('.') && child.fileName() != QLatin1String("Android"))
                    pending.append({child.absoluteFilePath(), current.second + 1});
        }
    }
    for (const QString &path : imports) {
        QVariantMap photo = describe(path, tr("Selected photos"), {});
        if (photo.isEmpty()) continue;
        photo.insert("imported", true);
        photos.append(photo);
    }
    std::stable_sort(photos.begin(), photos.end(), newestFirst);
    return photos;
}

GalleryLibrary::GalleryLibrary(QObject *parent) : GalleryLibrary(QString(), parent) {}

GalleryLibrary::GalleryLibrary(const QString &storagePath, QObject *parent) : QObject(parent)
{
    m_storage = storagePath.isEmpty() ? m_imports.path() : QDir(storagePath).absolutePath();
    if (m_storage.isEmpty() || !QDir().mkpath(m_storage + "/Images")) {
        m_storage.clear(); m_error = tr("Could not open the saved photo library."); return;
    }
    QFile::setPermissions(m_storage, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QFile::setPermissions(m_storage + "/Images", QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    loadState();
    for (const QString &path : importedFiles()) appendImage(path, tr("Selected photos"));
}

QStringList GalleryLibrary::importedFiles() const
{
    QFileInfoList images;
    const QRegularExpression digest("^[a-f0-9]{64}$");
    const QDir directory(m_storage + "/Images");
    for (const auto &folder : directory.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot | QDir::NoSymLinks)) {
        if (!digest.match(folder.fileName()).hasMatch()) continue;
        images.append(QDir(folder.absoluteFilePath()).entryInfoList(QDir::Files | QDir::Readable | QDir::NoSymLinks));
    }
    std::stable_sort(images.begin(), images.end(), [](const QFileInfo &a, const QFileInfo &b) {
        return a.lastModified() > b.lastModified();
    });
    QStringList paths;
    for (const auto &image : images) paths << image.absoluteFilePath();
    return paths;
}

void GalleryLibrary::setLibraryRoot(const QString &home)
{
    const QFileInfo info(home);
    m_root = info.isDir() && (QFileInfo(home + "/Pictures").isDir() || QFileInfo(home + "/Downloads").isDir())
        ? info.canonicalFilePath() : QString();
    emit changed();
}

void GalleryLibrary::scanNow()
{
    if (!m_root.isEmpty()) applyScan(scanFolders(libraryFolders(m_root), importedFiles()));
}

void GalleryLibrary::refresh()
{
    if (m_root.isEmpty()) return;
    if (m_scanning) { m_rescan = true; return; }
    m_scanning = true;
    emit changed();
    const QList<Folder> folders = libraryFolders(m_root);
    const QStringList imports = importedFiles();
    QThreadPool::globalInstance()->start([this, folders, imports] {
        auto photos = std::make_shared<QVariantList>(scanFolders(folders, imports));
        QMetaObject::invokeMethod(this, [this, photos] {
            m_scanning = false;
            applyScan(std::move(*photos));
            if (m_rescan) { m_rescan = false; refresh(); }
        }, Qt::QueuedConnection);
    });
}

void GalleryLibrary::applyScan(QVariantList photos)
{
    m_photos = std::move(photos);
    redecorate();
    emit changed();
}

void GalleryLibrary::decorate(QVariantMap &photo) const
{
    const QString path = photo.value("path").toString();
    const bool favorite = m_favorites.contains(path);
    QStringList keys{"folder:" + photo.value("album").toString()};
    if (favorite) keys << QStringLiteral("favourites");
    for (const QString &name : m_albumOrder)
        if (m_albums.value(name).contains(path)) keys << "user:" + name;
    photo.insert("favorite", favorite);
    photo.insert("albumKeys", keys);
}

void GalleryLibrary::redecorate()
{
    for (QVariant &item : m_photos) {
        QVariantMap photo = item.toMap();
        decorate(photo);
        item = photo;
    }
}

void GalleryLibrary::loadState()
{
    if (m_db.open(m_storage) && reloadState()) exportState();
    else m_error = tr("Could not open your albums.");
}

bool GalleryLibrary::reloadState()
{
    QSet<QString> favorites;
    QList<AlbumDb::Album> albums;
    if (!m_db.read(favorites, albums)) return false;
    m_favorites = favorites;
    m_albums.clear();
    m_albumOrder.clear();
    for (const auto &album : std::as_const(albums)) {
        m_albumOrder << album.name;
        m_albums.insert(album.name, album.paths);
    }
    return true;
}

void GalleryLibrary::exportState() const
{
    QJsonArray albums;
    for (const QString &name : m_albumOrder)
        albums.append(QJsonObject{{"name", name}, {"photos", QJsonArray::fromStringList(m_albums.value(name))}});
    QStringList favourites(m_favorites.begin(), m_favorites.end());
    favourites.sort();
    QSaveFile file(m_storage + "/library.json");
    if (!file.open(QIODevice::WriteOnly)) return;
    file.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
    file.write(QJsonDocument(QJsonObject{{"favourites", QJsonArray::fromStringList(favourites)}, {"albums", albums}}).toJson());
    file.commit();
}

bool GalleryLibrary::stored(bool saved)
{
    if (!saved || !reloadState()) {
        m_error = tr("Could not save your albums.");
        emit changed();
        return false;
    }
    m_error.clear();
    exportState();
    redecorate();
    emit changed();
    return true;
}

QStringList GalleryLibrary::knownPaths(const QStringList &paths) const
{
    QStringList known;
    for (const QString &path : paths)
        if (indexOfPath(path) >= 0) known << path;
    return known;
}

void GalleryLibrary::toggleFavorite(const QString &path)
{
    setFavorites({path}, !m_favorites.contains(path));
}

void GalleryLibrary::setFavorites(const QStringList &paths, bool favorite)
{
    const QStringList known = knownPaths(paths);
    if (!known.isEmpty()) stored(m_db.setFavourites(known, favorite));
}

bool GalleryLibrary::createAlbum(const QString &name, const QStringList &paths)
{
    const QString trimmed = name.trimmed();
    if (!validAlbumName(trimmed) || m_albums.contains(trimmed)) return false;
    return stored(m_db.create(trimmed, knownPaths(paths)));
}

bool GalleryLibrary::addToAlbum(const QString &name, const QStringList &paths)
{
    const QString trimmed = name.trimmed();
    if (!validAlbumName(trimmed) || paths.isEmpty()) return false;
    return stored(m_db.add(trimmed, knownPaths(paths)));
}

bool GalleryLibrary::removeFromAlbum(const QString &name, const QStringList &paths)
{
    if (!m_albums.contains(name) || paths.isEmpty()) return false;
    return stored(m_db.removePhotos(name, paths));
}

bool GalleryLibrary::renameAlbum(const QString &from, const QString &to)
{
    const QString trimmed = to.trimmed();
    if (!m_albums.contains(from) || !validAlbumName(trimmed) || m_albums.contains(trimmed)) return false;
    return stored(m_db.rename(from, trimmed));
}

bool GalleryLibrary::deleteAlbum(const QString &name)
{
    return m_albums.contains(name) && stored(m_db.remove(name));
}

QStringList GalleryLibrary::userAlbums() const { return m_albumOrder; }

int GalleryLibrary::indexOfPath(const QString &path) const
{
    for (int i = 0; i < m_photos.size(); ++i)
        if (m_photos[i].toMap().value("path").toString() == path) return i;
    return -1;
}

void GalleryLibrary::removePaths(const QStringList &paths)
{
    const QSet<QString> removed(paths.begin(), paths.end());
    m_photos.removeIf([&removed](const QVariant &item) { return removed.contains(item.toMap().value("path").toString()); });
    emit changed();
}

QStringList GalleryLibrary::supportedFormats() const
{
    QStringList formats;
    for (const auto &format : QImageReader::supportedImageFormats()) formats.append(QString::fromLatin1(format).toUpper());
    formats.removeDuplicates(); formats.sort(); return formats;
}

QStringList GalleryLibrary::supportedMimeTypes() const
{
    QStringList types;
    for (const auto &type : QImageReader::supportedMimeTypes()) types.append(QString::fromLatin1(type));
    types.removeDuplicates(); types.sort(); return types;
}

int GalleryLibrary::appendImage(const QString &path, const QString &album, const QString &date)
{
    const QString canonical = QFileInfo(path).canonicalFilePath();
    const int existing = canonical.isEmpty() ? -1 : indexOfPath(canonical);
    if (existing >= 0) return existing;
    QVariantMap photo = describe(path, album, date);
    if (photo.isEmpty()) return -1;
    if (!m_storage.isEmpty() && canonical.startsWith(QDir(m_storage).canonicalPath() + "/Images/")) photo.insert("imported", true);
    decorate(photo);
    m_photos.append(photo);
    return m_photos.size() - 1;
}

QVariantList GalleryLibrary::albums() const
{
    QVariantList result;
    QHash<QString, int> positions;
    auto entry = [&result, &positions](const QString &key, const QString &name, bool user) {
        if (!positions.contains(key)) {
            positions.insert(key, result.size());
            result.append(QVariantMap{{"key", key}, {"name", name}, {"user", user}, {"count", 0},
                                      {"cover", QUrl()}, {"covers", QVariantList()}});
        }
        return positions.value(key);
    };
    auto add = [&result, &entry](const QString &key, const QString &name, bool user, const QVariantMap &photo) {
        const int position = entry(key, name, user);
        QVariantMap album = result.at(position).toMap();
        album["count"] = album["count"].toInt() + 1;
        QVariantList covers = album["covers"].toList();
        if (covers.isEmpty()) album["cover"] = photo.value("url");
        if (covers.size() < 6) covers << photo.value("url");
        album["covers"] = covers;
        result[position] = album;
    };
    for (const auto &item : m_photos) {
        const QVariantMap photo = item.toMap();
        if (photo.value("favorite").toBool()) add(QStringLiteral("favourites"), tr("Favourites"), false, photo);
    }
    for (const QString &name : m_albumOrder) {
        entry("user:" + name, name, true);
        const QStringList paths = m_albums.value(name);
        const QSet<QString> members(paths.begin(), paths.end());
        for (const auto &item : m_photos)
            if (members.contains(item.toMap().value("path").toString())) add("user:" + name, name, true, item.toMap());
    }
    for (const auto &item : m_photos) {
        const QVariantMap photo = item.toMap();
        add("folder:" + photo.value("album").toString(), photo.value("album").toString(), false, photo);
    }
    return result;
}

bool GalleryLibrary::loadFolder(const QUrl &folder)
{
    if (!folder.isLocalFile() || !QFileInfo(folder.toLocalFile()).isDir()) {
        m_error = tr("Choose a local image folder."); emit changed(); return false;
    }
    m_photos.clear(); m_error.clear();
    const QDir directory(folder.toLocalFile());
    QStringList filters;
    for (const auto &format : supportedFormats()) filters << "*." + format.toLower() << "*." + format;
    for (const auto &file : directory.entryInfoList(filters, QDir::Files | QDir::Readable, QDir::Time)) {
        appendImage(file.absoluteFilePath());
        if (m_photos.size() >= 1000) break;
    }
    emit changed(); return true;
}

int GalleryLibrary::openImage(const QUrl &image)
{
    const int index = image.isLocalFile() ? appendImage(image.toLocalFile()) : -1;
    m_error = index < 0 ? tr("This image could not be opened by an installed decoder.") : QString();
    emit changed(); return index;
}

int GalleryLibrary::importImage(const QUrl &image, const QString &name)
{
    const QString filename = QFileInfo(name).fileName();
    auto failed = [this]() { m_error = tr("Could not save the selected image."); emit changed(); return -1; };
    if (m_storage.isEmpty() || !image.isLocalFile() || filename.isEmpty() || filename == "." || filename == "..") return failed();
    QFile input(image.toLocalFile());
    QImageReader reader(image.toLocalFile());
    if (!input.open(QIODevice::ReadOnly) || input.size() <= 0 || input.size() > 64 * 1024 * 1024 || !reader.canRead()) return failed();
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&input) || !input.seek(0)) return failed();
    const QString folder = m_storage + "/Images/" + QString::fromLatin1(hash.result().toHex());
    if (QFileInfo(folder).isSymLink() || !QDir().mkpath(folder)) return failed();
    QFile::setPermissions(folder, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    const auto existing = QDir(folder).entryInfoList(QDir::Files | QDir::Readable | QDir::NoSymLinks);
    for (const auto &file : existing) {
        const int index = appendImage(file.absoluteFilePath(), tr("Selected photos"));
        if (index >= 0) { m_error.clear(); emit changed(); return index; }
    }
    QSaveFile output(folder + '/' + filename);
    if (!output.open(QIODevice::WriteOnly) || !output.setPermissions(QFile::ReadOwner | QFile::WriteOwner)) return failed();
    while (!input.atEnd()) {
        const QByteArray bytes = input.read(256 * 1024);
        if (bytes.isEmpty() || output.write(bytes) != bytes.size()) return failed();
    }
    output.setFileTime(QFileInfo(input).lastModified(), QFileDevice::FileModificationTime);
    if (!output.commit()) return failed();
    const int index = appendImage(output.fileName(), tr("Selected photos"));
    m_error = index < 0 ? tr("This image could not be opened by an installed decoder.") : QString();
    emit changed(); return index;
}

bool GalleryLibrary::loadSampleLibrary(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 1024 * 1024) return false;
    QJsonParseError error;
    const auto document = QJsonDocument::fromJson(file.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray()) return false;
    m_photos.clear(); m_error.clear();
    for (const auto &item : document.array()) {
        const auto value = item.toVariant().toMap();
        appendImage(value.value("path").toString(), value.value("album").toString(), value.value("date").toString());
        if (m_photos.size() >= 1000) break;
    }
    std::stable_sort(m_photos.begin(), m_photos.end(), newestFirst);
    emit changed(); return true;
}
