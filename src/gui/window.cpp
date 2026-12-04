#include "window.h"
#include "../config.h"
#include "theme.h"
#include <QApplication>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QFrame>
#include <QIcon>
#include <QMouseEvent>
#include <QShortcut>
#include <QKeySequence>
#include <QPainter>
#include <QPalette>
#include <QStyle>
#include <functional>

namespace makekeeper {
namespace gui {

// One sidebar entry: an icon, a label, and an optional badge with a count
class NavItem : public QFrame {
public:
    NavItem(const QIcon& icon, const QString& text, const QString& tooltip, QWidget* parent, std::function<void()> on_click)
        : QFrame(parent), on_click_(std::move(on_click)) {
        setObjectName("navItem");
        setAttribute(Qt::WA_StyledBackground, true);
        setCursor(Qt::PointingHandCursor);
        setFixedHeight(36);
        setToolTip(tooltip);

        QHBoxLayout* layout = new QHBoxLayout(this);
        layout->setContentsMargins(12, 0, 10, 0);
        layout->setSpacing(10);

        icon_ = icon;
        icon_label_ = new QLabel(this);
        icon_label_->setFixedWidth(18);
        layout->addWidget(icon_label_);
        update_icon();

        text_label_ = new QLabel(text, this);
        layout->addWidget(text_label_, 1);

        badge_label_ = new QLabel(this);
        badge_label_->setVisible(false);
        layout->addWidget(badge_label_);

        // Clicks on the labels go to the item
        icon_label_->setAttribute(Qt::WA_TransparentForMouseEvents);
        text_label_->setAttribute(Qt::WA_TransparentForMouseEvents);
        badge_label_->setAttribute(Qt::WA_TransparentForMouseEvents);
    }

    void set_active(bool active) {
        setProperty("active", active);
        style()->unpolish(this);
        style()->polish(this);
        update_icon();
    }

    // An empty text hides the badge. A highlighted badge uses the warning colour
    void set_badge(const QString& text, bool highlighted) {
        badge_label_->setVisible(!text.isEmpty());
        badge_label_->setText(text);
        if (highlighted) {
            badge_label_->setStyleSheet(QString(
                "QLabel { background-color: %1; color: palette(window); border-radius: 9px; padding: 1px 7px; font-size: 11px; font-weight: 600; }")
                .arg(theme::warning_color().name()));
        } else {
            badge_label_->setStyleSheet("QLabel { background: transparent; font-size: 12px; }");
            theme::set_secondary(badge_label_);
        }
    }

protected:
    void mousePressEvent(QMouseEvent* event) override {
        QFrame::mousePressEvent(event);
        if (on_click_) {
            on_click_();
        }
    }

private:
    // Icons are drawn in the text colour, so they match the theme and stay readable on the
    // highlighted item
    void update_icon() {
        QColor color = palette().color(property("active").toBool() ? QPalette::HighlightedText : QPalette::WindowText);
        QPixmap pixmap = icon_.pixmap(18, 18);
        QPainter painter(&pixmap);
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(pixmap.rect(), color);
        painter.end();
        icon_label_->setPixmap(pixmap);
    }

