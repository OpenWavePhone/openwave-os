#include "../FilesBackend.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <sys/stat.h>
#include <fcntl.h>

static bool selectItem(FilesBackend &files, const QString &name)
{
    for (int row = 0; row < files.rowCount(); ++row) {
        if (files.data(files.index(row), FilesBackend::NameRole).toString() == name) {
            files.activate(row); return true;
        }
    }
    return false;
}

static bool writeFile(const QString &path, const QByteArray &bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
}

static QByteArray readFile(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

class FilesBackendTest : public QObject
{
    Q_OBJECT
private slots:
    void profileAndNavigation();
    void confinement();
    void replacementSafety();
    void selectionAndRename();
    void deletionCancellationAndStaleSelection();
    void recursiveDeletionDoesNotFollowLinks();
    void copyingAndMovingSelection();
    void transferRejectsStaleSourceAndCleansFailedCopy();
    void sharedFolderKeepsGroupAccess();
    void movingAcrossMounts();
    void trashLifecycle();
    void externalFolderIsListedByItsProvider();
    void changesInOneFolderKeepTheOtherRows();
};

void FilesBackendTest::profileAndNavigation()
{
    QTemporaryDir storage;
    QVERIFY(storage.isValid());
    FilesBackend files(QStringLiteral("root"), storage.path() + QStringLiteral("/Data/Users"));
    QCOMPARE(files.userName(), QStringLiteral("root"));
    QCOMPARE(files.rowCount(), 4);
    QCOMPARE(files.breadcrumb(), QStringLiteral("Home"));
    for (const QString &name : {"Downloads", "Musics", "Videos", "Documents"})
        QVERIFY(QFileInfo::exists(files.rootPath() + QLatin1Char('/') + name));

    QFile hidden(files.rootPath() + QStringLiteral("/.private.txt"));
    QVERIFY(hidden.open(QIODevice::WriteOnly));
    hidden.close();
    const QString hiddenFolder = files.rootPath() + QStringLiteral("/.private-folder");
    QVERIFY(QDir().mkdir(hiddenFolder));
    files.refresh();
    QVERIFY(!files.showHidden());
    QCOMPARE(files.rowCount(), 4);
    files.setShowHidden(true);
    QCOMPARE(files.rowCount(), 6);
    files.setSearchQuery(QStringLiteral(".private-folder"));
    QCOMPARE(files.rowCount(), 1);
    QVERIFY(files.data(files.index(0), FilesBackend::FolderRole).toBool());
    files.activate(0);
    QCOMPARE(files.currentPath(), hiddenFolder);
    QVERIFY(files.up());
    files.setShowHidden(false);
    QCOMPARE(files.rowCount(), 4);
    files.setSearchQuery(QStringLiteral(".private"));
    QCOMPARE(files.rowCount(), 0);
    files.setSearchQuery({});
    QVERIFY(hidden.remove());
    QVERIFY(QDir().rmdir(hiddenFolder));
    files.refresh();

    QVERIFY(files.createFolder(QStringLiteral("Designs")));
    QVERIFY(files.createFile(QStringLiteral("notes.txt")));
    QCOMPARE(files.rowCount(), 6);
    files.setSearchQuery(QStringLiteral("design"));
    QCOMPARE(files.rowCount(), 1);
    QCOMPARE(files.data(files.index(0), FilesBackend::NameRole).toString(), QStringLiteral("Designs"));
    files.activate(0);
    QCOMPARE(files.breadcrumb(), QStringLiteral("Home > Designs"));
    QCOMPARE(files.searchQuery(), QString());
    QVERIFY(files.createFile(QStringLiteral("inside.txt")));
    QCOMPARE(files.rowCount(), 1);
    QVERIFY(files.createFile(QStringLiteral("track.mp3")));
    QCOMPARE(files.rowCount(), 2);
    const int audioRow = files.data(files.index(0), FilesBackend::AudioRole).toBool() ? 0 : 1;
    QVERIFY(files.data(files.index(audioRow), FilesBackend::AudioRole).toBool());
    files.activate(audioRow);
    QVERIFY(files.previewVisible());
    QVERIFY(files.previewAudio());
    QVERIFY(files.previewPath().startsWith(files.rootPath() + QLatin1Char('/')));
    QVERIFY(files.up());
    QVERIFY(!files.previewVisible());
    QVERIFY(files.previewPath().isEmpty());
    QVERIFY(files.up());
    QCOMPARE(files.breadcrumb(), QStringLiteral("Home"));
    QVERIFY(!files.up());
}

void FilesBackendTest::confinement()
{
    QTemporaryDir storage;
    QVERIFY(storage.isValid());
    const QString usersPath = storage.path() + QStringLiteral("/Data/Users");
    FilesBackend files(QStringLiteral("root"), usersPath);
    QVERIFY(!files.createFile(QStringLiteral("../escape.txt")));
    QVERIFY(!files.createFolder(QStringLiteral("/tmp/escape")));
    QVERIFY(!QFileInfo::exists(storage.path() + QStringLiteral("/Data/escape.txt")));

    QVERIFY(QFile::link(storage.path(), files.rootPath() + QStringLiteral("/escape-link")));
    files.refresh();
    for (int row = 0; row < files.rowCount(); ++row)
        QVERIFY(files.data(files.index(row), FilesBackend::NameRole).toString() != QStringLiteral("escape-link"));
    FilesBackend redirected(QStringLiteral("root"), storage.path() + QStringLiteral("/Data/UsersRedirect"));
    QVERIFY(redirected.error().isEmpty());
    QVERIFY(QFile::link(storage.path(), usersPath + QStringLiteral("/redirect")));
    FilesBackend bad(QStringLiteral("redirect"), usersPath);
    QVERIFY(!bad.error().isEmpty());
    QCOMPARE(bad.rowCount(), 0);
}

void FilesBackendTest::replacementSafety()
{
    QTemporaryDir storage;
    FilesBackend files(QStringLiteral("root"), storage.path() + QStringLiteral("/Users"));
    const QString directory = files.currentPath();
    const QString path = directory + QStringLiteral("/original.txt");
    QFile original(path);
    QVERIFY(original.open(QIODevice::WriteOnly));
    QCOMPARE(original.write("keep these bytes"), qint64(16));
    original.close();
    QVERIFY(files.fileExists(QStringLiteral("original.txt")));
    QVERIFY(!files.createFile(QStringLiteral("original.txt")));
    QVERIFY(!files.replaceFile(QStringLiteral("original.txt"), directory + QStringLiteral("/Documents")));
    QVERIFY(!files.replaceFile(QStringLiteral("../original.txt"), directory));
    QVERIFY(!files.replaceFile(QStringLiteral("Documents"), directory));
    QVERIFY(QFile::link(path, directory + QStringLiteral("/linked.txt")));
    QVERIFY(!files.fileExists(QStringLiteral("linked.txt")));
    QVERIFY(!files.replaceFile(QStringLiteral("linked.txt"), directory));
    QVERIFY(original.open(QIODevice::ReadOnly));
    QCOMPARE(original.readAll(), QByteArray("keep these bytes"));
    original.close();
    QVERIFY(files.replaceFile(QStringLiteral("original.txt"), directory));
    QCOMPARE(QFileInfo(path).size(), qint64(0));
    QVERIFY(!files.replaceFile(QStringLiteral("missing.txt"), directory));
    QVERIFY(!QFileInfo::exists(directory + QStringLiteral("/missing.txt")));
}

void FilesBackendTest::selectionAndRename()
{
    QTemporaryDir storage;
    FilesBackend files(QStringLiteral("root"), storage.path() + QStringLiteral("/Users"));
    const QString directory = files.currentPath();
    QFile original(directory + QStringLiteral("/original.txt"));
    QVERIFY(original.open(QIODevice::WriteOnly));
    original.write("preserve contents");
    original.close();
    QVERIFY(files.createFolder(QStringLiteral("Original folder")));
    QFile nested(directory + QStringLiteral("/Original folder/child.txt"));
    QVERIFY(nested.open(QIODevice::WriteOnly));
    nested.write("nested contents"); nested.close();
    files.refresh();
    auto select = [&](const QString &name) {
        for (int row = 0; row < files.rowCount(); ++row) {
            if (files.data(files.index(row), FilesBackend::NameRole).toString() == name) {
                files.activate(row); return true;
            }
        }
        return false;
    };
    files.setSelectionMode(true);
    QCOMPARE(files.selectedCount(), 0);
    QVERIFY(select(QStringLiteral("original.txt")));
    QCOMPARE(files.selectedName(), QStringLiteral("original.txt"));
    QVERIFY(!files.selectedFolder());
    QVERIFY(!files.previewVisible());
    QCOMPARE(files.currentPath(), directory);
    QVERIFY(select(QStringLiteral("Original folder")));
    QCOMPARE(files.selectedCount(), 2);
    QVERIFY(files.selectedName().isEmpty());
    QVERIFY(select(QStringLiteral("original.txt")));
    QCOMPARE(files.selectedName(), QStringLiteral("Original folder"));
    QVERIFY(files.selectedFolder());
    QVERIFY(files.renameItem(QStringLiteral("Original folder"), QStringLiteral("Renamed folder"), directory));
    QVERIFY(!files.selectionMode());
    QCOMPARE(files.selectedCount(), 0);
    QVERIFY(!QFileInfo::exists(nested.fileName()));
    QVERIFY(QFileInfo::exists(directory + QStringLiteral("/Renamed folder/child.txt")));
    QVERIFY(files.createFile(QStringLiteral("existing.txt")));
    QVERIFY(!files.renameItem(QStringLiteral("original.txt"), QStringLiteral("existing.txt"), directory));
    QVERIFY(!files.renameItem(QStringLiteral("original.txt"), QStringLiteral("Renamed folder"), directory));
    QVERIFY(!files.renameItem(QStringLiteral("original.txt"), QStringLiteral("../escape"), directory));
    QVERIFY(!files.renameItem(QStringLiteral("original.txt"), QStringLiteral(".."), directory));
    QVERIFY(!files.renameItem(QStringLiteral("original.txt"), QStringLiteral("renamed.txt"), directory + QStringLiteral("/Documents")));
    QVERIFY(QFile::link(original.fileName(), directory + QStringLiteral("/link.txt")));
    QVERIFY(!files.renameItem(QStringLiteral("link.txt"), QStringLiteral("renamed.txt"), directory));
    QVERIFY(files.renameItem(QStringLiteral("original.txt"), QStringLiteral("renamed.txt"), directory));
    QVERIFY(!QFileInfo::exists(original.fileName()));
    QFile renamed(directory + QStringLiteral("/renamed.txt"));
    QVERIFY(renamed.open(QIODevice::ReadOnly));
    QCOMPARE(renamed.readAll(), QByteArray("preserve contents"));
    QVERIFY(files.renameItem(QStringLiteral("renamed.txt"), QStringLiteral("renamed.txt"), directory));
    QVERIFY(!files.renameItem(QStringLiteral("missing.txt"), QStringLiteral("anything.txt"), directory));
    QVERIFY(!QFileInfo::exists(directory + QStringLiteral("/anything.txt")));
}

void FilesBackendTest::deletionCancellationAndStaleSelection()
{
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath();
    QVERIFY(files.prepareDeletion().isEmpty());
    QVERIFY(writeFile(root + "/a.txt", "keep A"));
    QVERIFY(writeFile(root + "/b.txt", "keep B"));
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.txt"));
    QString token = files.prepareDeletion();
    QVERIFY(!token.isEmpty());
    files.cancelDeletion();
    QVERIFY(!files.deleteSelection(token, root));
    QCOMPARE(readFile(root + "/a.txt"), QByteArray("keep A"));
    token = files.prepareDeletion();
    QVERIFY(selectItem(files, "b.txt"));
    QVERIFY(!files.deleteSelection(token, root));
    token = files.prepareDeletion();
    QVERIFY(!files.deleteSelection(token, root + "/Documents"));
    token = files.prepareDeletion();
    QVERIFY(QFile::rename(root + "/b.txt", root + "/saved-b.txt"));
    QVERIFY(writeFile(root + "/b.txt", "replacement"));
    QVERIFY(!files.deleteSelection(token, root));
    QCOMPARE(readFile(root + "/a.txt"), QByteArray("keep A"));
    QCOMPARE(readFile(root + "/b.txt"), QByteArray("replacement"));
    token = files.prepareDeletion();
    QVERIFY(files.deleteSelection(token, root));
    QVERIFY(!QFileInfo::exists(root + "/a.txt"));
    QVERIFY(!QFileInfo::exists(root + "/b.txt"));
    QCOMPARE(readFile(root + "/saved-b.txt"), QByteArray("keep B"));
    QVERIFY(!files.selectionMode());
    QVERIFY(!files.deleteSelection(token, root));
}

void FilesBackendTest::recursiveDeletionDoesNotFollowLinks()
{
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath(), outside = storage.path() + "/outside";
    QVERIFY(QDir().mkpath(outside));
    QVERIFY(writeFile(outside + "/keep.txt", "outside bytes"));
    QVERIFY(QDir().mkpath(root + "/Tree/.hidden/child"));
    QVERIFY(writeFile(root + "/Tree/.hidden/child/secret", "nested bytes"));
    QVERIFY(QFile::link(outside, root + "/Tree/link"));
    QVERIFY(QFile::link(outside + "/missing", root + "/Tree/broken"));
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "Tree"));
    const QString token = files.prepareDeletion();
    QVERIFY(files.deleteSelection(token, root));
    QVERIFY(!QFileInfo::exists(root + "/Tree"));
    QCOMPARE(readFile(outside + "/keep.txt"), QByteArray("outside bytes"));
    QVERIFY(!QFileInfo::exists(outside + "/missing"));
}

