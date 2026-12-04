#include "packages.h"
#include "../theme.h"
#include "../../config.h"
#include "../../registry.h"
#include "../../utils.h"
#include "../package_icon.h"
#include <algorithm>
#include <QAction>
#include <QButtonGroup>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFile>
#include <QFrame>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QSettings>
#include <QSizePolicy>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace makekeeper {
namespace gui {
namespace views {


PackagesView::PackagesView(QWidget* parent) : BaseView(parent), process_(nullptr) {
    setup_ui();
    load_packages();
}

void PackagesView::refresh() {
    load_packages();
}

void PackagesView::setup_ui() {
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    // Title and count
    QHBoxLayout* title_layout = new QHBoxLayout();
    QLabel* title = new QLabel("Library", this);
    title->setStyleSheet("font-size: 24px; font-weight: bold; color: palette(window-text);");
    title_layout->addWidget(title);
    title_layout->addStretch();
    count_label_ = new QLabel(this);
    count_label_->setStyleSheet("font-size: 12px;");
    theme::set_secondary(count_label_);
    title_layout->addWidget(count_label_);
    layout->addLayout(title_layout);

    // Search, All / Installed filter, and reload
    QHBoxLayout* toolbar = new QHBoxLayout();
    toolbar->setSpacing(10);

    search_edit_ = new QLineEdit(this);
    search_edit_->setPlaceholderText("Search apps");
    search_edit_->setStyleSheet(
        "QLineEdit { background-color: palette(base); color: palette(text); border: 1px solid palette(mid); border-radius: 4px; padding: 8px 12px; font-size: 12px; }"
        "QLineEdit:focus { border: 1px solid palette(highlight); }"
    );
    QObject::connect(search_edit_, &QLineEdit::textChanged, this, [this]() { apply_filter(); });
    toolbar->addWidget(search_edit_, 1);

    const QString segment_style =
        "QPushButton { background-color: palette(base); color: palette(text); border: 1px solid palette(mid); padding: 7px 14px; font-size: 12px; }"
        "QPushButton:hover { background-color: palette(button); }"
        "QPushButton:checked { background-color: palette(highlight); color: palette(highlighted-text); border: 1px solid palette(highlight); }";

    all_btn_ = new QPushButton("All", this);
    installed_btn_ = new QPushButton("Installed", this);
    QButtonGroup* filter_group = new QButtonGroup(this);
    filter_group->setExclusive(true);
    for (QPushButton* button : {all_btn_, installed_btn_}) {
        button->setCheckable(true);
        button->setFocusPolicy(Qt::NoFocus);
        button->setStyleSheet(segment_style);
        filter_group->addButton(button);
        toolbar->addWidget(button);
    }
    all_btn_->setChecked(true);
    all_btn_->setStyleSheet(segment_style + "QPushButton { border-top-right-radius: 0px; border-bottom-right-radius: 0px; }");
    installed_btn_->setStyleSheet(segment_style + "QPushButton { border-top-left-radius: 0px; border-bottom-left-radius: 0px; }");
    QObject::connect(all_btn_, &QPushButton::clicked, this, [this]() { installed_only_ = false; apply_filter(); });
    QObject::connect(installed_btn_, &QPushButton::clicked, this, [this]() { installed_only_ = true; apply_filter(); });

    refresh_btn_ = new QPushButton("Reload", this);
    refresh_btn_->setToolTip("Reload the list from the package catalog and registry");
    refresh_btn_->setStyleSheet(theme::secondary_button_style());
    QObject::connect(refresh_btn_, &QPushButton::clicked, this, [this]() { load_packages(); });
    toolbar->addWidget(refresh_btn_);

    layout->addLayout(toolbar);

    // Package list
    scroll_ = new QScrollArea(this);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setStyleSheet("QScrollArea { background-color: palette(base); border: 1px solid palette(mid); border-radius: 4px; }");

    list_container_ = new QWidget(scroll_);
    list_container_->setObjectName("libraryList");
    list_container_->setAttribute(Qt::WA_StyledBackground, true);
    list_container_->setStyleSheet("QWidget#libraryList { background-color: palette(base); }");
    list_layout_ = new QVBoxLayout(list_container_);
    list_layout_->setContentsMargins(0, 0, 0, 0);
    list_layout_->setSpacing(0);
    scroll_->setWidget(list_container_);
    layout->addWidget(scroll_, 1);

    // Terminal logs (bottom)
    QFrame* terminal_frame = new QFrame(this);
    terminal_frame->setMaximumHeight(140);
    terminal_frame->setStyleSheet("QFrame { background-color: palette(base); border: 1px solid palette(mid); border-radius: 4px; }");

    QVBoxLayout* terminal_frame_layout = new QVBoxLayout(terminal_frame);
    terminal_frame_layout->setContentsMargins(0, 0, 0, 0);

    terminal_panel_ = new QTextEdit(this);
    terminal_panel_->setReadOnly(true);
    terminal_panel_->setFrameStyle(QFrame::NoFrame);
    terminal_panel_->setStyleSheet(
        "QTextEdit { background-color: palette(base); color: palette(text); font-family: 'Consolas', 'Monospace'; font-size: 11px; border: none; padding: 10px; outline: none; }"
        "QTextEdit:hover { border: none; }"
        "QTextEdit:focus { border: none; }"
    );
    terminal_panel_->setText("Terminal Logs\n---------\n> MakeKeeper Terminal Ready\n");

    terminal_frame_layout->addWidget(terminal_panel_);
    layout->addWidget(terminal_frame);
}

void PackagesView::load_packages() {
    // Installed packages from the registry
    auto& registry = registry::Registry::instance();
    registry.load();

    installed_names_.clear();
    icons_by_name_.clear();
    for (const auto& record : registry.list()) {
        installed_names_.insert(QString::fromStdString(record.name));
        icons_by_name_.insert(QString::fromStdString(record.name), desktop_entry_icon(record.files));
    }

    // Catalog entries
    entries_.clear();
    QFile file(config::CACHE_FILE);
    catalog_missing_ = !file.open(QIODevice::ReadOnly);
    if (!catalog_missing_) {
        QJsonDocument doc = QJsonDocument::fromJson(file.readAll());
        file.close();

        QJsonArray packages = doc.object()["packages"].toArray();
        for (const QJsonValue& value : packages) {
            QJsonObject obj = value.toObject();
            Entry entry;
            entry.name = obj["name"].toString();
            entry.description = obj["description"].toString();
            entry.url = obj["url"].toString();
            entry.version = obj["latest_version"].toString();
            if (!entry.name.isEmpty()) {
                entries_.push_back(entry);
            }
        }
    }

    std::sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) {
        return a.name.toLower() < b.name.toLower();
    });

