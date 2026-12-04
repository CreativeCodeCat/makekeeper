#ifndef MAKEKEEPER_GUI_VIEWS_PACKAGES_H
#define MAKEKEEPER_GUI_VIEWS_PACKAGES_H

#include "base.h"
#include <QLabel>
#include <QHash>
#include <QIcon>
#include <QLineEdit>
#include <QPushButton>
#include <QProcess>
#include <QScrollArea>
#include <QSet>
#include <QTextEdit>
#include <QVBoxLayout>
#include <vector>

namespace makekeeper {
namespace gui {
namespace views {

// The Library page: a searchable list of catalog packages, one row each, with a letter tile,
// status, and an install or uninstall button
class PackagesView : public BaseView {
    Q_OBJECT

public:
    PackagesView(QWidget* parent = nullptr);
    void refresh() override;

private:
    // One package from the catalog
    struct Entry {
        QString name;
        QString description;
        QString url;
        QString version;
    };

    void setup_ui();
    void load_packages();
    void rebuild_rows();
    QWidget* create_row(const Entry& entry, bool installed);
    void apply_filter();
    void update_count();
    QString url_for(const QString& name) const;
    void on_action_clicked(const QString& name, bool installed);
    void run_command(const QStringList& args);
    void log_to_terminal(const QString& message);

Q_SIGNALS:
    // Catalog size and how many of those are installed, for the sidebar
    void statsChanged(int apps, int installed);

private:
    QLabel* count_label_;
    QLineEdit* search_edit_;
    QPushButton* all_btn_;
    QPushButton* installed_btn_;
    QPushButton* refresh_btn_;
    QScrollArea* scroll_;
    QWidget* list_container_;
    QVBoxLayout* list_layout_;
    QTextEdit* terminal_panel_;

    std::vector<Entry> entries_;
    QHash<QString, QIcon> icons_by_name_;  // desktop icons of installed packages
    QSet<QString> installed_names_;
    bool installed_only_ = false;
    bool catalog_missing_ = false;

    QProcess* process_;
};

} // namespace views
} // namespace gui
} // namespace makekeeper

#endif // MAKEKEEPER_GUI_VIEWS_PACKAGES_H