void FilesBackendTest::copyingAndMovingSelection()
{
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath(), outside = storage.path() + "/keep.txt";
    const QByteArray bytes(150000, '\x7f');
    QVERIFY(writeFile(root + "/a.bin", bytes));
    QVERIFY(QDir().mkpath(root + "/Tree/.hidden"));
    QVERIFY(writeFile(root + "/Tree/.hidden/nested", "nested bytes"));
    QVERIFY(writeFile(outside, "external"));
    QVERIFY(QFile::link(outside, root + "/Tree/link"));
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.bin")); QVERIFY(selectItem(files, "Tree"));
    QVERIFY(files.prepareTransfer("copy"));
    QCOMPARE(files.transferCount(), 2);
    QVERIFY(!files.selectionMode());
    QVERIFY(files.goToDirectory(root + "/Tree/.hidden"));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QVERIFY(!QFileInfo::exists(root + "/Tree/.hidden/Tree"));
    QVERIFY(writeFile(root + "/Documents/a.bin", "existing bytes"));
    QVERIFY(files.goToDirectory(root + "/Documents"));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QCOMPARE(readFile(root + "/Documents/a.bin"), QByteArray("existing bytes"));
    QVERIFY(!QFileInfo::exists(root + "/Documents/Tree"));
    QVERIFY(files.goToDirectory(root + "/Videos"));
    QVERIFY(files.transferSelection(files.currentPath()));
    QCOMPARE(readFile(root + "/Videos/a.bin"), bytes);
    QCOMPARE(readFile(root + "/a.bin"), bytes);
    QCOMPARE(readFile(root + "/Videos/Tree/.hidden/nested"), QByteArray("nested bytes"));
    QVERIFY(QFileInfo(root + "/Videos/Tree/link").isSymbolicLink());
    QCOMPARE(QFileInfo(root + "/Videos/Tree/link").symLinkTarget(), outside);
    QVERIFY(files.transferMode().isEmpty());
    files.goToRoot(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.bin")); QVERIFY(selectItem(files, "Tree"));
    QVERIFY(files.prepareTransfer("move"));
    QVERIFY(files.goToDirectory(root + "/Musics"));
    QVERIFY(files.transferSelection(files.currentPath()));
    QVERIFY(!QFileInfo::exists(root + "/a.bin")); QVERIFY(!QFileInfo::exists(root + "/Tree"));
    QCOMPARE(readFile(root + "/Musics/a.bin"), bytes);
    QCOMPARE(readFile(root + "/Musics/Tree/.hidden/nested"), QByteArray("nested bytes"));
    QCOMPARE(readFile(outside), QByteArray("external"));
    files.goToRoot(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "Documents")); QVERIFY(files.prepareTransfer("move"));
    files.cancelTransfer();
    QVERIFY(!files.transferSelection(root));
    QVERIFY(QFileInfo::exists(root + "/Documents"));
}

