#include "qml/image_clipboard.h"

#include <QClipboard>
#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QPointer>

namespace mvpview {
namespace {

QString clipboardText(const char* source) {
    return QCoreApplication::translate("mvpview::BrowseController", source);
}

} // namespace

ImageClipboard::ImageClipboard(ImageLoader* loader, QObject* parent)
    : QObject(parent), loader_(loader) {
    connect(QGuiApplication::clipboard(), &QClipboard::dataChanged, this, [this] { ++revision_; });
}

void ImageClipboard::copyNames(const QStringList& paths, bool absolute) {
    QStringList text;
    for (const auto& path : paths) {
        if (path.isEmpty()) continue;
        const QFileInfo info(path);
        text.append(absolute ? QDir::toNativeSeparators(info.absoluteFilePath()) : info.fileName());
    }
    if (text.isEmpty()) return;
    QGuiApplication::clipboard()->setText(text.join(QLatin1Char('\n')));
    emit clipboardMessage(absolute ? clipboardText(QT_TRANSLATE_NOOP("mvpview::BrowseController", "Copied %1 path(s)")).arg(text.size())
                                   : clipboardText(QT_TRANSLATE_NOOP("mvpview::BrowseController", "Copied %1 name(s)")).arg(text.size()));
}

void ImageClipboard::copyImage(const QString& path, int frame) {
    if (path.isEmpty() || !QFileInfo(path).isFile()) return;
    handle_.cancel();
    const auto revision = ++revision_;
    DecodeRequest request{path, DecodePurpose::Full, {}, loader_->rawParameters(path), frame};
    request.requireDisplayImage = true;
    const QPointer<ImageClipboard> self(this);
    emit clipboardMessage(clipboardText(QT_TRANSLATE_NOOP("mvpview::BrowseController", "Preparing image…")));
    handle_ = loader_->request(revision, std::move(request), [self](quint64 id, const DecodeResult& result) {
        if (!self || id != self->revision_) return;
        const auto* image = result.frame ? result.frame->qImage() : nullptr;
        if (!image || image->isNull()) {
            emit self->clipboardMessage(result.error.isEmpty()
                ? clipboardText(QT_TRANSLATE_NOOP("mvpview::BrowseController", "Could not copy image.")) : result.error);
            return;
        }
        QGuiApplication::clipboard()->setImage(*image);
        emit self->clipboardMessage(clipboardText(QT_TRANSLATE_NOOP("mvpview::BrowseController", "Image copied")));
    }, RequestOptions{LoadCategory::Interactive, 0, QStringLiteral("clipboard")});
}

} // namespace mvpview