    QIcon icon_;
    QLabel* icon_label_;
    QLabel* text_label_;
    QLabel* badge_label_;
    std::function<void()> on_click_;
};

namespace {

// The theme's symbolic icon, which is a single colour, so the sidebar can tint it. Falls back to
// the plain theme icon, then the Qt standard icon
QIcon nav_icon(const QWidget* widget, const char* theme_name, QStyle::StandardPixmap fallback) {
    QIcon icon = QIcon::fromTheme(QString(theme_name) + "-symbolic");
    if (icon.isNull()) {
        icon = QIcon::fromTheme(theme_name);
    }
    return icon.isNull() ? widget->style()->standardIcon(fallback) : icon;
}

} // namespace

MakekeeperWindow::MakekeeperWindow(QWidget* parent) : QMainWindow(parent) {
    setWindowTitle(QString("MakeKeeper | Package Manager %1").arg(config::VERSION));
    setFixedSize(1100, 650);

    // No palette or style is set here: the window follows the user's Qt 6 theme
    setup_ui();
}

MakekeeperWindow::~MakekeeperWindow() {
    // Qt deletes the child widgets, including the sidebar items
}

QWidget* MakekeeperWindow::create_sidebar() {
    QWidget* sidebar = new QWidget(this);
    sidebar->setFixedWidth(200);
    sidebar->setObjectName("sidebar");
    sidebar->setAttribute(Qt::WA_StyledBackground, true);
    sidebar->setStyleSheet(
        "QWidget#sidebar { background-color: palette(window); border-right: 1px solid palette(mid); }"
        "QFrame#navItem { background-color: transparent; border-radius: 8px; }"
        "QFrame#navItem:hover { background-color: palette(button); }"
        "QFrame#navItem[active=\"true\"] { background-color: palette(highlight); }"
        "QFrame#navItem QLabel { background-color: transparent; color: palette(window-text); font-size: 13px; }"
        "QFrame#navItem[active=\"true\"] QLabel { color: palette(highlighted-text); font-weight: bold; }"
    );

    QVBoxLayout* layout = new QVBoxLayout(sidebar);
    layout->setContentsMargins(12, 16, 12, 12);
    layout->setSpacing(4);

    // Logo, name and version
    QHBoxLayout* brand_layout = new QHBoxLayout();
    brand_layout->setContentsMargins(4, 0, 0, 14);
    brand_layout->setSpacing(10);
    QLabel* logo = new QLabel(sidebar);
    logo->setPixmap(QIcon::fromTheme("makekeeper").pixmap(32, 32));
    logo->setFixedSize(32, 32);
    brand_layout->addWidget(logo);

    QVBoxLayout* name_layout = new QVBoxLayout();
    name_layout->setSpacing(0);
    QLabel* name = new QLabel("MakeKeeper", sidebar);
    name->setStyleSheet("font-size: 15px; font-weight: bold; color: palette(window-text);");
    QLabel* version = new QLabel(QString("v%1").arg(config::VERSION), sidebar);
    version->setStyleSheet("font-size: 11px; color: white;");
    name_layout->addWidget(name);
    name_layout->addWidget(version);
    brand_layout->addLayout(name_layout);
    brand_layout->addStretch();
    layout->addLayout(brand_layout);

    // Pages, in the order the content stack holds them. Ctrl+1 to Ctrl+5 switch pages too
    struct Page { const char* icon; QStyle::StandardPixmap fallback; const char* text; };
    const Page pages[] = {
        {"go-home", QStyle::SP_DirHomeIcon, "Overview"},
        {"view-grid", QStyle::SP_FileDialogListView, "Library"},
        {"system-software-update", QStyle::SP_BrowserReload, "Updates"},
        {"view-list-details", QStyle::SP_FileDialogDetailedView, "Registry"},
    };
    for (int i = 0; i < 4; i++) {
        QString label = pages[i].text;
        nav_items_.push_back(new NavItem(nav_icon(sidebar, pages[i].icon, pages[i].fallback), label,
            QString("%1 (Ctrl+%2)").arg(label).arg(i + 1), sidebar, [this, i]() { on_nav_clicked(i); }));
        layout->addWidget(nav_items_.back());
    }

    layout->addStretch();

    // Settings sits at the bottom, as in AppGlider
    nav_items_.push_back(new NavItem(nav_icon(sidebar, "preferences-system", QStyle::SP_FileDialogContentsView), "Settings",
        "Settings (Ctrl+5)", sidebar, [this]() { on_nav_clicked(4); }));
    layout->addWidget(nav_items_.back());

    // Footer: what is installed, and when updates were last checked
    layout->addSpacing(10);
    installed_footer_ = new QLabel(sidebar);
    installed_footer_->setStyleSheet("font-size: 11px; padding-left: 4px;");
    theme::set_secondary(installed_footer_);
    checked_footer_ = new QLabel("Not checked yet", sidebar);
    checked_footer_->setStyleSheet("font-size: 11px; padding-left: 4px;");
    theme::set_secondary(checked_footer_);
    layout->addWidget(installed_footer_);
    layout->addWidget(checked_footer_);

    return sidebar;
}

void MakekeeperWindow::setup_ui() {
    QWidget* central_widget = new QWidget(this);
    setCentralWidget(central_widget);

    QHBoxLayout* main_layout = new QHBoxLayout(central_widget);
    main_layout->setContentsMargins(0, 0, 0, 0);
    main_layout->setSpacing(0);

    main_layout->addWidget(create_sidebar());

    // Main content area
    QWidget* main_content = new QWidget(this);
    QVBoxLayout* main_content_layout = new QVBoxLayout(main_content);
    main_content_layout->setContentsMargins(0, 0, 0, 0);
    main_content_layout->setSpacing(0);

    // Content stack
    content_stack_ = new QStackedWidget(this);
    content_stack_->addWidget(new views::OverviewView(this));
    library_view_ = new views::PackagesView(this);
    content_stack_->addWidget(library_view_);
    updates_view_ = new views::UpdatesView(this);
    content_stack_->addWidget(updates_view_);
    content_stack_->addWidget(new views::RegistryView(this));
    content_stack_->addWidget(new views::SettingsView(this));

    // The sidebar badges and footer follow the pages' counts
    QObject::connect(library_view_, &views::PackagesView::statsChanged, this, [this](int apps, int installed) {
        on_library_stats(apps, installed);
    });
    QObject::connect(updates_view_, &views::UpdatesView::statsChanged, this, [this](int updates, const QString& checked_at) {
        on_updates_stats(updates, checked_at);
    });
    // The Library loaded before the connections existed, so read its counts again. This reads
    // local files only; the Updates page doesn't check the network until it is opened
    library_view_->refresh();

    content_stack_->setCurrentIndex(0);
    nav_items_[0]->set_active(true);
    main_content_layout->addWidget(content_stack_);

    // Shortcuts for the five pages
    for (int i = 0; i < 5; i++) {
        QShortcut* shortcut = new QShortcut(QKeySequence(QString("Ctrl+%1").arg(i + 1)), this);
        QObject::connect(shortcut, &QShortcut::activated, this, [this, i]() { on_nav_clicked(i); });
    }

    // Status bar
    QFrame* status_bar = new QFrame(this);
    status_bar->setObjectName("statusBar");
    status_bar->setStyleSheet("QFrame#statusBar { background-color: palette(window); border-top: 1px solid palette(mid); }");
    QHBoxLayout* status_layout = new QHBoxLayout(status_bar);
    status_layout->setContentsMargins(15, 8, 15, 8);

    QLabel* status_icon = new QLabel("●", this);
    status_icon->setStyleSheet(QString("color: %1; font-size: 10px;").arg(theme::success_color().name()));
    status_layout->addWidget(status_icon);

    QLabel* status_label = new QLabel("Connected to registry", this);
    status_label->setStyleSheet("font-size: 11px;");
    theme::set_secondary(status_label);
    status_layout->addWidget(status_label);

    status_layout->addStretch();

    QLabel* version_label = new QLabel(config::VERSION, this);
    version_label->setStyleSheet("font-size: 10px; font-weight: 500;");
    theme::set_secondary(version_label);
    status_layout->addWidget(version_label);

    main_content_layout->addWidget(status_bar);
    main_layout->addWidget(main_content);
}

void MakekeeperWindow::on_nav_clicked(int index) {
    for (int i = 0; i < static_cast<int>(nav_items_.size()); i++) {
        nav_items_[i]->set_active(i == index);
    }

    // Switch view and refresh it
    content_stack_->setCurrentIndex(index);
    auto* view = qobject_cast<views::BaseView*>(content_stack_->widget(index));
    if (view) {
        view->refresh();
    }
}

void MakekeeperWindow::on_library_stats(int apps, int installed) {
    nav_items_[1]->set_badge(QString::number(apps), false);
    installed_footer_->setText(QString("%1 installed").arg(installed));
}

void MakekeeperWindow::on_updates_stats(int updates, const QString& checked_at) {
    nav_items_[2]->set_badge(updates > 0 ? QString::number(updates) : QString(), true);
    checked_footer_->setText(checked_at == "Not checked yet" ? checked_at : "Checked " + checked_at);
}

} // namespace gui
} // namespace makekeeper