void FilesBackendTest::transferRejectsStaleSourceAndCleansFailedCopy()
{
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath();
    QVERIFY(writeFile(root + "/original", "original"));
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "original")); QVERIFY(files.prepareTransfer("move"));
    QVERIFY(QFile::rename(root + "/original", root + "/saved"));
    QVERIFY(writeFile(root + "/original", "replacement"));
    QVERIFY(files.goToDirectory(root + "/Documents"));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QCOMPARE(readFile(root + "/original"), QByteArray("replacement"));
    QVERIFY(!QFileInfo::exists(root + "/Documents/original"));
    files.cancelTransfer(); files.goToRoot();
    QVERIFY(QDir().mkpath(root + "/Tree"));
    QVERIFY(writeFile(root + "/Tree/a.txt", "keep"));
    QVERIFY(::mkfifo(QFile::encodeName(root + "/Tree/z.pipe").constData(), 0600) == 0);
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "Tree")); QVERIFY(files.prepareTransfer("copy"));
    QVERIFY(files.goToDirectory(root + "/Documents"));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QVERIFY(!QFileInfo::exists(root + "/Documents/Tree"));
    QCOMPARE(readFile(root + "/Tree/a.txt"), QByteArray("keep"));
    files.cancelTransfer(); files.goToRoot(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "original")); QVERIFY(files.prepareTransfer("copy"));
    QVERIFY(files.goToDirectory(root + "/Documents"));
    QVERIFY(QFile::link(root + "/missing", root + "/Documents/original"));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QVERIFY(QFileInfo(root + "/Documents/original").isSymbolicLink());
}

