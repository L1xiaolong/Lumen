#pragma once

#include "platform/platform_shortcuts.h"

#include <QKeyEvent>
#include <QKeySequence>
#include <QPointer>
#include <QQuickWindow>
#include <QtQml/qqmlregistration.h>

#include <algorithm>

namespace mvpview {

class WindowTrashShortcut : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow* targetWindow READ targetWindow WRITE setTargetWindow NOTIFY targetWindowChanged)
    Q_PROPERTY(bool enabled MEMBER enabled_ NOTIFY enabledChanged)

  public:
    using QObject::QObject;

    [[nodiscard]] QQuickWindow* targetWindow() const { return window_.data(); }

    void setTargetWindow(QQuickWindow* window) {
        if (window_ == window) return;
        if (window_) window_->removeEventFilter(this);
        window_ = window;
        if (window_) window_->installEventFilter(this);
        emit targetWindowChanged();
    }

  signals:
    void targetWindowChanged();
    void enabledChanged();
    void activated();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!enabled_ || watched != window_ ||
            (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress))
            return false;

        // Window shortcuts can be blocked while a Qt Quick popup holds focus.
        static const QList<QKeySequence> sequences = [] {
            QList<QKeySequence> result;
            for (const QString& text : fileShortcutBindings().value(QStringLiteral("trash")).toStringList())
                result.append(QKeySequence::fromString(text, QKeySequence::PortableText));
            return result;
        }();
        const auto* key = static_cast<QKeyEvent*>(event);
        const QKeySequence pressed(key->keyCombination());
        if (std::find(sequences.cbegin(), sequences.cend(), pressed) == sequences.cend()) return false;

        event->accept();
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) emit activated();
        return true;
    }

  private:
    QPointer<QQuickWindow> window_;
    bool enabled_ = false;
};

} // namespace mvpview
