#include "browser/local_file_drop.h"

#include <QDir>
#include <QFileInfo>
#include <QMimeData>
#include <QSet>
#include <QUrl>

namespace mvpview {
namespace {

constexpr qsizetype kMaxPlainTextBytes = 32 * 1024;
constexpr int kMaxPlainTextLines = 64;
constexpr int kMaxConsecutiveNonPathLines = 8;
constexpr qsizetype kMaxPathLength = 1024;

void appendLocalUrl(const QUrl& url, QStringList* paths, QSet<QString>* seen) {
    if (!url.isLocalFile()) {
        return;
    }
    const QString path = QFileInfo(url.toLocalFile()).absoluteFilePath();
    if (!path.isEmpty() && !seen->contains(path)) {
        seen->insert(path);
        paths->append(path);
    }
}

void appendUriList(const QByteArray& encoded, QStringList* paths, QSet<QString>* seen) {
    for (const QByteArray& rawLine : encoded.split('\n')) {
        const QByteArray line = rawLine.trimmed();
        if (line.isEmpty() || line.startsWith('#')) {
            continue;
        }
        appendLocalUrl(QUrl::fromEncoded(line), paths, seen);
    }
}

bool isUncOrNetworkPath(QStringView line) {
    return line.startsWith(u"\\\\") || line.startsWith(u"//");
}

bool looksLikeAbsoluteLocalPath(QStringView line) {
    if (line.isEmpty() || line.size() > kMaxPathLength || isUncOrNetworkPath(line)) {
        return false;
    }
    for (const QChar ch : line) {
        if (ch.unicode() < 0x20) return false;
    }
#ifdef Q_OS_WIN
    if (line.size() >= 3 && line[0].isLetter() && line[1] == u':' &&
        (line[2] == u'\\' || line[2] == u'/')) {
        return true;
    }
    return false;
#else
    return line[0] == u'/';
#endif
}

} // namespace

QStringList localFileDropPaths(const QMimeData* mimeData) {
    QStringList paths;
    if (!mimeData) {
        return paths;
    }
    QSet<QString> seen;

    for (const QUrl& url : mimeData->urls()) {
        appendLocalUrl(url, &paths, &seen);
    }

    // QMimeData::urls() normally decodes text/uri-list. Reading the bytes as a fallback also
    // covers native platform drags whose converter exposes the MIME payload but not hasUrls().
    if (paths.isEmpty() && mimeData->hasFormat(QStringLiteral("text/uri-list"))) {
        appendUriList(mimeData->data(QStringLiteral("text/uri-list")), &paths, &seen);
    }

    // Some drag sources publish file URLs or absolute paths only as plain text. Never interpret
    // arbitrary relative text as a path: it would turn normal text drags into unexpected folder
    // navigation. Bound plain-text probing so pasting large code/log buffers never stalls UI.
    if (paths.isEmpty() && (mimeData->hasText() ||
                            mimeData->hasFormat(QStringLiteral("text/plain;charset=utf-8")))) {
        QString text;
        if (mimeData->hasText()) {
            text = mimeData->text();
        } else {
            const QByteArray utf8 = mimeData->data(QStringLiteral("text/plain;charset=utf-8"));
            if (utf8.size() <= kMaxPlainTextBytes) text = QString::fromUtf8(utf8);
        }
        if (!text.isEmpty() && text.size() <= kMaxPlainTextBytes) {
            const QStringView view(text);
            qsizetype pos = 0;
            int inspectedLines = 0;
            int nonPathStreak = 0;
            while (pos < view.size() && inspectedLines < kMaxPlainTextLines) {
                qsizetype nl = view.indexOf(u'\n', pos);
                if (nl < 0) nl = view.size();
                const QStringView line = view.mid(pos, nl - pos).trimmed();
                pos = nl + 1;
                if (line.isEmpty()) continue;
                ++inspectedLines;
                if (line.startsWith(u"file:", Qt::CaseInsensitive)) {
                    const qsizetype before = paths.size();
                    appendLocalUrl(QUrl(line.toString()), &paths, &seen);
                    nonPathStreak = paths.size() > before ? 0 : nonPathStreak + 1;
                    continue;
                }
                if (looksLikeAbsoluteLocalPath(line)) {
                    const QString lineStr = line.toString();
                    if (QDir::isAbsolutePath(lineStr) && QFileInfo::exists(lineStr)) {
                        const QString path = QFileInfo(lineStr).absoluteFilePath();
                        if (!seen.contains(path)) {
                            seen.insert(path);
                            paths.append(path);
                        }
                        nonPathStreak = 0;
                        continue;
                    }
                }
                if (++nonPathStreak >= kMaxConsecutiveNonPathLines && paths.isEmpty()) {
                    break;
                }
            }
        }
    }
    return paths;
}

} // namespace mvpview