void FilesBackendTest::sharedFolderKeepsGroupAccess()
{
    ::umask(0077);
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath(), shared = root + "/Shared";
    QVERIFY(QDir().mkpath(shared + "/Existing"));
    QVERIFY(::chmod(QFile::encodeName(shared).constData(), 02770) == 0);
    QVERIFY(writeFile(root + "/a.txt", "a")); QVERIFY(writeFile(root + "/b.txt", "b"));
    QVERIFY(QDir().mkpath(root + "/Tree")); QVERIFY(writeFile(root + "/Tree/inner", "x"));
    QVERIFY(::chmod(QFile::encodeName(root + "/a.txt").constData(), 0600) == 0);
    QVERIFY(::chmod(QFile::encodeName(root + "/Tree").constData(), 0700) == 0);
    QVERIFY(::chmod(QFile::encodeName(root + "/Tree/inner").constData(), 0600) == 0);
    auto mode = [](const QString &path) { struct stat s{}; return ::stat(QFile::encodeName(path).constData(), &s) ? 0u : unsigned(s.st_mode & 07777); };
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.txt")); QVERIFY(selectItem(files, "Tree"));
    QVERIFY(files.prepareTransfer("copy")); QVERIFY(files.goToDirectory(shared));
    QVERIFY(files.transferSelection(files.currentPath()));
    QCOMPARE(mode(shared + "/a.txt"), 0660u);
    QCOMPARE(mode(shared + "/Tree"), 02770u);
    QCOMPARE(mode(shared + "/Tree/inner"), 0660u);
    QCOMPARE(mode(root + "/a.txt"), 0600u);
    files.goToRoot(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "b.txt")); QVERIFY(files.prepareTransfer("move"));
    QVERIFY(files.goToDirectory(shared)); QVERIFY(files.transferSelection(files.currentPath()));
    QCOMPARE(mode(shared + "/b.txt") & 0660u, 0660u);
    QVERIFY(files.goToDirectory(shared)); QVERIFY(files.createFolder("Made"));
    QCOMPARE(mode(shared + "/Made"), 02770u);
    QVERIFY(files.goToDirectory(root + "/Videos")); QVERIFY(files.createFolder("Plain"));
    QCOMPARE(mode(root + "/Videos/Plain") & 0070u, 0u);
}

