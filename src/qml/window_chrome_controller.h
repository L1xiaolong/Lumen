#pragma once

#include <QAbstractNativeEventFilter>
#include <QObject>
#include <QPointer>
#include <QWindow>
#include <QtQml/qqmlregistration.h>

namespace mvpview {

// QML paints the caption of a frameless window. Native hit targets
// preserve Windows snap/drag gestures without mixing two caption click handlers.
class WindowChromeController : public QObject, public QAbstractNativeEventFilter {
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Managed by C++")
    Q_PROPERTY(bool supported READ supported CONSTANT)
    Q_PROPERTY(Qt::WindowFlags customWindowFlags READ customWindowFlags CONSTANT)
    Q_PROPERTY(qreal captionButtonsWidth READ captionButtonsWidth NOTIFY metricsChanged)
    Q_PROPERTY(int hoveredCaptionButton READ hoveredCaptionButton NOTIFY captionStateChanged)
    Q_PROPERTY(int pressedCaptionButton READ pressedCaptionButton NOTIFY captionStateChanged)
    Q_PROPERTY(bool captionButtonsEnabled READ captionButtonsEnabled WRITE setCaptionButtonsEnabled NOTIFY captionButtonsEnabledChanged)
    Q_PROPERTY(bool modalActive READ modalActive WRITE setModalActive NOTIFY modalActiveChanged)
public:
    explicit WindowChromeController(QObject* parent = nullptr);
    ~WindowChromeController() override;
    bool supported() const;
    Qt::WindowFlags customWindowFlags() const;
    qreal captionButtonsWidth() const;
    int hoveredCaptionButton() const { return hoveredButton_; }
    int pressedCaptionButton() const { return pressedButton_; }
    bool captionButtonsEnabled() const { return captionButtonsEnabled_; }
    void setCaptionButtonsEnabled(bool enabled);
    bool modalActive() const { return modalActive_; }
    void setModalActive(bool active);
    Q_INVOKABLE void activateCaptionButton(int index);
    void attach(QWindow* window);
    void setSuspended(bool suspended);
    bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;
signals:
    void aboutToChangeWindowState();
    void metricsChanged();
    void captionStateChanged();
    void captionButtonsEnabledChanged();
    void modalActiveChanged();
    void mousePressed(const QPointF& position);
protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
private:
    QPointer<QWindow> window_;
    quintptr nativeHandle_ = 0;
    bool suspended_ = false;
    bool captionButtonsEnabled_ = true;
    bool modalActive_ = false;
    int hoveredButton_ = -1;
    int pressedButton_ = -1;
    void setCaptionState(int hovered, int pressed);
};

} // namespace mvpview
