#include "io/single_file_rename.h"

#include "core/platform_path.h"
#include "io/image_transformer.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QUuid>

namespace mvpview {
namespace {

QString portableFileNameError(const QString& fileName) {
    if (fileName.isEmpty() || fileName == QStringLiteral(".") ||
        fileName == QStringLiteral("..")) {
        return QCoreApplication::translate("FileOperations", "The filename is empty or reserved. Enter another name.");
    }
    if (fileName.toUtf8().size() > PlatformPath::kMaximumPortableFileNameUtf8Bytes ||
        fileName.endsWith(QLatin1Char('.')) ||
        fileName.endsWith(QLatin1Char(' '))) {
        return QCoreApplication::translate("FileOperations", "The filename is too long or ends with a dot or space. Shorten it and remove trailing dots and spaces.");
    }
    static const QString invalidCharacters = QStringLiteral("<>:\"/\\|?*");
    for (const QChar character : fileName) {
        if (character.unicode() < 0x20 || invalidCharacters.contains(character)) {
            return QCoreApplication::translate("FileOperations", "The filename contains an invalid character. Remove reserved punctuation and control characters.");
        }
    }
    static const QRegularExpression reserved(
        QStringLiteral("^(CON|PRN|AUX|NUL|COM[1-9]|LPT[1-9])(?:\\..*)?$"),
        QRegularExpression::CaseInsensitiveOption);
    return reserved.match(fileName).hasMatch()
               ? QCoreApplication::translate("FileOperations", "The filename is reserved on Windows. Use another name.")
               : QString{};
}

void setError(QString* destination, const QString& message) {
    if (destination) {
        *destination = message;
    }
}

} // namespace

QString SingleFileRename::validateName(const QString& name) { return portableFileNameError(name); }

QString SingleFileRename::resolveName(const QFileInfo& source, const QString& requestedName,
                                       QString& error) {
    QString name = requestedName.trimmed();
    if (name.isEmpty()) {
        error = QCoreApplication::translate("FileOperations", "Enter a name.");
        return {};
    }
    if (name.contains(QLatin1Char('/')) || name.contains(QLatin1Char('\\')) ||
        name == QStringLiteral(".") || name == QStringLiteral("..")) {
        error = QCoreApplication::translate("FileOperations", "The name contains unsupported characters. Use another name and try again.");
        return {};
    }

    const QString suffix = source.suffix();
    if (source.isFile() && !suffix.isEmpty() &&
        source.fileName().lastIndexOf(QLatin1Char('.')) > 0 &&
        name.lastIndexOf(QLatin1Char('.')) <= 0) {
        name += QLatin1Char('.') + suffix;
    }
    error.clear();
    return name;
}

bool SingleFileRename::execute(const QString& sourcePath, const QString& destinationPath,
                               QString* error) {
    const QFileInfo source(sourcePath);
    const QFileInfo destination(destinationPath);
    if (!source.exists() || source.isSymLink() || source.isJunction() ||
        (!source.isFile() && !source.isDir())) {
        setError(error, QCoreApplication::translate("FileOperations", "The source item no longer exists. Refresh the folder and select it again."));
        return false;
    }
    if (!PlatformPath::samePath(source.absolutePath(), destination.absolutePath())) {
        setError(error, QCoreApplication::translate("FileOperations", "Rename cannot move a file to another folder. Enter only a filename."));
        return false;
    }
    if (const QString nameError = portableFileNameError(destination.fileName());
        !nameError.isEmpty()) {
        setError(error, nameError);
        return false;
    }
    // Use a sibling intermediate name on case-insensitive volumes. The second
    // rename still refuses collisions (including distinct case-sensitive peers).
    if (source.fileName() != destination.fileName() &&
        source.fileName().compare(destination.fileName(), Qt::CaseInsensitive) == 0 &&
        destination.exists() && !destination.isSymLink() && !source.isSymLink()) {
        if (source.dir().entryList(QDir::AllEntries | QDir::Hidden | QDir::System)
                .contains(destination.fileName(), Qt::CaseSensitive)) {
            setError(error, QCoreApplication::translate("FileOperations", "An item with that name already exists. Use another name."));
            return false;
        }
        const QString temp = source.dir().filePath(QStringLiteral(".lumen-rename-") +
            QUuid::createUuid().toString(QUuid::WithoutBraces));
        if (!execute(sourcePath, temp, error)) return false;
        if (execute(temp, destinationPath, error)) return true;
        if (!execute(temp, sourcePath))
            setError(error, QCoreApplication::translate("FileOperations", "The original item is still at %1.").arg(temp));
        return false;
    }
    if (destination.exists() || destination.isSymLink()) {
        setError(error, QCoreApplication::translate("FileOperations", "An item with that name already exists. Use another name."));
        return false;
    }

    QVector<QPair<QString, QString>> auxiliaryFiles;
    if (source.isFile()) {
        const auto sourceCompanions = ImageTransformer::companionPaths(sourcePath);
        const auto destinationCompanions = ImageTransformer::companionPaths(destinationPath);
        for (qsizetype i = 0; i < sourceCompanions.size(); ++i)
            auxiliaryFiles.append({sourceCompanions.at(i), destinationCompanions.at(i)});
    }
    for (const auto& [sourceAuxiliary, destinationAuxiliary] : auxiliaryFiles) {
        const QFileInfo destinationInfo(destinationAuxiliary);
        if (QFileInfo::exists(sourceAuxiliary) && (destinationInfo.exists() || destinationInfo.isSymLink())) {
            setError(error, QCoreApplication::translate("FileOperations", "A parameter file or restore backup with that name already exists. Use another name."));
            return false;
        }
    }
    const bool renamed = source.isDir() ? QDir().rename(sourcePath, destinationPath)
                                        : QFile::rename(sourcePath, destinationPath);
    if (!renamed) {
        setError(error, QCoreApplication::translate("FileOperations", "Could not rename the item. Use another name and try again."));
        return false;
    }
    QVector<QPair<QString, QString>> moved;
    for (const auto& [sourceAuxiliary, destinationAuxiliary] : auxiliaryFiles) {
        if (!QFileInfo::exists(sourceAuxiliary)) continue;
        if (!QFile::rename(sourceAuxiliary, destinationAuxiliary)) {
            for (auto iterator = moved.crbegin(); iterator != moved.crend(); ++iterator)
                QFile::rename(iterator->second, iterator->first);
            if (!QFile::rename(destinationPath, sourcePath)) {
                setError(error, QCoreApplication::translate("FileOperations", "The sidecar rename failed and the image filename could not be restored"));
            } else {
                setError(error, QCoreApplication::translate("FileOperations", "The sidecar rename failed; the image filename was restored"));
            }
            return false;
        }
        moved.append({sourceAuxiliary, destinationAuxiliary});
    }
    if (error) {
        error->clear();
    }
    return true;
}

} // namespace mvpview
