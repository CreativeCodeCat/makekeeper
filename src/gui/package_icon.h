#ifndef MAKEKEEPER_GUI_PACKAGE_ICON_H
#define MAKEKEEPER_GUI_PACKAGE_ICON_H

#include <QIcon>
#include <QLabel>
#include <QString>
#include <string>
#include <vector>

namespace makekeeper {
namespace gui {

// The icon that an installed package's desktop entry names. Looks through the package's installed
// files for a .desktop file and resolves its Icon= key, either as a path or from the icon theme.
// Returns a null icon when the package installs no desktop entry with an icon
QIcon desktop_entry_icon(const std::vector<std::string>& files);

// A 40x40 tile for a package row: its desktop icon when it has one, otherwise a coloured letter
QLabel* create_package_tile(const QString& name, const QIcon& icon, QWidget* parent);

} // namespace gui
} // namespace makekeeper

#endif // MAKEKEEPER_GUI_PACKAGE_ICON_H