void FilesBackendTest::externalFolderIsListedByItsProvider()
{
    QTemporaryDir storage;
    QVERIFY(storage.isValid());
    FilesBackend files(QStringLiteral("root"), storage.path() + QStringLiteral("/Data/Users"));
    const QString android = files.rootPath() + QStringLiteral("/AndroidData");
    QVERIFY(QDir().mkdir(android));
    bool available = true;
    bool working = true;
    QStringList asked;
    files.setExternalFolder(android, [&available] { return available; },
        [&](const QString &path, QVariantList *entries) {
            asked.append(path);
            if (!working) return false;
            if (path == android)
                entries->append(QVariantMap{{"name", "DCIM"}, {"folder", true}, {"size", 0}, {"modified", 5}});
            else
                for (const char *name : {"b.jpg", "a.jpg", ".hidden.jpg", "../escape"})
                    entries->append(QVariantMap{{"name", name}, {"folder", false}, {"size", 2000}, {"modified", 5}});
            return true;
        });
    const auto row = [&files](const QString &name) {
        for (int index = 0; index < files.rowCount(); ++index)
            if (files.data(files.index(index), FilesBackend::NameRole).toString() == name) return index;
        return -1;
    };
    files.goToRoot();
    const int home = row(QStringLiteral("AndroidData"));
    QVERIFY(home >= 0);
    QCOMPARE(files.data(files.index(home), FilesBackend::DetailRole).toString(), QStringLiteral("Android files"));
    QCOMPARE(files.entryPath(home), android);
    QVERIFY(asked.isEmpty());
    QVERIFY(files.goToDirectory(files.entryPath(home)));
    QCOMPARE(files.rowCount(), 1);
    QCOMPARE(files.entryPath(0), android + QStringLiteral("/DCIM"));
    QVERIFY(files.goToDirectory(files.entryPath(0)));
    QCOMPARE(files.rowCount(), 2);
    QCOMPARE(files.entryPath(0), android + QStringLiteral("/DCIM/a.jpg"));
    const int calls = asked.size();
    files.setSearchQuery(QStringLiteral("b."));
    QCOMPARE(files.rowCount(), 1);
    files.setSearchQuery({});
    files.setShowHidden(true);
    QCOMPARE(files.rowCount(), 3);
    files.setShowHidden(false);
    QCOMPARE(asked.size(), calls);
    QVERIFY(!files.goToDirectory(android + QStringLiteral("/..")));
    QVERIFY(files.up());
    QCOMPARE(files.currentPath(), android);
    working = false;
    QVERIFY(!files.goToDirectory(android + QStringLiteral("/DCIM")));
    QCOMPARE(files.currentPath(), android);
    working = true;
    QVERIFY(files.up());
    QCOMPARE(files.currentPath(), files.rootPath());
    QVERIFY(files.error().isEmpty());
    available = false;
    files.goToRoot();
    QCOMPARE(row(QStringLiteral("AndroidData")), -1);
    QVERIFY(!files.goToDirectory(android));
}

