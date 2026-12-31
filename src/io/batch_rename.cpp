#include "io/batch_rename.h"
#include "core/platform_path.h"
#include "io/image_transformer.h"
#include "io/single_file_rename.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QSet>
#include <QUuid>

namespace mvpview {
namespace {
QString conflict(const QString& path) {
    return QCoreApplication::translate("FileOperations", "Name already in use: %1").arg(QFileInfo(path).fileName());
}
}

RenamePlan RenamePlan::build(const QStringList& paths, const QVariantMap& options) {
    RenamePlan plan;
    const QString find = options.value("find").toString();
    const QString replace = options.value("replace").toString();
    const QString prefix = options.value("prefix").toString();
    const QString suffix = options.value("suffix").toString();
    const bool number = options.value("number").toBool();
    const auto start = qBound(qint64{0}, options.value("start", 1).toLongLong(), qint64{999999999});
    const auto digits = qBound(1, options.value("digits", 3).toInt(), 9);
    for (qsizetype i = 0; i < paths.size(); ++i) {
        const QFileInfo source(paths.at(i));
        QString stem = source.fileName();
        const auto dot = stem.lastIndexOf('.');
        const QString extension = !source.isDir() && dot > 0 ? stem.mid(dot) : QString{};
        stem.chop(extension.size());
        if (!find.isEmpty()) stem.replace(find, replace);
        stem = prefix + stem + suffix;
        if (number) stem += QString::number(start + i).rightJustified(digits, '0');
        const auto name = stem + extension;
        const auto target = source.dir().filePath(name);
        if (plan.error.isEmpty()) {
            if (stem.trimmed().isEmpty() || name.contains('/') || name.contains('\\'))
                plan.error = QCoreApplication::translate("FileOperations", "Enter a valid filename.");
            else plan.error = SingleFileRename::validateName(name);
        }
        plan.sources.append(paths.at(i));
        plan.targets.append(target);
    }
    if (plan.error.isEmpty()) plan.error = plan.validate();
    return plan;
}

QString RenamePlan::validate() const {
    if (!error.isEmpty()) return error;
    if (sources.isEmpty() || sources.size() != targets.size())
        return QCoreApplication::translate("FileOperations", "Select items to rename.");
    const QString parent = PlatformPath::normalizeAbsolutePath(QFileInfo(sources.first()).absolutePath());
    QSet<QString> owned;
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
    QSet<QString> ownedCanonical;
#endif
    QSet<QString> reserved;
    for (qsizetype i = 0; i < sources.size(); ++i) {
        const QFileInfo source(sources[i]), target(targets[i]);
        const QString sourceKey = PlatformPath::canonicalKey(source.absoluteFilePath());
        if (!source.exists() || source.isSymLink() || source.isJunction() ||
            !PlatformPath::samePath(source.absolutePath(), parent) ||
            !PlatformPath::samePath(target.absolutePath(), parent) || owned.contains(sourceKey))
            return conflict(sources[i]);
        const QString invalid = SingleFileRename::validateName(target.fileName());
        if (!invalid.isEmpty()) return invalid;
        owned.insert(sourceKey);
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
        if (const QString canonical = source.canonicalFilePath(); !canonical.isEmpty()) {
            ownedCanonical.insert(PlatformPath::canonicalKey(canonical));
        }
#endif
        if (source.isFile()) {
            for (const auto& path : ImageTransformer::companionPaths(sources[i])) {
                const QFileInfo companion(path);
                if (companion.exists()) {
                    owned.insert(PlatformPath::canonicalKey(companion.absoluteFilePath()));
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
                    if (const QString canonical = companion.canonicalFilePath(); !canonical.isEmpty()) {
                        ownedCanonical.insert(PlatformPath::canonicalKey(canonical));
                    }
#endif
                }
            }
        }
    }
    const QSet<QString> existing = [&] {
        const auto names = QDir(parent).entryList(QDir::AllEntries | QDir::Hidden | QDir::System);
        QSet<QString> keys;
        keys.reserve(names.size());
        for (const QString& name : names) {
            keys.insert(PlatformPath::canonicalKey(QDir(parent).filePath(name)));
        }
        return keys;
    }();
    for (qsizetype i = 0; i < sources.size(); ++i) {
        QStringList destinations{targets[i]};
        if (QFileInfo(sources[i]).isFile()) destinations += ImageTransformer::companionPaths(targets[i]);
        for (const auto& path : destinations) {
            const QString key = PlatformPath::canonicalKey(QFileInfo(path).absoluteFilePath());
            if (reserved.contains(key)) {
                return conflict(path);
            }
            if (existing.contains(key) && !owned.contains(key)) {
                return conflict(path);
            }
#if defined(Q_OS_MACOS) || defined(Q_OS_WIN)
            // On case-insensitive APFS/NTFS volumes, a differently cased sibling can exist on disk
            // without matching the exact NFC key; check canonicalFilePath() against owned files.
            if (!owned.contains(key)) {
                const QFileInfo targetInfo(path);
                if (targetInfo.exists()) {
                    const QString targetCanonical = PlatformPath::canonicalKey(targetInfo.canonicalFilePath());
                    if (targetCanonical.isEmpty() || !ownedCanonical.contains(targetCanonical)) {
                        return conflict(path);
                    }
                }
            }
#endif
            reserved.insert(key);
        }
    }
    return {};
}

QString RenamePlan::execute() const {
    const auto invalid = validate();
    if (!invalid.isEmpty()) return invalid;
    const auto parent = QFileInfo(sources.first()).absolutePath();
    QVector<qsizetype> changed;
    for (qsizetype i = 0; i < sources.size(); ++i)
        if (sources[i] != targets[i]) changed.append(i);
    QStringList temporary;
    const auto base = QDir(parent).filePath(".lumen-batch-" + QUuid::createUuid().toString(QUuid::WithoutBraces));
    for (auto index : changed) temporary.append(base + "-" + QString::number(index));
    qsizetype staged = 0, published = 0;
    QString failure;
    for (; staged < changed.size(); ++staged)
        if (!SingleFileRename::execute(sources[changed[staged]], temporary[staged], &failure)) break;
    if (staged == changed.size()) {
        for (; published < changed.size(); ++published)
            if (!SingleFileRename::execute(temporary[published], targets[changed[published]], &failure)) break;
        if (published == changed.size()) return {};
    }
    QStringList stranded;
    while (published > 0) {
        --published;
        const auto& path = targets[changed[published]];
        if (!SingleFileRename::execute(path, temporary[published])) stranded.append(path);
    }
    while (staged > 0) {
        --staged;
        if (QFileInfo::exists(temporary[staged]) && !SingleFileRename::execute(temporary[staged], sources[changed[staged]]))
            stranded.append(temporary[staged]);
    }
    if (!stranded.isEmpty()) failure += "\n" + QCoreApplication::translate("FileOperations", "Check these files: %1").arg(stranded.join(", "));
    return failure;
}

} // namespace mvpview