    search_edit_->setPlaceholderText(QString("Search %1 apps").arg(entries_.size()));
    rebuild_rows();
}

void PackagesView::rebuild_rows() {
    // Remove the old rows, then add one per package
    while (QLayoutItem* item = list_layout_->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    for (const Entry& entry : entries_) {
        list_layout_->addWidget(create_row(entry, installed_names_.contains(entry.name)));
    }
    list_layout_->addStretch();

    apply_filter();
}

QWidget* PackagesView::create_row(const Entry& entry, bool installed) {
    QFrame* row = new QFrame(list_container_);
    row->setObjectName("libraryRow");
    row->setStyleSheet("QFrame#libraryRow { border-bottom: 1px solid palette(mid); }");
    // Filtering reads these, so the row needs no lookup table
    row->setProperty("pkg", entry.name);
    row->setProperty("desc", entry.description);
    row->setProperty("installed", installed);

    QHBoxLayout* layout = new QHBoxLayout(row);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(12);

    // The app's desktop icon when it installs one, otherwise a letter tile
    QLabel* tile = create_package_tile(entry.name, icons_by_name_.value(entry.name), row);
    layout->addWidget(tile);

    // Name and description
    QVBoxLayout* text_layout = new QVBoxLayout();
    text_layout->setSpacing(2);
    QLabel* name_label = new QLabel(entry.name, row);
    name_label->setStyleSheet("color: palette(text); font-size: 13px; font-weight: bold;");
    QLabel* description_label = new QLabel(entry.description.isEmpty() ? "No description" : entry.description, row);
    description_label->setStyleSheet("font-size: 12px;");
    description_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    theme::set_secondary(description_label);
    text_layout->addWidget(name_label);
    text_layout->addWidget(description_label);
    layout->addLayout(text_layout, 1);

    // Latest version from the catalog
    QLabel* version_label = new QLabel(entry.version.isEmpty() ? QStringLiteral("—") : entry.version, row);
    version_label->setFixedWidth(110);
    version_label->setStyleSheet("font-size: 12px;");
    layout->addWidget(version_label);

    // Status pill
    QLabel* status_label = new QLabel(installed ? "✓ Installed" : "Not installed", row);
    status_label->setFixedWidth(120);
    status_label->setAlignment(Qt::AlignCenter);
    if (installed) {
        status_label->setStyleSheet(theme::pill_style(theme::success_color().name()));
    } else {
        status_label->setStyleSheet(theme::pill_style(theme::color_name(QPalette::Mid)));
        theme::set_secondary(status_label);
    }
    layout->addWidget(status_label);

    // Install or uninstall. Both are disabled while a command is running
    QPushButton* action = new QPushButton(installed ? "Uninstall" : "Install", row);
    action->setFixedWidth(100);
    action->setStyleSheet(installed ? theme::secondary_button_style() : theme::primary_button_style());
    action->setEnabled(process_ == nullptr);
    QString name = entry.name;
    QObject::connect(action, &QPushButton::clicked, this, [this, name, installed]() {
        on_action_clicked(name, installed);
    });
    layout->addWidget(action);

    // More actions
    QToolButton* more = new QToolButton(row);
    more->setText(QStringLiteral("⋯"));
    more->setToolTip("More");
    more->setPopupMode(QToolButton::InstantPopup);
    more->setStyleSheet(
        "QToolButton { border: none; font-size: 16px; padding: 2px 8px; }"
        "QToolButton::menu-indicator { image: none; width: 0px; }"
        "QToolButton:hover { background-color: palette(button); border-radius: 4px; }"
    );
    QMenu* menu = new QMenu(more);
    QAction* repo_action = menu->addAction("Open Repository");
    QString url = entry.url;
    repo_action->setEnabled(!url.isEmpty());
    QObject::connect(repo_action, &QAction::triggered, this, [url]() {
        QDesktopServices::openUrl(QUrl(url));
    });
    more->setMenu(menu);
    more->setEnabled(process_ == nullptr);
    layout->addWidget(more);

    return row;
}

void PackagesView::apply_filter() {
    const QString query = search_edit_->text();
    for (int i = 0; i < list_layout_->count(); ++i) {
        QWidget* row = list_layout_->itemAt(i)->widget();
        if (!row) {
            continue;  // the stretch at the end
        }
        bool installed = row->property("installed").toBool();
        bool matches_text = row->property("pkg").toString().contains(query, Qt::CaseInsensitive)
            || row->property("desc").toString().contains(query, Qt::CaseInsensitive);
        row->setVisible(matches_text && (!installed_only_ || installed));
    }
    update_count();
}

void PackagesView::update_count() {
    if (catalog_missing_) {
        count_label_->setText("No package catalog yet. Run 'makekeeper sync' first.");
        return;
    }
    count_label_->setText(QString("%1 installed  ·  %2 apps").arg(installed_names_.size()).arg(entries_.size()));
    emit statsChanged(static_cast<int>(entries_.size()), installed_names_.size());
}

QString PackagesView::url_for(const QString& name) const {
    for (const Entry& entry : entries_) {
        if (entry.name == name) {
            return entry.url;
        }
    }
    return QString();
}

void PackagesView::on_action_clicked(const QString& name, bool installed) {
    if (process_) {
        return;
    }

    if (installed) {
        auto answer = QMessageBox::question(this, "Uninstall " + name,
            QString("Uninstall %1? This runs its uninstall step and removes the files MakeKeeper tracked for it.").arg(name));
        if (answer == QMessageBox::Yes) {
            run_command({"uninstall", name, "--yes"});
        }
        return;
    }

    // Respect the "Confirm before installing packages" setting. The GUI asks here, so it runs the
    // command with --yes (the CLI's own prompt needs a terminal)
    QSettings settings(QString::fromStdString(utils::user_config_dir()) + "/settings.conf", QSettings::IniFormat);
    if (settings.value("confirm_install", true).toBool()) {
        auto answer = QMessageBox::question(this, "Install " + name,
            QString("Install %1 from %2?\n\nIts build will run with root privileges, so only install software you trust.")
                .arg(name, url_for(name)));
        if (answer != QMessageBox::Yes) {
            return;
        }
    }
    run_command({"install", name, "--yes"});
}

void PackagesView::log_to_terminal(const QString& message) {
    terminal_panel_->append("> " + message);
}

void PackagesView::run_command(const QStringList& args) {
    process_ = new QProcess(this);
    process_->setProcessChannelMode(QProcess::MergedChannels);

    // Lock the rows while the command runs; load_packages() re-enables them when it finishes
    for (QPushButton* button : list_container_->findChildren<QPushButton*>()) {
        button->setEnabled(false);
    }
    for (QToolButton* button : list_container_->findChildren<QToolButton*>()) {
        button->setEnabled(false);
    }

    QObject::connect(process_, &QProcess::readyReadStandardOutput, this, [this]() {
        terminal_panel_->append(QString::fromUtf8(process_->readAllStandardOutput()).trimmed());
    });

    auto finish = [this]() {
        process_->deleteLater();
        process_ = nullptr;
        load_packages();
    };

    QObject::connect(process_, &QProcess::finished, this, [this, finish](int exit_code, QProcess::ExitStatus exit_status) {
        if (exit_status == QProcess::CrashExit) {
            log_to_terminal("Command crashed");
        } else if (exit_code == 0) {
            log_to_terminal("Command completed successfully");
        } else {
            log_to_terminal("Command failed with exit code: " + QString::number(exit_code));
        }
        finish();
    });

    QObject::connect(process_, &QProcess::errorOccurred, this, [this, finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            log_to_terminal("Failed to start makekeeper");
            finish();
        }
    });

    // Run as the user; makekeeper asks for root through makekeeper-helper only for the steps that need it
    log_to_terminal("Running: makekeeper " + args.join(' '));
    process_->start(QCoreApplication::applicationFilePath(), args);
}

} // namespace views
} // namespace gui
} // namespace makekeeper
