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
        sequencesDirty_ = true;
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
        const auto& activeSequences = resolvedSequences();
        const auto* key = static_cast<QKeyEvent*>(event);
        const QKeySequence pressed(key->keyCombination());
        if (std::find(activeSequences.cbegin(), activeSequences.cend(), pressed) == activeSequences.cend())
            return false;

        event->accept();
        if (event->type() == QEvent::KeyPress && !key->isAutoRepeat()) emit activated();
        return true;
    }

  private:
    const QList<QKeySequence>& resolvedSequences() const {
        if (sequences_.isEmpty()) {
            static const QList<QKeySequence> defaultTrash = [] {
                QList<QKeySequence> list;
                const QStringList texts =
                    fileShortcutBindings().value(QStringLiteral("trash")).toStringList();
                list.reserve(texts.size());
                for (const QString& text : texts)
                    list.append(QKeySequence::fromString(text, QKeySequence::PortableText));
                return list;
            }();
            return defaultTrash;
        }
        if (sequencesDirty_) {
            cachedSequences_.clear();
            cachedSequences_.reserve(sequences_.size());
            for (const QString& text : sequences_)
                cachedSequences_.append(QKeySequence::fromString(text, QKeySequence::PortableText));
            sequencesDirty_ = false;
        }
        return cachedSequences_;
    }

    QPointer<QQuickWindow> window_;
    bool enabled_ = false;
    QStringList sequences_;
    mutable QList<QKeySequence> cachedSequences_;
    mutable bool sequencesDirty_ = true;
};

} // namespace mvpview
