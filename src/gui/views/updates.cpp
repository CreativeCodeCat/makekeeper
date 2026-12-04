#include "updates.h"
#include "../theme.h"
#include "../../registry.h"
#include "../package_icon.h"
#include <QAction>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QFontDatabase>
#include <QFrame>
#include <QHBoxLayout>
#include <QMenu>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QSizePolicy>
#include <QStyle>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>

namespace makekeeper {
namespace gui {
namespace views {

namespace {

// Check again when the page is opened if the last check is older than this
constexpr qint64 CHECK_INTERVAL_SECONDS = 10 * 60;

// Give up on a repository that doesn't answer, for example a stalled connection
constexpr int CHECK_TIMEOUT_MS = 30 * 1000;

} // namespace

UpdatesView::UpdatesView(QWidget* parent)
    : BaseView(parent), pending_checks_(0), check_generation_(0), update_process_(nullptr) {
    setup_ui();
    // Don't touch the network at startup; the first check runs when the page is opened
    load_packages();
    render();
}

void UpdatesView::setup_ui() {
    QVBoxLayout* layout = new QVBoxLayout(this);
    layout->setContentsMargins(10, 10, 10, 10);
    layout->setSpacing(10);

    // Title and search, with a refresh icon that checks for updates
    QHBoxLayout* title_layout = new QHBoxLayout();
    QLabel* title = new QLabel("Updates", this);
    title->setStyleSheet("font-size: 24px; font-weight: bold; color: palette(window-text);");
    title_layout->addWidget(title);
    title_layout->addStretch();

    search_edit_ = new QLineEdit(this);
    search_edit_->setPlaceholderText("Search apps");
    search_edit_->setFixedWidth(260);
    search_edit_->setStyleSheet(
        "QLineEdit { background-color: palette(base); color: palette(text); border: 1px solid palette(mid); border-radius: 4px; padding: 8px 12px; font-size: 12px; }"
        "QLineEdit:focus { border: 1px solid palette(highlight); }"
    );
    QObject::connect(search_edit_, &QLineEdit::textChanged, this, [this]() { apply_filter(); });
    title_layout->addWidget(search_edit_);

    check_btn_ = new QPushButton(this);
    check_btn_->setIcon(style()->standardIcon(QStyle::SP_BrowserReload));
    check_btn_->setToolTip("Check for updates: ask each package's Git repository for its latest commit");
    check_btn_->setFixedSize(36, 36);
    check_btn_->setStyleSheet(theme::secondary_button_style());
    QObject::connect(check_btn_, &QPushButton::clicked, this, [this]() { check_for_updates(); });
    title_layout->addWidget(check_btn_);
    layout->addLayout(title_layout);

    // Banner: the update summary, with Update All when something is ready
    banner_frame_ = new QFrame(this);
    banner_frame_->setObjectName("updateBanner");
    banner_frame_->setStyleSheet("QFrame#updateBanner { border: 1px solid palette(mid); border-radius: 6px; background-color: palette(base); }");
    QHBoxLayout* banner_layout = new QHBoxLayout(banner_frame_);
    banner_layout->setContentsMargins(14, 8, 10, 8);
    banner_layout->setSpacing(10);

    summary_label_ = new QLabel(banner_frame_);
    summary_label_->setStyleSheet("font-size: 13px;");
    banner_layout->addWidget(summary_label_, 1);

    update_all_btn_ = new QPushButton("Update all", banner_frame_);
    update_all_btn_->setToolTip("Pull, rebuild and reinstall every package installed from Git");
    update_all_btn_->setStyleSheet(theme::primary_button_style());
    QObject::connect(update_all_btn_, &QPushButton::clicked, this, [this]() { run_update("*"); });
    banner_layout->addWidget(update_all_btn_);
    layout->addWidget(banner_frame_);

    // Package list, or a message when nothing is installed from Git
    content_stack_ = new QStackedWidget(this);

    scroll_ = new QScrollArea(content_stack_);
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setStyleSheet("QScrollArea { background-color: palette(base); border: 1px solid palette(mid); border-radius: 4px; }");

    list_container_ = new QWidget(scroll_);
    list_container_->setObjectName("updatesList");
    list_container_->setAttribute(Qt::WA_StyledBackground, true);
    list_container_->setStyleSheet("QWidget#updatesList { background-color: palette(base); }");
    list_layout_ = new QVBoxLayout(list_container_);
    list_layout_->setContentsMargins(0, 0, 0, 0);
    list_layout_->setSpacing(0);
    scroll_->setWidget(list_container_);
    content_stack_->addWidget(scroll_);

    QLabel* empty_label = new QLabel(
        "No packages installed from Git yet.\nInstall one from the Library page, and its updates will show up here.",
        content_stack_);
    empty_label->setAlignment(Qt::AlignCenter);
    empty_label->setStyleSheet("font-size: 13px;");
    theme::set_secondary(empty_label);
    content_stack_->addWidget(empty_label);

    layout->addWidget(content_stack_, 1);

    // Terminal logs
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

void UpdatesView::refresh() {
    if (update_process_) {
        return;
    }
    load_packages();
    if (needs_check()) {
        check_for_updates();
    } else {
        render();
    }
}

void UpdatesView::load_packages() {
    auto& registry = registry::Registry::instance();
    registry.load();

    packages_.clear();
    for (const auto& record : registry.list()) {
        // Only packages installed from Git can be checked for updates
        if (record.name.empty() || record.url.empty()) {
            continue;
        }

        Package package;
        package.name = QString::fromStdString(record.name);
        package.url = QString::fromStdString(record.url);
        package.installed_commit = QString::fromStdString(record.commit_hash);
        package.icon = desktop_entry_icon(record.files);
        package.latest_commit = latest_by_url_.value(package.url);
        package.error = error_by_url_.value(package.url);
        package.status = status_for(package);
        packages_.push_back(package);
    }
}

bool UpdatesView::needs_check() const {
    if (packages_.empty() || pending_checks_ > 0) {
        return false;
    }
    if (!last_checked_.isValid() || last_checked_.secsTo(QDateTime::currentDateTime()) > CHECK_INTERVAL_SECONDS) {
        return true;
    }
    // A package installed since the last check hasn't been looked up yet
    for (const auto& package : packages_) {
        if (!latest_by_url_.contains(package.url) && !error_by_url_.contains(package.url)) {
            return true;
        }
    }
    return false;
}

void UpdatesView::check_for_updates() {
    if (update_process_ || packages_.empty()) {
        return;
    }

    // Results from an earlier check that is still running are ignored
    check_generation_++;
    int generation = check_generation_;
    pending_checks_ = 0;
    checking_urls_.clear();

    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert("GIT_TERMINAL_PROMPT", "0");  // fail instead of waiting for a password

    for (auto& package : packages_) {
        package.status = Status::Checking;
        if (checking_urls_.contains(package.url)) {
            continue;  // two packages from the same repository need one check
        }
        checking_urls_.insert(package.url);
        pending_checks_++;

        QProcess* git = new QProcess(this);
        git->setProcessEnvironment(env);
        git->setStandardInputFile(QProcess::nullDevice());
        QString url = package.url;

        QObject::connect(git, &QProcess::finished, this, [this, git, url, generation](int exit_code, QProcess::ExitStatus exit_status) {
            // "git ls-remote <url> HEAD" prints "<commit>\tHEAD"
            QString commit = QString::fromUtf8(git->readAllStandardOutput()).section('\t', 0, 0).trimmed();
            QString error = QString::fromUtf8(git->readAllStandardError()).trimmed();
            git->deleteLater();
            if (generation != check_generation_) {
                return;
            }
            bool ok = exit_status == QProcess::NormalExit && exit_code == 0 && commit.size() == 40;
            if (exit_status == QProcess::CrashExit) {
                error = "The repository didn't answer in time.";
            }
            finish_check(url, ok ? commit : QString(), ok ? QString() : (error.isEmpty() ? "Couldn't reach the repository." : error));
        });

        QObject::connect(git, &QProcess::errorOccurred, this, [this, git, url, generation](QProcess::ProcessError error) {
            if (error != QProcess::FailedToStart) {
                return;
            }
            git->deleteLater();
            if (generation == check_generation_) {
                finish_check(url, QString(), "git is not installed.");
            }
        });

        QTimer::singleShot(CHECK_TIMEOUT_MS, git, [git]() { git->kill(); });
        git->start("git", {"ls-remote", url, "HEAD"});
    }

    render();
}

void UpdatesView::finish_check(const QString& url, const QString& latest_commit, const QString& error) {
    checking_urls_.remove(url);
    if (latest_commit.isEmpty()) {
        latest_by_url_.remove(url);
        error_by_url_.insert(url, error);
    } else {
        latest_by_url_.insert(url, latest_commit);
        error_by_url_.remove(url);
    }

    for (auto& package : packages_) {
        if (package.url == url) {
            package.latest_commit = latest_commit;
            package.error = error;
            package.status = status_for(package);
        }
    }

    pending_checks_--;
    if (pending_checks_ == 0) {
        last_checked_ = QDateTime::currentDateTime();
    }
    render();
}

UpdatesView::Status UpdatesView::status_for(const Package& package) const {
    if (checking_urls_.contains(package.url)) {
        return Status::Checking;
    }
    if (!package.error.isEmpty()) {
        return Status::Failed;
    }
    if (package.latest_commit.isEmpty()) {
        return Status::NotChecked;
    }
    if (package.installed_commit.isEmpty()) {
        return Status::Unknown;
    }
    return package.installed_commit == package.latest_commit ? Status::UpToDate : Status::UpdateAvailable;
}

void UpdatesView::render() {
    content_stack_->setCurrentIndex(packages_.empty() ? 1 : 0);
    bool running = update_process_ != nullptr;

    // Remove the old rows. deleteLater, because a row's Update button may be the one that called us
    while (QLayoutItem* item = list_layout_->takeAt(0)) {
        if (QWidget* widget = item->widget()) {
            widget->hide();
            widget->deleteLater();
        }
        delete item;
    }
    for (const Package& package : packages_) {
        list_layout_->addWidget(create_row(package, running));
    }
    list_layout_->addStretch();

    apply_filter();
    update_summary();
}

QWidget* UpdatesView::create_row(const Package& package, bool running) {
    bool updatable = package.status == Status::UpdateAvailable || package.status == Status::Unknown;
    bool updating = running && (updating_name_ == "*" || updating_name_ == package.name);

    QFrame* row = new QFrame(list_container_);
    row->setObjectName("libraryRow");
    row->setStyleSheet("QFrame#libraryRow { border-bottom: 1px solid palette(mid); }");
    // Filtering reads these, so the row needs no lookup table
    row->setProperty("pkg", package.name);
    row->setProperty("desc", package.url);

    QHBoxLayout* layout = new QHBoxLayout(row);
    layout->setContentsMargins(12, 10, 12, 10);
    layout->setSpacing(12);

    // The app's desktop icon when it installs one, otherwise a letter tile
    QLabel* tile = create_package_tile(package.name, package.icon, row);
    layout->addWidget(tile);

    // Name, and the repository without its scheme or .git suffix
    QString repo = package.url;
    repo.remove(QRegularExpression("^[a-z]+://")).remove(QRegularExpression("\\.git$"));

    QVBoxLayout* text_layout = new QVBoxLayout();
    text_layout->setSpacing(2);
    QLabel* name_label = new QLabel(package.name, row);
    name_label->setStyleSheet("color: palette(text); font-size: 13px; font-weight: bold;");
    QLabel* repo_label = new QLabel(repo, row);
    repo_label->setStyleSheet("font-size: 12px;");
    repo_label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    repo_label->setToolTip(package.url);
    theme::set_secondary(repo_label);
    text_layout->addWidget(name_label);
    text_layout->addWidget(repo_label);
    layout->addLayout(text_layout, 1);

    // Installed commit
    QLabel* commit_label = new QLabel(package.installed_commit.isEmpty() ? "unknown" : package.installed_commit.left(7), row);
    commit_label->setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
    commit_label->setFixedWidth(110);
    commit_label->setToolTip(package.installed_commit);
    layout->addWidget(commit_label);

    // Status pill, in the theme's success, warning or error colour
    QString status_text;
    QColor status_color;
    bool muted = false;
    if (updating) {
        status_text = "Updating…";
        muted = true;
    } else {
        switch (package.status) {
            case Status::NotChecked:
                status_text = "Not checked yet";
                muted = true;
                break;
            case Status::Checking:
                status_text = "Checking…";
                muted = true;
                break;
            case Status::UpToDate:
                status_text = "Up to date";
                status_color = theme::success_color();
                break;
            case Status::UpdateAvailable:
                status_text = "\u2191 " + package.latest_commit.left(7);
                status_color = theme::warning_color();
                break;
            case Status::Unknown:
                status_text = "Commit unknown";
                muted = true;
                break;
            case Status::Failed:
                status_text = "Couldn't check";
                status_color = theme::error_color();
                break;
        }
    }
    QLabel* status_label = new QLabel(status_text, row);
    status_label->setFixedWidth(150);
    status_label->setAlignment(Qt::AlignCenter);
    status_label->setToolTip(package.error);
    if (muted) {
        status_label->setStyleSheet(theme::pill_style(theme::color_name(QPalette::Mid)));
        theme::set_secondary(status_label);
    } else {
        status_label->setStyleSheet(theme::pill_style(status_color.name()));
    }
    layout->addWidget(status_label);

    // Update, enabled only for packages that have, or may have, something new
    QPushButton* button = new QPushButton("Update", row);
    button->setFixedWidth(100);
    button->setStyleSheet(updatable ? theme::primary_button_style() : theme::secondary_button_style());
    button->setEnabled(updatable && !running);
    QString name = package.name;
    QObject::connect(button, &QPushButton::clicked, this, [this, name]() { run_update(name); });
    layout->addWidget(button);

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
    QString url = package.url;
    repo_action->setEnabled(!url.isEmpty());
    QObject::connect(repo_action, &QAction::triggered, this, [url]() {
        QDesktopServices::openUrl(QUrl(url));
    });
    more->setMenu(menu);
    layout->addWidget(more);

    return row;
}

void UpdatesView::apply_filter() {
    const QString query = search_edit_->text();
    for (int i = 0; i < list_layout_->count(); ++i) {
        QWidget* row = list_layout_->itemAt(i)->widget();
        if (!row) {
            continue;  // the stretch at the end
        }
        bool matches = row->property("pkg").toString().contains(query, Qt::CaseInsensitive)
            || row->property("desc").toString().contains(query, Qt::CaseInsensitive);
        row->setVisible(matches);
    }
}

void UpdatesView::update_summary() {
    bool running = update_process_ != nullptr;
    int updates = 0;
    int failed = 0;
    for (const auto& package : packages_) {
        if (package.status == Status::UpdateAvailable || package.status == Status::Unknown) {
            updates++;
        } else if (package.status == Status::Failed) {
            failed++;
        }
    }
    int total = static_cast<int>(packages_.size());

    QString summary;
    if (running) {
        summary = updating_name_ == "*" ? "Updating all packages…" : "Updating " + updating_name_ + "…";
    } else if (packages_.empty()) {
        summary = "No packages installed from Git";
    } else if (pending_checks_ > 0) {
        summary = QString("Checking %1 %2 for updates…").arg(total).arg(total == 1 ? "package" : "packages");
    } else if (!last_checked_.isValid()) {
        summary = "Not checked yet";
    } else {
        if (updates > 0) {
            summary = QString("%1 %2 available").arg(updates).arg(updates == 1 ? "update" : "updates");
        } else if (failed == total) {
            summary = "Couldn't check for updates";
        } else {
            summary = "Everything is up to date";
        }
        if (failed > 0 && failed < total) {
            summary += QString(" · %1 couldn't be checked").arg(failed);
        }
        summary += " · Checked at " + last_checked_.toString("HH:mm");
    }
    summary_label_->setText(summary);
    emit statsChanged(updates, last_checked_.isValid() ? last_checked_.toString("HH:mm") : QString("Not checked yet"));

    check_btn_->setEnabled(!running && pending_checks_ == 0 && !packages_.empty());
    update_all_btn_->setEnabled(!running && updates > 0);
}

void UpdatesView::log_to_terminal(const QString& message) {
    terminal_panel_->append("> " + message);
}

void UpdatesView::run_update(const QString& name) {
    if (update_process_) {
        return;
    }

    // "*" updates everything: 'makekeeper update' with no package name
    QStringList args = {"update"};
    if (name != "*") {
        args << name;
    }

    updating_name_ = name;
    update_process_ = new QProcess(this);
    update_process_->setProcessChannelMode(QProcess::MergedChannels);
    update_process_->setStandardInputFile(QProcess::nullDevice());

    QObject::connect(update_process_, &QProcess::readyReadStandardOutput, this, [this]() {
        terminal_panel_->append(QString::fromUtf8(update_process_->readAllStandardOutput()).trimmed());
    });

    auto finish = [this]() {
        update_process_->deleteLater();
        update_process_ = nullptr;
        updating_name_.clear();
        // The registry now has the new installed commits; the latest commits are still known
        load_packages();
        render();
    };

    QObject::connect(update_process_, &QProcess::finished, this, [this, finish](int exit_code, QProcess::ExitStatus exit_status) {
        if (exit_status == QProcess::CrashExit) {
            log_to_terminal("Command crashed");
        } else if (exit_code == 0) {
            log_to_terminal("Command completed successfully");
        } else {
            log_to_terminal("Command failed with exit code: " + QString::number(exit_code));
        }
        finish();
    });

    QObject::connect(update_process_, &QProcess::errorOccurred, this, [this, finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            log_to_terminal("Failed to start makekeeper");
            finish();
        }
    });

    // Run as the user; makekeeper asks for root through makekeeper-helper only for the steps that need it
    log_to_terminal("Running: makekeeper " + args.join(' '));
    update_process_->start(QCoreApplication::applicationFilePath(), args);
    render();
}

} // namespace views
} // namespace gui
} // namespace makekeeper
