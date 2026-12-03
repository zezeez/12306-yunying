#include "core/config/data_paths.h"
#include "core/domain/data_types.h"
#include "core/domain/literals.h"

#include <QDebug>
#include <QDir>
#include <QStandardPaths>


QString getAppDataPath()
{
    QString dataPath = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir dir;

    if (!dir.exists(dataPath)) {
        if (!dir.mkpath(dataPath)) {
            qWarning() << "Could not create data directory:" << dataPath;
            dataPath = _("./data");
            if (!dir.exists(dataPath) && !dir.mkpath(dataPath)) {
                return ".";
            }
        }
    }
    return dataPath;
}

QString getAppCachePath()
{
    QString cachePath = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    QDir dir;

    if (!dir.exists(cachePath)) {
        if (!dir.mkpath(cachePath)) {
            qWarning() << "Could not create data directory:" << cachePath;
            cachePath = _("./cache");
            if (!dir.exists(cachePath) && !dir.mkpath(cachePath)) {
                return ".";
            }
        }
    }
    return cachePath;
}
