#pragma once

#include <QJsonObject>

class QQuickWindow;

namespace mvpview {

QJsonObject collectRhiDiagnostics(QQuickWindow* window);

} // namespace mvpview
