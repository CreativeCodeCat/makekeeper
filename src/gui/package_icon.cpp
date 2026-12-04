#include "package_icon.h"
#include "theme.h"
#include <QFile>
#include <QFileInfo>
#include <QTextStream>

namespace makekeeper {
namespace gui {

namespace {

constexpr int TILE_SIZE = 40;

// The Icon= value in a .desktop file's [Desktop Entry] section, or empty when there is none
QString icon_name_from(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return QString();
    }

    bool in_entry = false;
    QTextStream in(&file);
    while (!in.atEnd()) {
        QString line = in.readLine().trimmed();
        if (line.startsWith('[')) {
            in_entry = line == "[Desktop Entry]";
            continue;
        }
        if (in_entry && line.startsWith("Icon=")) {
            return line.mid(5).trimmed();
        }
    }
    return QString();
}

} // namespace

QIcon desktop_entry_icon(const std::vector<std::string>& files) {
    for (const std::string& file : files) {
        QString path = QString::fromStdString(file);
        if (!path.endsWith(".desktop") || !QFileInfo::exists(path)) {
            continue;
        }

        QString icon_name = icon_name_from(path);
        if (icon_name.isEmpty()) {
            continue;
        }

        // An absolute path is used as is; a name comes from the icon theme
        QIcon icon;
        if (QFileInfo(icon_name).isAbsolute()) {
            if (QFileInfo::exists(icon_name)) {
                icon = QIcon(icon_name);
            }
        } else {
            icon = QIcon::fromTheme(icon_name);
        }
        if (!icon.isNull()) {
            return icon;
        }
    }
    return QIcon();
}

QLabel* create_package_tile(const QString& name, const QIcon& icon, QWidget* parent) {
    QLabel* tile = new QLabel(parent);
    tile->setFixedSize(TILE_SIZE, TILE_SIZE);
    tile->setAlignment(Qt::AlignCenter);

    if (!icon.isNull()) {
        tile->setPixmap(icon.pixmap(TILE_SIZE, TILE_SIZE));
        return tile;
    }

    tile->setText(name.left(1).toUpper());
    tile->setStyleSheet(QString(
        "QLabel { background-color: %1; color: white; border-radius: 8px; font-size: 18px; font-weight: bold; }")
        .arg(theme::tile_color(name).name()));
    return tile;
}

} // namespace gui
} // namespace makekeeper