void FilesBackendTest::changesInOneFolderKeepTheOtherRows()
{
    QTemporaryDir storage;
    FilesBackend files(QStringLiteral("root"), storage.path() + QStringLiteral("/Users"));
    const auto names = [&files] {
        QStringList result;
        for (int row = 0; row < files.rowCount(); ++row)
            result << files.data(files.index(row), FilesBackend::NameRole).toString();
        return result;
    };
    QSignalSpy resets(&files, &QAbstractItemModel::modelReset);
    QSignalSpy inserted(&files, &QAbstractItemModel::rowsInserted);
    QSignalSpy removed(&files, &QAbstractItemModel::rowsRemoved);
    QSignalSpy moved(&files, &QAbstractItemModel::rowsMoved);
    QVERIFY(files.createFile(QStringLiteral("alpha.txt")));
    QVERIFY(files.createFile(QStringLiteral("zulu.txt")));
    QCOMPARE(inserted.count(), 2);
    QCOMPARE(names(), QStringList({"Documents", "Downloads", "Musics", "Videos", "alpha.txt", "zulu.txt"}));
    files.setSelectionMode(true);
    QVERIFY(selectItem(files, QStringLiteral("alpha.txt")));
    QVERIFY(files.renameItem(QStringLiteral("alpha.txt"), QStringLiteral("zzz.txt"), files.currentPath()));
    QCOMPARE(names(), QStringList({"Documents", "Downloads", "Musics", "Videos", "zulu.txt", "zzz.txt"}));
    QCOMPARE(inserted.count(), 3);
    QCOMPARE(removed.count(), 1);
    QVERIFY(files.createFile(QStringLiteral("zzzz.txt")));
    QVERIFY(writeFile(files.currentPath() + QStringLiteral("/zzzz.txt"), QByteArray(64, 'x')));
    files.refresh();
    files.setSortMode(FilesBackend::SizeSort);
    QCOMPARE(names().at(4), QStringLiteral("zzzz.txt"));
    QVERIFY(moved.count() > 0);
    QCOMPARE(resets.count(), 0);
    QVERIFY(files.goToDirectory(files.rootPath() + QStringLiteral("/Documents")));
    QCOMPARE(resets.count(), 1);
    QCOMPARE(files.rowCount(), 0);
}

