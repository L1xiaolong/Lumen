#pragma once

#include <QStringList>

namespace mvpview {

class StandaloneViewer;
class ImageLoader;
class AppSettings;

QStringList createStandaloneViewerFixtures(const QString& directory);
int testStandaloneViewer(StandaloneViewer& viewer, const QStringList& fixtures, const QString& mode);
int testStandaloneViewerStandby(StandaloneViewer& viewer, ImageLoader& loader, AppSettings& settings,
                                const QStringList& fixtures);

} // namespace mvpview
