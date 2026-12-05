#pragma once

#include "platform/platform_shortcuts.h"

#include <QKeySequence>
#include <QObject>
#include <QtQml/qqmlregistration.h>

namespace mvpview {

class FileShortcuts final : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON
    Q_PROPERTY(QVariantMap bindings READ bindings CONSTANT)

  public:
    [[nodiscard]] QVariantMap bindings() const { return fileShortcutBindings(); }

    Q_INVOKABLE QString label(const QStringList& sequences) const {
        QStringList labels;
        for (const QString& sequence : sequences) {
            const QString native = QKeySequence::fromString(sequence, QKeySequence::PortableText)
                                       .toString(QKeySequence::NativeText);
            if (!native.isEmpty() && !labels.contains(native)) labels.append(native);
        }
        return labels.join(QStringLiteral(" / "));
    }
};

} // namespace mvpview
