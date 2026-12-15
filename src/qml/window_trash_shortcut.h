#pragma once

#include "platform/platform_shortcuts.h"

#include <QKeyEvent>
#include <QKeySequence>
#include <QPointer>
#include <QQuickWindow>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

#include <algorithm>

namespace mvpview {

class WindowTrashShortcut : public QObject {
    Q_OBJECT
    QML_ELEMENT
    Q_PROPERTY(QQuickWindow* targetWindow READ targetWindow WRITE setTargetWindow NOTIFY targetWindowChanged)
    Q_PROPERTY(bool enabled MEMBER enabled_ NOTIFY enabledChanged)
    // Optional override for the handled sequences; empty keeps the configured Trash bindings.
    Q_PROPERTY(QStringList sequences READ sequences WRITE setSequences NOTIFY sequencesChanged)

  public:
    using QObject::QObject;

    [[nodiscard]] QQuickWindow* targetWindow() const { return window_.data(); }
    [[nodiscard]] QStringList sequences() const { return sequences_; }

    void setSequences(const QStringList& sequences) {
        if (sequences_ == sequences) return;
        sequences_ = sequences;
        emit sequencesChanged();
    }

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
    void sequencesChanged();
    void activated();

  protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (!enabled_ || watched != window_ ||
            (event->type() != QEvent::ShortcutOverride && event->type() != QEvent::KeyPress))
            return false;

        // Window shortcuts can be blocked while a Qt Quick popup holds focus.
        QList<QKeySequence> activeSequences;
        const QStringList texts = sequences_.isEmpty()
            ? fileShortcutBindings().value(QStringLiteral("trash")).toStringList()
            : sequences_;
        for (const QString& text : texts)
            activeSequences.append(QKeySequence::fromString(text, QKeySequence::PortableText));
        const auto* key = static_cast<QKeyEvent*>(event);
        const QKeySequence pressed(key->keyCombination());
        if (std::find(activeSequences.cbegin(), activeSequences.cend(), pressed) == activeSequences.cend())
            return false;

        event->accept();
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) emit activated();
        return true;
    }

  private:
    QPointer<QQuickWindow> window_;
    bool enabled_ = false;
    QStringList sequences_;
};

} // namespace mvpview