QTEST_GUILESS_MAIN(FilesBackendTest)
void FilesBackendTest::movingAcrossMounts()
{
    const QString mount = qEnvironmentVariable("FILES_TEST_MOUNT");
    if (mount.isEmpty()) QSKIP("Set FILES_TEST_MOUNT to the AndroidData folder of a root with its own mount there.");
    FilesBackend files("root", QFileInfo(QFileInfo(mount).absolutePath()).absolutePath());
    const QString root = files.rootPath(), target = root + "/AndroidData";
    QCOMPARE(target, mount);
    struct stat home{}, other{};
    QVERIFY(!::stat(QFile::encodeName(root).constData(), &home));
    QVERIFY(!::stat(QFile::encodeName(target).constData(), &other));
    QVERIFY(home.st_dev != other.st_dev);
    QVERIFY(writeFile(root + "/moved.txt", "payload"));
    QVERIFY(QDir().mkpath(root + "/Folder/deeper"));
    QVERIFY(writeFile(root + "/Folder/deeper/inner.txt", "inside"));
    const struct timespec times[2] = {{1000000000, 0}, {1000000000, 0}};
    QVERIFY(!::utimensat(AT_FDCWD, QFile::encodeName(root + "/moved.txt").constData(), times, 0));

    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "moved.txt")); QVERIFY(selectItem(files, "Folder"));
    QVERIFY(files.prepareTransfer("move")); QVERIFY(files.goToDirectory(target));
    QVERIFY2(files.transferSelection(files.currentPath()), qPrintable(files.error()));
    QVERIFY(files.transferMode().isEmpty());
    QVERIFY(!QFileInfo::exists(root + "/moved.txt"));
    QVERIFY(!QFileInfo::exists(root + "/Folder"));
    QCOMPARE(readFile(target + "/moved.txt"), QByteArray("payload"));
    QCOMPARE(readFile(target + "/Folder/deeper/inner.txt"), QByteArray("inside"));
    QCOMPARE(QFileInfo(target + "/moved.txt").lastModified().toSecsSinceEpoch(), qint64(1000000000));

    QVERIFY(writeFile(root + "/moved.txt", "already here"));
    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "moved.txt")); QVERIFY(files.prepareTransfer("move"));
    QVERIFY(files.goToDirectory(target));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QCOMPARE(readFile(target + "/moved.txt"), QByteArray("payload"));
    QCOMPARE(readFile(root + "/moved.txt"), QByteArray("already here"));
    files.cancelTransfer();

    QVERIFY(QDir().mkpath(root + "/Unreadable"));
    QVERIFY(writeFile(root + "/Unreadable/kept.txt", "kept"));
    QVERIFY(!::mkfifo(QFile::encodeName(root + "/Unreadable/fifo").constData(), 0600));
    files.goToRoot(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "Unreadable")); QVERIFY(files.prepareTransfer("move"));
    QVERIFY(files.goToDirectory(target));
    QVERIFY(!files.transferSelection(files.currentPath()));
    QCOMPARE(readFile(root + "/Unreadable/kept.txt"), QByteArray("kept"));
    QVERIFY(!QFileInfo::exists(target + "/Unreadable"));
}

