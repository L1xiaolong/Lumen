#pragma once

#include <QStringList>
#include <QVariantMap>

namespace mvpview {

struct RenamePlan {
    QStringList sources;
    QStringList targets;
    QString error;

    [[nodiscard]] static RenamePlan build(const QStringList& paths, const QVariantMap& options);
    [[nodiscard]] QString validate() const;
    // Stage every source before publishing names, including cycles such as A ↔ B.
    [[nodiscard]] QString execute() const;
};

} // namespace mvpview
