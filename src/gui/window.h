#ifndef MAKEKEEPER_GUI_WINDOW_H
#define MAKEKEEPER_GUI_WINDOW_H

#include <QMainWindow>
#include <QStackedWidget>
#include <vector>
#include "views/base.h"
#include "views/overview.h"
#include "views/packages.h"
#include "views/updates.h"
#include "views/registry.h"
#include "views/settings.h"

class QLabel;

namespace makekeeper {
namespace gui {

class NavItem;

class MakekeeperWindow : public QMainWindow {
public:
    MakekeeperWindow(QWidget* parent = nullptr);
    ~MakekeeperWindow();

private:
    void setup_ui();
    QWidget* create_sidebar();
    void on_nav_clicked(int index);
    void on_library_stats(int apps, int installed);
    void on_updates_stats(int updates, const QString& checked_at);

    QStackedWidget* content_stack_;
    std::vector<NavItem*> nav_items_;  // in the same order as the content stack
    views::PackagesView* library_view_;
    views::UpdatesView* updates_view_;
    QLabel* installed_footer_;
    QLabel* checked_footer_;
};

} // namespace gui
} // namespace makekeeper

#endif // MAKEKEEPER_GUI_WINDOW_H