void FilesBackendTest::trashLifecycle()
{
    QTemporaryDir storage;
    FilesBackend files("root", storage.path() + "/Users");
    const QString root = files.rootPath();
    const QString trash = files.trashPath();
    QCOMPARE(trash, root + "/.local/share/Trash/files");
    QVERIFY(writeFile(root + "/a.txt", "first"));
    QVERIFY(QDir().mkpath(root + "/Dir"));
    QVERIFY(writeFile(root + "/Dir/inner.txt", "inside"));
    files.refresh();
    QVERIFY(files.trashAvailable());
    QVERIFY(!files.inTrash());
    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.txt"));
    QVERIFY(selectItem(files, "Dir"));
    QString token = files.prepareDeletion();
    QVERIFY(!files.trashSelection(token, root + "/Documents"));
    QVERIFY(QFileInfo::exists(root + "/a.txt"));
    QCOMPARE(files.selectedCount(), 2);
    token = files.prepareDeletion();
    QVERIFY(files.trashSelection(token, root));
    QVERIFY(!QFileInfo::exists(root + "/a.txt"));
    QVERIFY(!QFileInfo::exists(root + "/Dir"));
    QCOMPARE(readFile(trash + "/a.txt"), QByteArray("first"));
    QCOMPARE(readFile(trash + "/Dir/inner.txt"), QByteArray("inside"));
    QVERIFY(readFile(root + "/.local/share/Trash/info/a.txt.trashinfo").contains("Path=" + QFile::encodeName(root) + "/a.txt"));
    QVERIFY(readFile(root + "/.local/share/Trash/info/Dir.trashinfo").contains("DeletionDate="));

    QVERIFY(writeFile(root + "/a.txt", "second"));
    files.refresh(); files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.txt"));
    QVERIFY(files.trashSelection(files.prepareDeletion(), root));
    QCOMPARE(readFile(trash + "/a (2).txt"), QByteArray("second"));

    QVERIFY(writeFile(root + "/Documents/note.txt", "note"));
    files.goToDirectory(root + "/Documents");
    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "note.txt"));
    QVERIFY(files.trashSelection(files.prepareDeletion(), root + "/Documents"));
    QVERIFY(QDir(root + "/Documents").removeRecursively());

    QVERIFY(files.openTrash());
    QVERIFY(files.inTrash());
    QVERIFY(!files.trashAvailable());
    QCOMPARE(files.breadcrumb(), QStringLiteral("Trash"));
    QCOMPARE(files.rowCount(), 4);
    bool fromHome = false;
    for (int row = 0; row < files.rowCount(); ++row)
        if (files.data(files.index(row), FilesBackend::NameRole).toString() == "note.txt")
            fromHome = files.data(files.index(row), FilesBackend::DetailRole).toString().startsWith("From Home/Documents");
    QVERIFY(fromHome);

    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a.txt"));
    QVERIFY(selectItem(files, "note.txt"));
    QVERIFY(files.restoreSelection());
    QCOMPARE(readFile(root + "/a.txt"), QByteArray("first"));
    QCOMPARE(readFile(root + "/Documents/note.txt"), QByteArray("note"));
    QVERIFY(!QFileInfo::exists(root + "/.local/share/Trash/info/a.txt.trashinfo"));

    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a (2).txt"));
    QVERIFY(!files.restoreSelection());
    QVERIFY(files.error().contains("already exists"));
    QCOMPARE(readFile(root + "/a.txt"), QByteArray("first"));
    QCOMPARE(readFile(trash + "/a (2).txt"), QByteArray("second"));

    files.setSelectionMode(true);
    QVERIFY(selectItem(files, "a (2).txt"));
    QVERIFY(files.deleteSelection(files.prepareDeletion(), trash));
    QVERIFY(!QFileInfo::exists(trash + "/a (2).txt"));
    QVERIFY(!QFileInfo::exists(root + "/.local/share/Trash/info/a (2).txt.trashinfo"));

    QVERIFY(files.emptyTrash());
    QCOMPARE(files.rowCount(), 0);
    QVERIFY(QDir(root + "/.local/share/Trash/info").entryList(QDir::NoDotAndDotDot | QDir::AllEntries | QDir::Hidden).isEmpty());
    QCOMPARE(readFile(root + "/a.txt"), QByteArray("first"));
}

#include "FilesBackendTest.moc"
