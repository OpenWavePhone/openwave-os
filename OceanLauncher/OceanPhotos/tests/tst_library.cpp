#include "../GalleryLibrary.h"
#include <QFile>
#include <QImage>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QtTest>

class GalleryTest : public QObject
{
    Q_OBJECT
private slots:
    void decoderDiscovery() {
        GalleryLibrary library;
        QVERIFY(library.supportedFormats().contains("PNG"));
        QStringList formats = library.supportedFormats(); formats.removeDuplicates();
        QCOMPARE(formats, library.supportedFormats());
        const QStringList types = library.supportedMimeTypes();
        QVERIFY(types.contains("image/png"));
        QVERIFY(types.size() <= 32);
        const QRegularExpression portalMime("^[a-zA-Z0-9/.+\\-]+$");
        for (const QString &type : types) QVERIFY(portalMime.match(type).hasMatch());
    }
    void importMetadataAndDeduplicate() {
        QTemporaryDir folder;
        const auto path = folder.filePath("test.png");
        QImage image(120, 80, QImage::Format_RGB32); image.fill(Qt::cyan);
        QVERIFY(image.save(path));
        GalleryLibrary library;
        QCOMPARE(library.openImage(QUrl::fromLocalFile(path)), 0);
        const auto photo = library.photos().first().toMap();
        QCOMPARE(photo["format"].toString(), QString("PNG"));
        QCOMPARE(photo["dimensions"].toString(), QString("120 × 80"));
        QCOMPARE(library.openImage(QUrl::fromLocalFile(path)), 0);
        QCOMPARE(library.photos().size(), 1);
        QCOMPARE(library.albums().first().toMap()["count"].toInt(), 1);
    }
    void badImageDoesNotDiscardLibrary() {
        QTemporaryDir folder;
        const auto valid = folder.filePath("photo.png");
        QImage image(8, 8, QImage::Format_RGB32); image.fill(Qt::green); QVERIFY(image.save(valid));
        QFile damaged(folder.filePath("broken.png")); QVERIFY(damaged.open(QIODevice::WriteOnly));
        damaged.write("invalid image"); damaged.close();
        GalleryLibrary library;
        QCOMPARE(library.openImage(QUrl::fromLocalFile(valid)), 0);
        QCOMPARE(library.openImage(QUrl::fromLocalFile(damaged.fileName())), -1);
        QVERIFY(!library.error().isEmpty()); QCOMPARE(library.photos().size(), 1);
        QVERIFY(!library.loadFolder(QUrl("https://example.invalid/photos")));
        QCOMPARE(library.photos().size(), 1);
    }
    void importedPhotosSurvivePortalTemporaryFileRemoval() {
        QTemporaryDir grant;
        const QString source = grant.filePath("photo.png");
        QImage image(24, 12, QImage::Format_RGB32); image.fill(Qt::magenta); QVERIFY(image.save(source));
        GalleryLibrary library;
        QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "Holiday.png"), 0);
        const auto first = library.photos().first().toMap();
        QCOMPARE(first["title"].toString(), QString("Holiday.png"));
        QCOMPARE(first["album"].toString(), QString("Selected photos"));
        QVERIFY(QFile::remove(source));
        QVERIFY(!QImageReader(first["url"].toUrl().toLocalFile()).read().isNull());
        image.fill(Qt::cyan); QVERIFY(image.save(source));
        QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "Second.png"), 1);
        QVERIFY(QFile::exists(first["url"].toUrl().toLocalFile()));
    }
    void importsSurviveRestartAndCacheRemoval() {
        QTemporaryDir appData, grant;
        const QString source = grant.filePath("photo.png");
        QImage image(40, 20, QImage::Format_RGB32); image.fill(Qt::yellow); QVERIFY(image.save(source));
        const QString storage = appData.filePath("Data/Gallery");
        QUrl saved;
        {
            GalleryLibrary library(storage);
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "Holiday.png"), 0);
            saved = library.photos().first().toMap()["url"].toUrl();
            QVERIFY(QFile::remove(source));
        }
        QVERIFY(QDir().mkpath(appData.filePath("Cache")));
        QVERIFY(QDir(appData.filePath("Cache")).removeRecursively());
        GalleryLibrary restored(storage);
        QCOMPARE(restored.photos().size(), 1);
        QCOMPARE(restored.photos().first().toMap()["title"].toString(), QString("Holiday.png"));
        QCOMPARE(restored.photos().first().toMap()["url"].toUrl(), saved);
        QVERIFY(!QImageReader(saved.toLocalFile()).read().isNull());
    }
    void identicalImportsDeduplicateAndNameCollisionsRemainDistinct() {
        QTemporaryDir data, grant;
        const QString source = grant.filePath("photo.png");
        QImage image(10, 10, QImage::Format_RGB32); image.fill(Qt::red); QVERIFY(image.save(source));
        {
            GalleryLibrary library(data.path());
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "photo.png"), 0);
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "renamed.png"), 0);
            image.fill(Qt::blue); QVERIFY(image.save(source));
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "photo.png"), 1);
            QCOMPARE(library.photos().size(), 2);
        }
        GalleryLibrary restored(data.path());
        QCOMPARE(restored.photos().size(), 2);
        QVERIFY(restored.photos()[0].toMap()["url"] != restored.photos()[1].toMap()["url"]);
    }
    void brokenSavedFilesDoNotDiscardHealthyPhotos() {
        QTemporaryDir data, grant;
        const QString source = grant.filePath("photo.png");
        QImage image(10, 10, QImage::Format_RGB32); image.fill(Qt::red); QVERIFY(image.save(source));
        QString broken;
        {
            GalleryLibrary library(data.path());
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "broken.png"), 0);
            broken = library.photos().first().toMap()["url"].toUrl().toLocalFile();
            image.fill(Qt::green); QVERIFY(image.save(source));
            QCOMPARE(library.importImage(QUrl::fromLocalFile(source), "valid.png"), 1);
        }
        QFile corrupt(broken); QVERIFY(corrupt.open(QIODevice::WriteOnly)); corrupt.write("corrupted"); corrupt.close();
        GalleryLibrary restored(data.path());
        QCOMPARE(restored.photos().size(), 1);
        QCOMPARE(restored.photos().first().toMap()["title"].toString(), QString("valid.png"));
        QFile bad(grant.filePath("bad.png")); QVERIFY(bad.open(QIODevice::WriteOnly)); bad.write("invalid"); bad.close();
        QCOMPARE(restored.importImage(QUrl::fromLocalFile(bad.fileName()), "bad.png"), -1);
        QCOMPARE(restored.photos().size(), 1);
    }
    void detectFileContentAndFilterFolder() {
        QTemporaryDir folder;
        QImage image(5, 7, QImage::Format_RGB32); image.fill(Qt::blue);
        QVERIFY(image.save(folder.filePath("valid.png")));
        QVERIFY(image.save(folder.filePath("unusual.extension"), "PNG"));
        QFile text(folder.filePath("notes.txt")); QVERIFY(text.open(QIODevice::WriteOnly)); text.write("not an image"); text.close();
        GalleryLibrary library;
        QVERIFY(library.loadFolder(QUrl::fromLocalFile(folder.path())));
        QCOMPARE(library.photos().size(), 1);
        QCOMPARE(library.openImage(QUrl::fromLocalFile(folder.filePath("unusual.extension"))), 1);
        QCOMPARE(library.photos().at(1).toMap()["format"].toString(), QString("PNG"));
    }
    void exifDateAndCameraAreRead() {
        QTemporaryDir folder;
        const QString path = folder.filePath("camera.jpg");
        QImage image(64, 48, QImage::Format_RGB32); image.fill(Qt::gray);
        QVERIFY(image.save(path, "JPEG"));
        QByteArray tiff("II\x2a\0\x08\0\0\0", 8);
        auto u16 = [](quint16 v) { return QByteArray(1, char(v & 255)) + char(v >> 8); };
        auto u32 = [&u16](quint32 v) { return u16(quint16(v & 0xffff)) + u16(quint16(v >> 16)); };
        auto entry = [&](quint16 tag, quint16 type, quint32 count, quint32 value) { return u16(tag) + u16(type) + u32(count) + u32(value); };
        const quint32 ifd0 = 8, ifd0Size = 2 + 2 * 12 + 4, exif = ifd0 + ifd0Size, exifSize = 2 + 2 * 12 + 4;
        const quint32 model = exif + exifSize, date = model + 8, aperture = date + 20;
        tiff += u16(2) + entry(0x0110, 2, 8, model) + entry(0x8769, 4, 1, exif) + u32(0);
        tiff += u16(2) + entry(0x9003, 2, 20, date) + entry(0x829d, 5, 1, aperture) + u32(0);
        tiff += QByteArray("Pixel 9\0", 8) + QByteArray("2025:06:07 08:09:10\0", 20) + u32(18) + u32(10);
        QByteArray segment("Exif\0\0", 6); segment += tiff;
        const int length = segment.size() + 2;
        QByteArray app1("\xff\xe1", 2); app1 += char(length >> 8); app1 += char(length & 255); app1 += segment;
        QFile file(path); QVERIFY(file.open(QIODevice::ReadOnly)); QByteArray bytes = file.readAll(); file.close();
        bytes.insert(2, app1);
        QVERIFY(file.open(QIODevice::WriteOnly)); file.write(bytes); file.close();
        const GalleryExif data = GalleryLibrary::readExif(path);
        QCOMPARE(data.camera, QString("Pixel 9"));
        QCOMPARE(data.taken, QDateTime(QDate(2025, 6, 7), QTime(8, 9, 10)));
        QCOMPARE(data.exposure, QString("f/1.8"));
        GalleryLibrary library;
        QCOMPARE(library.openImage(QUrl::fromLocalFile(path)), 0);
        QCOMPARE(library.photos().first().toMap()["yearLabel"].toString(), QString("2025"));
        for (int size = 0; size < bytes.size(); size += 7) {
            QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate)); file.write(bytes.left(size)); file.close();
            GalleryLibrary::readExif(path);
        }
    }
    void scansLibraryFoldersAndSkipsHiddenAndLinks() {
        QTemporaryDir home, data;
        QImage image(10, 20, QImage::Format_RGB32); image.fill(Qt::red);
        for (const char *folder : {"Pictures/Trip", "Downloads", "AndroidData/DCIM/Camera", "AndroidData/Android", "Pictures/.thumbs", "Secret"})
            QVERIFY(QDir().mkpath(home.filePath(folder)));
        for (const char *name : {"Pictures/a.png", "Pictures/Trip/b.png", "Downloads/c.png", "AndroidData/DCIM/Camera/d.png",
                                 "Pictures/.thumbs/hidden.png", "Secret/e.png"})
            QVERIFY(image.save(home.filePath(name)));
        QVERIFY(QFile::link(home.filePath("Secret"), home.filePath("Pictures/linked")));
        GalleryLibrary library(data.path());
        library.setLibraryRoot(home.path());
        QVERIFY(library.libraryAvailable());
        library.scanNow();
        QStringList titles, albums;
        for (const auto &photo : library.photos()) titles << photo.toMap()["title"].toString();
        for (const auto &album : library.albums()) albums << album.toMap()["name"].toString();
        titles.sort(); albums.sort();
        QCOMPARE(titles, QStringList({"a.png", "b.png", "c.png", "d.png"}));
        QCOMPARE(albums, QStringList({"Camera", "Downloads", "Pictures", "Trip"}));
    }
    void favoritesAndAlbumsPersist() {
        QTemporaryDir home, data;
        QVERIFY(QDir().mkpath(home.filePath("Pictures")));
        QImage image(10, 10, QImage::Format_RGB32); image.fill(Qt::red);
        QVERIFY(image.save(home.filePath("Pictures/a.png"))); QVERIFY(image.save(home.filePath("Pictures/b.png")));
        QString first;
        {
            GalleryLibrary library(data.path());
            library.setLibraryRoot(home.path()); library.scanNow();
            first = library.photos().first().toMap()["path"].toString();
            library.toggleFavorite(first);
            QVERIFY(library.addToAlbum("  Holiday ", {first}));
            QVERIFY(!library.addToAlbum("   ", {first}));
            library.toggleFavorite("/not/in/library");
        }
        GalleryLibrary library(data.path());
        library.setLibraryRoot(home.path()); library.scanNow();
        const auto photo = library.photos().at(library.indexOfPath(first)).toMap();
        QVERIFY(photo["favorite"].toBool());
        QVERIFY(photo["albumKeys"].toStringList().contains("user:Holiday"));
        QCOMPARE(library.userAlbums(), QStringList{"Holiday"});
        QCOMPARE(library.albums().first().toMap()["key"].toString(), QString("favourites"));
        library.removePaths({first});
        QCOMPARE(library.photos().size(), 1);
        QCOMPARE(library.indexOfPath(first), -1);
    }
    void albumsCanBeCreatedFilledRenamedAndDeleted() {
        QTemporaryDir home, data;
        QVERIFY(QDir().mkpath(home.filePath("Pictures")));
        QImage image(10, 10, QImage::Format_RGB32); image.fill(Qt::red);
        QVERIFY(image.save(home.filePath("Pictures/a.png"))); QVERIFY(image.save(home.filePath("Pictures/b.png")));
        auto album = [](const GalleryLibrary &library, const QString &key) {
            for (const auto &item : library.albums())
                if (item.toMap()["key"].toString() == key) return item.toMap();
            return QVariantMap();
        };
        QStringList paths;
        {
            GalleryLibrary library(data.path());
            library.setLibraryRoot(home.path()); library.scanNow();
            for (const auto &item : library.photos()) paths << item.toMap()["path"].toString();
            QVERIFY(library.createAlbum("Empty", {}));
            QVERIFY(!library.createAlbum(" Empty ", {}));
            QVERIFY(!library.createAlbum("   ", {}));
            QVERIFY(!library.createAlbum(QString(65, 'x'), {}));
            QCOMPARE(album(library, "user:Empty")["count"].toInt(), 0);
            QVERIFY(album(library, "user:Empty")["user"].toBool());
            QVERIFY(album(library, "user:Empty")["covers"].toList().isEmpty());
            QVERIFY(library.createAlbum("Trip", {paths[0], "/not/in/library"}));
            QCOMPARE(album(library, "user:Trip")["count"].toInt(), 1);
            QVERIFY(library.addToAlbum("Trip", {paths[1], paths[0]}));
            QCOMPARE(album(library, "user:Trip")["count"].toInt(), 2);
            QVERIFY(library.removeFromAlbum("Trip", {paths[0]}));
            QVERIFY(!library.removeFromAlbum("Missing", {paths[0]}));
            QCOMPARE(album(library, "user:Trip")["count"].toInt(), 1);
            QVERIFY(!library.renameAlbum("Trip", "Empty"));
            QVERIFY(library.renameAlbum("Trip", " Summer "));
            QCOMPARE(library.userAlbums(), QStringList({"Empty", "Summer"}));
            QVERIFY(library.error().isEmpty());
        }
        {
            GalleryLibrary library(data.path());
            library.setLibraryRoot(home.path()); library.scanNow();
            QCOMPARE(library.userAlbums(), QStringList({"Empty", "Summer"}));
            QCOMPARE(album(library, "user:Summer")["count"].toInt(), 1);
            QVERIFY(library.photos().at(library.indexOfPath(paths[1])).toMap()["albumKeys"].toStringList().contains("user:Summer"));
            QVERIFY(library.deleteAlbum("Summer"));
            QVERIFY(!library.deleteAlbum("Summer"));
            QCOMPARE(library.photos().size(), 2);
            QVERIFY(QFile::exists(paths[1]));
        }
        GalleryLibrary library(data.path());
        QCOMPARE(library.userAlbums(), QStringList{"Empty"});
        QVERIFY(QFile::exists(data.filePath("albums.db")));
        QCOMPARE(QFile::permissions(data.filePath("albums.db")) & (QFile::ReadGroup | QFile::ReadOther), QFile::Permissions());
        QFile exported(data.filePath("library.json")); QVERIFY(exported.open(QIODevice::ReadOnly));
        const auto state = QJsonDocument::fromJson(exported.readAll()).object();
        QCOMPARE(state["albums"].toArray().size(), 1);
        QCOMPARE(state["albums"].toArray().first().toObject()["name"].toString(), QString("Empty"));
    }
    void earlierSavedAlbumsMoveIntoTheDatabase() {
        QTemporaryDir data;
        const QByteArray earlier = QJsonDocument(QJsonObject{{"favourites", QJsonArray{"/photos/a.png"}},
            {"albums", QJsonArray{QJsonObject{{"name", "Zoo"}, {"photos", QJsonArray{"/photos/b.png", "/photos/a.png"}}},
                                  QJsonObject{{"name", "Art"}, {"photos", QJsonArray{}}}}}}).toJson();
        QFile file(data.filePath("library.json")); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(earlier); file.close();
        {
            GalleryLibrary library(data.path());
            QCOMPARE(library.userAlbums(), QStringList({"Zoo", "Art"}));
            QVERIFY(library.error().isEmpty());
        }
        QFile backup(data.filePath("library.json.before-albumdb")); QVERIFY(backup.open(QIODevice::ReadOnly));
        QCOMPARE(backup.readAll(), earlier);
        QSet<QString> favourites; QList<AlbumDb::Album> albums;
        AlbumDb db; QVERIFY(db.open(data.path())); QVERIFY(db.read(favourites, albums));
        QCOMPARE(favourites, QSet<QString>{"/photos/a.png"});
        QCOMPARE(albums.size(), 2);
        QCOMPARE(albums[0].paths, QStringList({"/photos/b.png", "/photos/a.png"}));
        QVERIFY(db.remove("Zoo"));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate)); file.write(earlier); file.close();
        GalleryLibrary again(data.path());
        QCOMPARE(again.userAlbums(), QStringList{"Art"});
    }
    void damagedDatabaseKeepsTheSavedFile() {
        QTemporaryDir data;
        const QByteArray earlier = "{\"favourites\":[],\"albums\":[{\"name\":\"Zoo\",\"photos\":[]}]}";
        QFile file(data.filePath("library.json")); QVERIFY(file.open(QIODevice::WriteOnly)); file.write(earlier); file.close();
        QFile damaged(data.filePath("albums.db")); QVERIFY(damaged.open(QIODevice::WriteOnly));
        damaged.write(QByteArray(4096, 'x')); damaged.close();
        GalleryLibrary library(data.path());
        QVERIFY(!library.error().isEmpty());
        QVERIFY(!library.createAlbum("New", {}));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), earlier);
    }
    void sampleAlbumsAndSorting() {
        QTemporaryDir folder;
        QImage image(4, 4, QImage::Format_RGB32); image.fill(Qt::white);
        const auto older = folder.filePath("older.png"), newer = folder.filePath("newer.png");
        QVERIFY(image.save(older)); QVERIFY(image.save(newer));
        QFile sample(folder.filePath("sample.json")); QVERIFY(sample.open(QIODevice::WriteOnly));
        sample.write(QJsonDocument(QJsonArray{
            QJsonObject{{"path", older}, {"album", "Landscapes"}, {"date", "2026-10-13T09:00:00+03:00"}},
            QJsonObject{{"path", newer}, {"album", "Favorites"}, {"date", "2026-10-16T09:00:00+03:00"}}
        }).toJson()); sample.close();
        GalleryLibrary library;
        QVERIFY(library.loadSampleLibrary(sample.fileName()));
        QCOMPARE(library.photos().first().toMap()["title"].toString(), QString("newer.png"));
        QCOMPARE(library.albums().size(), 2);
    }
};
QTEST_MAIN(GalleryTest)
#include "tst_library.moc"
