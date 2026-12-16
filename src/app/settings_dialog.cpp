#include "settings_dialog.hpp"

#include "app.hpp"
#include "effect_options.hpp"
#include "shader_editor.hpp"

#include <captionfx/version.hpp>

#include <filesystem>

#include <QCheckBox>
#include <QDesktopServices>
#include <QUrl>
#include <QColorDialog>
#include <QComboBox>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QDialogButtonBox>
#include <QFileSystemWatcher>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QImage>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QPlainTextEdit>
#include <QProgressBar>
#include <QPushButton>
#include <QSlider>
#include <QDoubleSpinBox>
#include <QSpinBox>
#include <QTabWidget>
#include <QTableWidget>
#include <QVBoxLayout>
#include <QFrame>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QScreen>
#include <QStyleOptionButton>
#include <QStyle>

namespace captionfx {
namespace {

QString qs(std::string_view s) { return QString::fromUtf8(s.data(), static_cast<int>(s.size())); }

void fill_catalog_list(QListWidget* list, std::span<const EffectInfo> catalog) {
  const QSignalBlocker block(list);
  list->clear();
  for (const auto& info : catalog) {
    auto* item = new QListWidgetItem(qs(info.name), list);
    item->setData(Qt::UserRole, qs(info.id));
  }
}

QListWidget* make_catalog_list() {
  auto* list = new QListWidget;
  list->setMinimumWidth(150);
  return list;
}

void select_id(QListWidget* list, const std::string& id) {
  for (int i = 0; i < list->count(); ++i)
    if (list->item(i)->data(Qt::UserRole).toString().toStdString() == id) list->setCurrentRow(i);
}

std::string selected_id(QListWidget* list, const std::string& fallback) {
  auto* item = list->currentItem();
  return item ? item->data(Qt::UserRole).toString().toStdString() : fallback;
}



QSlider* make_slider(int lo, int hi) {
  auto* s = new QSlider(Qt::Horizontal);
  s->setRange(lo, hi);
  return s;
}

constexpr int kSliderWidth = 260;  ///< Sliders and wide fields, so they do not span the whole dialog.

/// Greys a label out a little (secondary information).
void dim(QLabel* label) {
  QPalette p = label->palette();
  // Active and inactive only: disabled keeps the style's own (fainter) colour, so a hint
  // fades with the setting it explains.
  for (auto group : {QPalette::Active, QPalette::Inactive})
    p.setColor(group, QPalette::WindowText, p.color(group, QPalette::PlaceholderText));
  label->setPalette(p);
}

/// A short explanation under a setting: wrapped, slightly smaller and dimmed.
QLabel* hint(const QString& text) {
  auto* label = new QLabel(text);
  label->setWordWrap(true);
  QFont f = label->font();
  f.setPointSizeF(f.pointSizeF() * 0.92);
  label->setFont(f);
  dim(label);
  return label;
}

/// A checkbox with its explanation underneath, indented to line up with its text.
QWidget* check_with_hint(QCheckBox* check, const QString& text) {
  auto* w = new QWidget;
  auto* v = new QVBoxLayout(w);
  v->setContentsMargins(0, 0, 0, 0);
  v->setSpacing(2);
  v->addWidget(check);
  auto* h = hint(text);
  QStyleOptionButton opt;
  opt.initFrom(check);
  h->setContentsMargins(check->style()->subElementRect(QStyle::SE_CheckBoxContents, &opt, check).left(), 0, 0, 0);
  v->addWidget(h);
  return w;
}

/// Form layout used by every section: labels right-aligned, fields at their natural width.
QFormLayout* section_form() {
  auto* f = new QFormLayout;
  f->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
  f->setFormAlignment(Qt::AlignLeft | Qt::AlignTop);  // macOS's default centres the form
  f->setFieldGrowthPolicy(QFormLayout::FieldsStayAtSizeHint);
  f->setRowWrapPolicy(QFormLayout::DontWrapRows);
  f->setHorizontalSpacing(12);
  f->setVerticalSpacing(8);
  return f;
}

QGroupBox* section(const QString& title, QLayout* content) {
  auto* box = new QGroupBox(title);
  content->setContentsMargins(12, 8, 12, 10);
  box->setLayout(content);
  return box;
}

/// Widgets side by side, left-aligned.
QWidget* hbox(std::initializer_list<QWidget*> widgets) {
  auto* w = new QWidget;
  auto* h = new QHBoxLayout(w);
  h->setContentsMargins(0, 0, 0, 0);
  h->setSpacing(8);
  for (QWidget* x : widgets) h->addWidget(x);
  h->addStretch(1);
  return w;
}

/// A tab page of sections, scrolling if the window is small.
QWidget* scroll_page(std::initializer_list<QWidget*> sections) {
  auto* inner = new QWidget;
  auto* v = new QVBoxLayout(inner);
  v->setContentsMargins(12, 12, 12, 12);
  v->setSpacing(12);
  for (QWidget* s : sections) v->addWidget(s);
  v->addStretch(1);
  auto* scroll = new QScrollArea;
  scroll->setWidget(inner);
  scroll->setWidgetResizable(true);
  scroll->setFrameShape(QFrame::NoFrame);
  scroll->viewport()->setAutoFillBackground(false);  // macOS fills it white
  inner->setAutoFillBackground(false);
  return scroll;
}

}  // namespace

// ---------------------------------------------------------------------------

PreviewWidget::PreviewWidget(App& app, QWidget* parent) : QWidget(parent), app_(app) {
  setMinimumHeight(64);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  engine_.set_text_renderer(app_.controller().text());
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
  timer_.start(16);
}

void PreviewWidget::set_settings(const EffectSettings& settings, float opacity) {
  if (!settings.shader.empty() && !shader_tried_) {
    shader_tried_ = true;
    std::string error;
    shader_ = make_shader_renderer(&error);
    engine_.set_shader_renderer(shader_.get());
  }
  engine_.configure(settings);
  opacity_ = opacity;
}

void PreviewWidget::paintEvent(QPaintEvent*) {
  QPainter p(this);
  const qreal dpr = devicePixelRatioF();
  // Mock window: a title bar on top of a client area.
  const int bar_h = 36;
  const QRect bar(8, 8, width() - 16, bar_h);
  p.fillRect(bar.adjusted(0, 0, 0, height() - bar_h - 16), QColor(40, 42, 54));
  p.fillRect(bar, QColor(60, 63, 80));
  p.setPen(QColor(220, 220, 220));
  p.drawText(bar, Qt::AlignCenter, tr("Window Title - Preview"));

  const AudioFrame audio = app_.controller().audio();
  time_ += timer_.interval() / 1000.0;
  const Config& config = app_.config();
  const TitlePick pick = picker_.pick(config.title_source, app_.controller().current_track(), "Window Title - Preview",
                                      time_, config.song_title_seconds, config.song_title_after_pause);
  const bool animate = animate_title_change(shown_, pick);
  shown_ = pick;
  const std::string& title = pick.text;
  FrameContext ctx;
  ctx.animate_title = animate;
  ctx.time = time_;
  ctx.dt = static_cast<float>(timer_.interval()) / 1000.0f;
  ctx.width = static_cast<int>(bar.width() * dpr);
  ctx.height = static_cast<int>(bar.height() * dpr);
  ctx.scale = static_cast<float>(dpr);
  ctx.audio = &audio;
  ctx.title = title;
  ctx.accent = app_.controller().accent();
  const Surface& frame = engine_.render(ctx);
  pixels_.resize(static_cast<size_t>(frame.width()) * frame.height());
  frame.to_argb32(pixels_, opacity_);
  QImage image(reinterpret_cast<const uchar*>(pixels_.data()), frame.width(), frame.height(),
               frame.width() * 4, QImage::Format_ARGB32_Premultiplied);
  image.setDevicePixelRatio(dpr);
  p.drawImage(bar.topLeft(), image);
}

// ---------------------------------------------------------------------------

SettingsDialog::SettingsDialog(App& app, QWidget* parent) : QDialog(parent), app_(app) {
  setWindowTitle(tr("CaptionFX Settings"));
  setWindowIcon(app_icon());
  setAttribute(Qt::WA_DeleteOnClose);

  auto* tabs = new QTabWidget;
  tabs_ = tabs;
  // The effect files can change outside CaptionFX (the effects folder is one click away):
  // watch the folders, and re-check whenever the dialog or the Effect tab is shown.
  effects_watcher_ = new QFileSystemWatcher(this);
  library_timer_.setSingleShot(true);
  library_timer_.setInterval(300);
  connect(&library_timer_, &QTimer::timeout, this, &SettingsDialog::refresh_library);
  connect(effects_watcher_, &QFileSystemWatcher::directoryChanged, this, [this] { library_timer_.start(); });
  connect(effects_watcher_, &QFileSystemWatcher::fileChanged, this, [this] { library_timer_.start(); });
  connect(tabs, &QTabWidget::currentChanged, this, [this](int index) {
    if (index == 0) refresh_library();
  });
  tabs->addTab(build_effect_tab(), tr("Effect"));
  tabs->addTab(build_displays_tab(), tr("Displays"));
  tabs->addTab(build_general_tab(), tr("General"));
  tabs->addTab(build_title_tab(), tr("Title"));
  tabs->addTab(build_audio_tab(), tr("Audio"));
  tabs->addTab(build_windows_tab(), tr("Windows"));
  tabs->addTab(build_about_tab(), tr("About"));

  auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
  connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::close);

  auto* layout = new QVBoxLayout(this);
  layout->addWidget(tabs);
  layout->addWidget(buttons);

  for (QPushButton* b : findChildren<QPushButton*>()) {
    b->setAutoDefault(false);
    b->setDefault(false);
  }

  load_from_config();
  connect(&app_, &App::config_changed, this, &SettingsDialog::load_from_config);
  connect(&status_timer_, &QTimer::timeout, this, &SettingsDialog::refresh_status);
  status_timer_.start(100);
  resize(760, 600);
}

namespace {
const QString kClassicId = QStringLiteral("__titletoy__");
}  // namespace

QWidget* SettingsDialog::build_effect_tab() {
  auto* page = new QWidget;

  // Left: every effect, with the Title Toy originals at the end.
  effects_ = new QListWidget;
  effects_->setMinimumWidth(190);
  effects_->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Expanding);
  connect(effects_, &QListWidget::currentRowChanged, this, &SettingsDialog::commit);

  // Right: what the selected effect is and its options.
  effect_title_ = new QLabel;
  QFont title_font = effect_title_->font();
  title_font.setBold(true);
  title_font.setPointSizeF(title_font.pointSizeF() * 1.2);
  effect_title_->setFont(title_font);
  library_desc_ = new QLabel;
  library_desc_->setWordWrap(true);
  library_desc_->setEnabled(false);  // muted text
  options_ = new EffectOptionsPanel;
  connect(options_, &EffectOptionsPanel::option_changed, this, &SettingsDialog::set_option);

  // Title Toy keeps its original three lists.
  colors_ = make_catalog_list();
  fade_ = make_catalog_list();
  draw_ = make_catalog_list();
  fill_effect_lists();
  auto* classic_page = new QWidget;
  auto* lists = new QHBoxLayout(classic_page);
  lists->setContentsMargins(0, 0, 0, 0);
  for (auto [title, list] : {std::pair{tr("Colors"), colors_}, std::pair{tr("Fade"), fade_},
                             std::pair{tr("Draw"), draw_}}) {
    auto* column = new QVBoxLayout;
    column->addWidget(new QLabel(title));
    column->addWidget(list);
    lists->addLayout(column);
    list->setMinimumWidth(120);
    connect(list, &QListWidget::currentRowChanged, this, &SettingsDialog::commit);
  }

  auto* options_scroll = new QScrollArea;
  options_scroll->setWidget(options_);
  options_scroll->setWidgetResizable(true);
  options_scroll->setFrameShape(QFrame::NoFrame);
  // On the page's own background (macOS fills a scroll area's viewport white).
  options_scroll->viewport()->setAutoFillBackground(false);
  options_->setAutoFillBackground(false);
  details_ = new QStackedWidget;
  details_->addWidget(options_scroll);  // page 0: library effect options
  details_->addWidget(classic_page);    // page 1: Title Toy lists

  shader_status_ = new QLabel;
  shader_status_->setWordWrap(true);
  shader_status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  reset_options_ = new QPushButton(tr("Reset options"));
  edit_code_ = new QPushButton(tr("Edit code..."));
  edit_code_->setToolTip(tr("Advanced: change how the effect is drawn (GLSL shader code)"));
  auto* new_effect = new QPushButton(tr("New effect..."));
  new_effect->setToolTip(tr("Advanced: start a new effect from a template"));
  auto* open_folder = new QPushButton(tr("Open effects folder"));
  connect(reset_options_, &QPushButton::clicked, this, &SettingsDialog::reset_options);
  connect(edit_code_, &QPushButton::clicked, this, [this] { open_editor(app_.config().effect.shader); });
  connect(new_effect, &QPushButton::clicked, this, [this] { open_editor(std::string()); });
  connect(open_folder, &QPushButton::clicked, this, [] {
    const auto dir = user_shader_dir();
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(dir.string())));
  });

  auto* buttons = new QHBoxLayout;
  buttons->addWidget(reset_options_);
  buttons->addStretch();
  buttons->addWidget(edit_code_);
  buttons->addWidget(new_effect);
  buttons->addWidget(open_folder);

  auto* right = new QVBoxLayout;
  right->setSpacing(6);
  right->addWidget(effect_title_);
  right->addWidget(library_desc_);
  right->addWidget(details_, 1);
  right->addLayout(buttons);
  right->addWidget(shader_status_);

  auto* columns = new QHBoxLayout;
  columns->setSpacing(14);
  columns->addWidget(effects_);
  columns->addLayout(right, 1);

  show_title_ = new QCheckBox(tr("Draw title text over the effect"));
  connect(show_title_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  draw_background_ = new QCheckBox(tr("Draw background"));
  draw_background_->setToolTip(tr("Off: effects draw only their foreground (the ripples, the flames, the\n"
                                  "lights) over the title bar, with no backdrop of their own. Effects that\n"
                                  "are the image itself (Plasma, Ink, Stained Glass) stay as they are."));
  connect(draw_background_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  // Bar behind text-only effects on a recreated title bar.
  text_bar_ = new QComboBox;
  text_bar_->addItem(tr("Match the title bar"), QStringLiteral("match"));
  text_bar_->addItem(tr("Desktop accent"), QStringLiteral("accent"));
  text_bar_->addItem(tr("Custom colour"), QStringLiteral("custom"));
  text_bar_->setToolTip(tr("What fills a recreated title bar behind effects that only style the title.\n"
                           "Match reads the real title bar's colours (needs a compositor; otherwise\n"
                           "the desktop accent is used)."));
  text_bar_button_ = new QPushButton;
  text_bar_button_->setToolTip(tr("Custom title bar colour"));
  connect(text_bar_, &QComboBox::currentIndexChanged, this, [this] {
    text_bar_button_->setEnabled(text_bar_->currentData().toString() == QStringLiteral("custom"));
    commit();
  });
  connect(text_bar_button_, &QPushButton::clicked, this, [this] {
    const QColor picked = QColorDialog::getColor(QColor::fromRgbF(text_bar_pick_.r, text_bar_pick_.g, text_bar_pick_.b),
                                                 this, tr("Text-only title bar"));
    if (!picked.isValid()) return;
    text_bar_pick_ = *parse_hex_color(picked.name().toStdString());  // exact #rrggbb
    paint_text_bar_button();
    commit();
  });
  auto* drawing = section_form();
  drawing->setContentsMargins(0, 0, 0, 0);
  auto* checks = hbox({show_title_, draw_background_});
  checks->layout()->setSpacing(24);
  drawing->addRow(checks);
  drawing->addRow(tr("Bar behind text-only effects:"), hbox({text_bar_, text_bar_button_}));

  reload_library();
  preview_ = new PreviewWidget(app_);
  auto* preview_label = new QLabel(tr("Preview"));
  QFont heading = preview_label->font();
  heading.setBold(true);
  preview_label->setFont(heading);
  auto* layout = new QVBoxLayout(page);
  layout->setSpacing(10);
  layout->addLayout(columns, 1);
  layout->addLayout(drawing);
  layout->addSpacing(4);
  layout->addWidget(preview_label);
  layout->addWidget(preview_);
  return page;
}

QWidget* SettingsDialog::build_general_tab() {
  enabled_ = new QCheckBox(tr("Enable CaptionFX (every display: see the Displays tab)"));
  start_at_login_ = new QCheckBox(tr("Start CaptionFX at login"));
  hide_when_silent_ = new QCheckBox(tr("Hide while no audio is playing"));
  hide_fullscreen_ = new QCheckBox(tr("Hide over fullscreen windows"));
  for (QCheckBox* c : {enabled_, start_at_login_, hide_when_silent_, hide_fullscreen_})
    connect(c, &QCheckBox::toggled, this, &SettingsDialog::commit);
  auto* visibility = new QVBoxLayout;
  for (QCheckBox* c : {enabled_, start_at_login_, hide_when_silent_, hide_fullscreen_}) visibility->addWidget(c);

  opacity_ = make_slider(5, 100);
  opacity_->setMinimumWidth(kSliderWidth);
  opacity_label_ = new QLabel;
  opacity_label_->setMinimumWidth(QFontMetrics(opacity_label_->font()).horizontalAdvance(QStringLiteral("100 %")));
  connect(opacity_, &QSlider::valueChanged, this, [this](int v) {
    opacity_label_->setText(QStringLiteral("%1 %").arg(v));
    commit();
  });
  auto* appearance = section_form();
  appearance->addRow(tr("Opacity:"), hbox({opacity_, opacity_label_}));
  appearance->addRow(hint(tr("How strongly the effect covers the title bar. On a recreated title bar it is the "
                             "effect's strength over the bar.")));

  fps_ = new QSpinBox;
  fps_->setRange(5, 240);
  fps_->setSuffix(tr(" fps"));
  actual_fps_ = new QLabel;
  dim(actual_fps_);
  connect(fps_, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  auto* performance = section_form();
  performance->addRow(tr("Frame rate:"), hbox({fps_, actual_fps_}));
  performance->addRow(hint(tr("Lower rates use less CPU and GPU. The measured rate is shown beside it.")));

  return scroll_page({section(tr("Startup and visibility"), visibility), section(tr("Appearance"), appearance),
                      section(tr("Performance"), performance)});
}

QWidget* SettingsDialog::build_displays_tab() {
  // Title bar.
  titlebar_enabled_ = new QCheckBox(tr("Show the effect on the title bar"));
  connect(titlebar_enabled_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  titlebar_status_ = new QLabel;
  titlebar_status_->setWordWrap(true);
  dim(titlebar_status_);
  // Desktop widget.
  widget_enabled_ = new QCheckBox(tr("Show the desktop widget"));
  widget_dock_ = new QComboBox;
  widget_dock_->addItem(tr("Floating"), qs(to_string(WidgetDock::None)));
  widget_dock_->addItem(tr("Docked at the top"), qs(to_string(WidgetDock::Top)));
  widget_dock_->addItem(tr("Docked at the bottom"), qs(to_string(WidgetDock::Bottom)));
  widget_screen_ = new QComboBox;
  fill_screens();
  connect(qApp, &QGuiApplication::screenAdded, this, &SettingsDialog::fill_screens);
  connect(qApp, &QGuiApplication::screenRemoved, this, &SettingsDialog::fill_screens);
  widget_width_ = new QSpinBox;
  widget_width_->setRange(48, 10000);
  widget_width_->setSuffix(tr(" px"));
  widget_height_ = new QSpinBox;
  widget_height_->setRange(16, 400);
  widget_height_->setSuffix(tr(" px"));
  widget_reserve_ = new QCheckBox(tr("Reserve its strip"));
  widget_on_top_ = new QCheckBox(tr("Always on top"));
  widget_click_through_ = new QCheckBox(tr("Let clicks through"));
  widget_song_ = new QCheckBox(tr("Show the song playing"));
  widget_hide_fullscreen_ = new QCheckBox(tr("Hide behind fullscreen windows"));
  widget_background_ = new QComboBox;
  widget_background_->addItem(tr("Dark panel"), qs(to_string(WidgetBackground::Panel)));
  widget_background_->addItem(tr("None"), qs(to_string(WidgetBackground::Transparent)));
  widget_opacity_ = make_slider(10, 100);
  widget_opacity_->setMinimumWidth(kSliderWidth);
  widget_opacity_label_ = new QLabel;
  widget_opacity_label_->setMinimumWidth(QFontMetrics(widget_opacity_label_->font()).horizontalAdvance(QStringLiteral("100 %")));
  connect(widget_opacity_, &QSlider::valueChanged, this, [this](int v) {
    widget_opacity_label_->setText(QStringLiteral("%1 %").arg(v));
    commit();
  });
  widget_reset_ = new QPushButton(tr("Reset position"));
  connect(widget_reset_, &QPushButton::clicked, this, [this] {
    widget_reset_pending_ = true;
    commit();
  });
  for (QCheckBox* c : {widget_enabled_, widget_reserve_, widget_on_top_, widget_click_through_, widget_song_,
                       widget_hide_fullscreen_})
    connect(c, &QCheckBox::toggled, this, &SettingsDialog::commit);
  for (QComboBox* c : {widget_dock_, widget_screen_, widget_background_})
    connect(c, &QComboBox::currentIndexChanged, this, &SettingsDialog::commit);
  for (QSpinBox* s : {widget_width_, widget_height_}) connect(s, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  widget_status_ = new QLabel;
  widget_status_->setWordWrap(true);
  dim(widget_status_);
  // Tray icon.
  tray_animate_ = new QCheckBox(tr("Show the effect in the tray icon"));
  connect(tray_animate_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  tray_fps_ = new QSpinBox;
  tray_fps_->setRange(1, 30);
  tray_fps_->setSuffix(tr(" fps"));
  connect(tray_fps_, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  tray_status_ = new QLabel;
  tray_status_->setWordWrap(true);
  dim(tray_status_);
  // Each display on a page of its own: what it is and whether it is on at the top, its
  // options below (greyed out while it is off).
  auto page = [](QCheckBox* enable, const QString& about, QLabel* status, std::initializer_list<QWidget*> rest) {
    auto* head = new QVBoxLayout;
    head->setSpacing(4);
    head->addWidget(check_with_hint(enable, about));
    head->addWidget(status);
    auto* top = new QWidget;
    top->setLayout(head);
    std::vector<QWidget*> all{top};
    all.insert(all.end(), rest.begin(), rest.end());
    auto* inner = new QWidget;
    auto* v = new QVBoxLayout(inner);
    v->setContentsMargins(12, 12, 12, 12);
    v->setSpacing(12);
    for (QWidget* w : all) v->addWidget(w);
    v->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setWidget(inner);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->viewport()->setAutoFillBackground(false);  // macOS fills it white
    inner->setAutoFillBackground(false);
    return scroll;
  };
  for (QLabel* l : {titlebar_status_, widget_status_, tray_status_}) l->setContentsMargins(0, 4, 0, 0);

  // Title bar: its details live on the Windows tab.
  auto* details = new QPushButton(tr("Title bar details..."));
  connect(details, &QPushButton::clicked, this, [this] {
    for (int i = 0; tabs_ && i < tabs_->count(); ++i)
      if (tabs_->tabText(i) == tr("Windows")) tabs_->setCurrentIndex(i);
  });
  auto* titlebar_more = section_form();
  titlebar_more->addRow(hint(tr("How the effect meets the window's buttons, apps that draw their own title bar, "
                                "and apps left alone are on the Windows tab. Opacity and frame rate: General.")));
  titlebar_more->addRow(hbox({details}));
  QWidget* titlebar_page = page(titlebar_enabled_, tr("CaptionFX's original display: the effect fills the active "
                                                      "window's title bar and redraws its title over it."),
                                titlebar_status_, {section(tr("More"), titlebar_more)});

  // Desktop widget: where it goes, and how it looks.
  auto* placement = section_form();
  placement->addRow(tr("Position:"), widget_dock_);
  placement->addRow(tr("Screen:"), widget_screen_);
  placement->addRow(tr("Size:"), hbox({widget_width_, new QLabel(QStringLiteral("×")), widget_height_}));
  placement->addRow(QString(), widget_reset_);
#ifdef __APPLE__
  // macOS has no public way to keep other windows out of a strip of the screen.
  placement->addRow(QString(), check_with_hint(widget_reserve_, tr("Not on macOS: it has no way to keep other "
                                                                   "windows out of a strip, so zoomed windows go "
                                                                   "under it.")));
#else
  placement->addRow(QString(), check_with_hint(widget_reserve_, tr("Docked: maximized windows stay clear of it, "
                                                                   "as of a panel.")));
#endif
  auto* look = section_form();
  look->addRow(widget_song_);
  look->addRow(tr("Background:"), widget_background_);
  look->addRow(tr("Opacity:"), hbox({widget_opacity_, widget_opacity_label_}));
  widget_opacity_->setMinimumWidth(160);
  auto* behaviour = new QVBoxLayout;
  behaviour->setSpacing(8);
  behaviour->addWidget(widget_on_top_);
  behaviour->addWidget(widget_hide_fullscreen_);
  behaviour->addWidget(check_with_hint(widget_click_through_, tr("Then it can't be dragged: dock it, or use "
                                                                 "Reset position.")));
  auto* right = new QVBoxLayout;
  right->setContentsMargins(0, 0, 0, 0);
  right->setSpacing(12);
  right->addWidget(section(tr("Look"), look));
  right->addWidget(section(tr("Behaviour"), behaviour));
  right->addStretch(1);
  auto* columns = new QHBoxLayout;
  columns->setContentsMargins(0, 0, 0, 0);
  columns->setSpacing(12);
  // Both columns the same way (a box, then stretch), so their tops line up.
  auto* left = new QVBoxLayout;
  left->setContentsMargins(0, 0, 0, 0);
  left->addWidget(section(tr("Placement"), placement));
  left->addStretch(1);
  columns->addLayout(left, 1);
  columns->addLayout(right, 1);
  auto* widget_options = new QWidget;
  auto* wo = new QVBoxLayout(widget_options);
  wo->setContentsMargins(0, 0, 0, 0);
  wo->setSpacing(8);
  wo->addLayout(columns);
  wo->addWidget(hint(tr("Drag it to move it, drag its right or bottom edge to resize it, right-click it for the menu.")));
  widget_options_ = widget_options;
  QWidget* widget_page = page(widget_enabled_, tr("A small window with the effect and the song, floating wherever "
                                                  "it is placed or docked along the top or bottom of a screen."),
                              widget_status_, {widget_options});

  // Tray icon.
  auto* tray = section_form();
  tray->addRow(tr("Frame rate:"), tray_fps_);
  tray->addRow(hint(tr("Each frame is sent to the panel, so a few per second is plenty and keeps the panel's "
                       "CPU use down.")));

  tray_options_ = section(tr("Animation"), tray);
#ifdef __APPLE__
  tray_animate_->setText(tr("Show the effect in the menu bar"));
  QWidget* tray_page = page(tray_animate_, tr("The effect drawn in CaptionFX's menu bar item; the plain icon while "
                                              "it is off or nothing plays. A full menu bar (or the notch) can hide "
                                              "it."),
                            tray_status_, {tray_options_});
#elif defined(_WIN32)
  // Outside the Animation box: it matters most while the animation is off (and greyed out).
  QLabel* overflow = hint(tr("Windows keeps new tray icons in the overflow menu (the ^ by the clock), where the "
                             "effect can't be seen: drag CaptionFX's icon onto the taskbar, or turn it on under "
                             "Settings > Personalization > Taskbar > Other system tray icons."));
  QWidget* tray_page = page(tray_animate_, tr("The effect drawn in CaptionFX's icon in the panel; the plain icon "
                                              "while it is off or nothing plays."),
                            tray_status_, {tray_options_, overflow});
#else
  QWidget* tray_page = page(tray_animate_, tr("The effect drawn in CaptionFX's icon in the panel; the plain icon "
                                              "while it is off or nothing plays."),
                            tray_status_, {tray_options_});
#endif

  auto* sub = new QTabWidget;
  display_tabs_ = sub;
#ifndef __APPLE__
  sub->setDocumentMode(true);
#endif
  sub->addTab(titlebar_page, tr("Title bar"));
  sub->addTab(widget_page, tr("Desktop widget"));
#ifdef __APPLE__
  sub->addTab(tray_page, tr("Menu bar"));
  // Mac windows have no title bar for the effect: the page stays (its index is part of
  // --settings=displays/...), unseen, and the widget's comes first.
  sub->setTabVisible(0, false);
  sub->setCurrentIndex(1);
#else
  sub->addTab(tray_page, tr("Tray icon"));
#endif
  auto* outer = new QWidget;
  auto* ov = new QVBoxLayout(outer);
  ov->setContentsMargins(6, 6, 6, 0);
  ov->addWidget(sub);
  return outer;
}

namespace {

// Pages by name, in tab order: --settings=displays/widget, and --status.
const char* const kPages[] = {"effect", "displays", "general", "title", "audio", "windows", "about"};
const char* const kDisplayPages[] = {"titlebar", "widget", "tray"};

}  // namespace

bool SettingsDialog::show_page(const QString& page) {
  const QStringList parts = page.split(QLatin1Char('/'));
  int tab = -1;
  for (int i = 0; i < static_cast<int>(std::size(kPages)); ++i)
    if (parts.value(0) == QLatin1String(kPages[i])) tab = i;
  if (tab < 0 || tab >= tabs_->count()) return false;
  tabs_->setCurrentIndex(tab);
  if (parts.size() < 2) return true;
  if (tabs_->widget(tab) != display_tabs_->parentWidget()) return false;
  for (int i = 0; i < static_cast<int>(std::size(kDisplayPages)); ++i) {
    if (parts[1] == QLatin1String(kDisplayPages[i])) {
      display_tabs_->setCurrentIndex(i);
      return true;
    }
  }
  return false;
}

void SettingsDialog::describe(StatusSettingsWindow& out) const {
  const int tab = tabs_->currentIndex();
  out.page = tab >= 0 && tab < static_cast<int>(std::size(kPages)) ? kPages[tab] : "";
  QWidget* shown = tabs_->currentWidget();
  out.options_enabled = true;
  if (shown == display_tabs_->parentWidget()) {
    const int sub = display_tabs_->currentIndex();
    if (sub >= 0 && sub < static_cast<int>(std::size(kDisplayPages))) out.page += std::string("/") + kDisplayPages[sub];
    shown = display_tabs_->currentWidget();
    if (sub == 1) out.options_enabled = widget_options_->isEnabled();
    if (sub == 2) out.options_enabled = tray_options_->isEnabled();
  }
  // Fits: the page (a scroll area, when it is long) shows whole, without scroll bars.
  const auto* area = qobject_cast<const QScrollArea*>(shown);
  out.fits = !area || !(area->verticalScrollBar()->isVisible() || area->horizontalScrollBar()->isVisible());
  const qreal dpr = devicePixelRatioF();
  const QRect g = geometry();
  out.rect = {static_cast<int>(g.x() * dpr), static_cast<int>(g.y() * dpr), static_cast<int>(g.width() * dpr),
              static_cast<int>(g.height() * dpr)};
}

void SettingsDialog::fill_screens() {
  if (!widget_screen_) return;
  const QString current = widget_screen_->currentData().toString();
  const QSignalBlocker block(widget_screen_);
  widget_screen_->clear();
  widget_screen_->addItem(tr("The primary screen"), QString());
  for (QScreen* screen : QGuiApplication::screens())
    widget_screen_->addItem(QStringLiteral("%1 (%2×%3)").arg(screen->name()).arg(screen->size().width()).arg(screen->size().height()),
                            screen->name());
  widget_screen_->setCurrentIndex(std::max(0, widget_screen_->findData(current)));
}

QWidget* SettingsDialog::build_title_tab() {
  title_source_ = new QComboBox;
  title_source_->addItem(tr("New songs for a few seconds, then the window title"),
                         qs(to_string(TitleSource::SongThenWindow)));
  title_source_->addItem(tr("The song while one plays, otherwise the window title"), qs(to_string(TitleSource::Auto)));
  title_source_->addItem(tr("Only the song"), qs(to_string(TitleSource::NowPlaying)));
  title_source_->addItem(tr("Only the window title"), qs(to_string(TitleSource::Window)));
  title_source_->addItem(tr("No text"), qs(to_string(TitleSource::None)));
  song_seconds_ = new QDoubleSpinBox;
  song_seconds_->setRange(1.0, 60.0);
  song_seconds_->setDecimals(1);
  song_seconds_->setSingleStep(0.5);
  song_seconds_->setSuffix(tr(" s"));
  song_after_pause_ = new QCheckBox(tr("Show it again when the song resumes after a pause"));
  title_transition_ = new QComboBox;
  title_transition_->addItem(tr("Puff of smoke"), qs(to_string(TitleTransitionStyle::Smoke)));
  title_transition_->addItem(tr("Cross-fade"), qs(to_string(TitleTransitionStyle::Fade)));
  title_transition_->addItem(tr("None"), qs(to_string(TitleTransitionStyle::None)));
  connect(title_source_, &QComboBox::currentIndexChanged, this, [this] {
    const bool announce = title_source_->currentData().toString() == qs(to_string(TitleSource::SongThenWindow));
    song_seconds_->setEnabled(announce);
    song_after_pause_->setEnabled(announce);
    commit();
  });
  connect(song_seconds_, &QDoubleSpinBox::valueChanged, this, &SettingsDialog::commit);
  connect(song_after_pause_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  connect(title_transition_, &QComboBox::currentIndexChanged, this, &SettingsDialog::commit);
  auto* text = section_form();
  text->addRow(tr("Show:"), title_source_);
  text->addRow(tr("New song shown for:"), song_seconds_);
  text->addRow(QString(), song_after_pause_);
  text->addRow(tr("Transition:"), title_transition_);
  text->addRow(hint(tr("The transition plays when the song changes, or when the title switches between the song "
                       "and the window title. Other title changes are instant.")));

  recreate_ = new QCheckBox(tr("Recreate the title bar"));
  title_halo_ = new QCheckBox(tr("Soft shadow behind the title"));
  connect(recreate_, &QCheckBox::toggled, this, [this](bool on) {
    title_halo_->setEnabled(on);
    commit();
  });
  connect(title_halo_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  button_edge_ = new QComboBox;
  button_edge_->addItem(tr("Fade out before them"), qs(to_string(ButtonEdge::FadeBefore)));
  button_edge_->addItem(tr("Fade out under them"), qs(to_string(ButtonEdge::FadeUnder)));
  button_edge_->addItem(tr("Stop short of them"), qs(to_string(ButtonEdge::Stop)));
  button_edge_->addItem(tr("Run up to them (cut-outs)"), qs(to_string(ButtonEdge::Holes)));
  button_fade_ = new QSpinBox;
  button_fade_->setRange(0, 400);
  button_fade_->setSuffix(tr(" px"));
  button_fade_->setPrefix(tr("over "));
  connect(button_edge_, &QComboBox::currentIndexChanged, this, &SettingsDialog::commit);
  connect(button_fade_, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  auto* bar = section_form();
  bar->addRow(check_with_hint(recreate_, tr("Fills the whole title bar, redraws the title in the window manager's "
                                            "font and keeps the real buttons visible. When off, the effect is laid "
                                            "over the existing title bar.")));
  bar->addRow(check_with_hint(title_halo_, tr("Keeps the redrawn title readable over bright effects.")));
  bar->addRow(tr("Near the icon and buttons:"), hbox({button_edge_, button_fade_}));

  return scroll_page({section(tr("Title text"), text), section(tr("Title bar"), bar)});
}

QWidget* SettingsDialog::build_audio_tab() {
  audio_enabled_ = new QCheckBox(tr("Capture system audio"));
  audio_device_ = new QLineEdit;
  audio_device_->setPlaceholderText(tr("Default output (monitor)"));
  audio_device_->setMinimumWidth(kSliderWidth);
  sensitivity_ = make_slider(5, 400);
  sensitivity_->setMinimumWidth(kSliderWidth);
  sensitivity_label_ = new QLabel;
  connect(audio_enabled_, &QCheckBox::toggled, this, &SettingsDialog::commit);
  connect(audio_device_, &QLineEdit::editingFinished, this, &SettingsDialog::commit);
  connect(sensitivity_, &QSlider::valueChanged, this, &SettingsDialog::commit);
  auto* capture = section_form();
  capture->addRow(audio_enabled_);
  capture->addRow(tr("Source:"), audio_device_);
  capture->addRow(tr("Sensitivity:"), hbox({sensitivity_, sensitivity_label_}));
  capture->addRow(hint(tr("CaptionFX analyses the audio being played (the monitor of an output); nothing is "
                          "recorded or stored. Raise the sensitivity if the effects look too calm.")));

  level_ = new QProgressBar;
  level_->setRange(0, 1000);
  level_->setTextVisible(false);
  level_->setMaximumHeight(10);
  level_->setMinimumWidth(kSliderWidth);
  audio_status_ = new QLabel;
  audio_status_->setWordWrap(true);
  now_playing_ = new QLabel;
  now_playing_->setWordWrap(true);
  auto* status = section_form();
  status->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  status->addRow(tr("Level:"), level_);
  status->addRow(tr("Status:"), audio_status_);
  status->addRow(tr("Now playing:"), now_playing_);

  return scroll_page({section(tr("Capture"), capture), section(tr("Live"), status)});
}

QWidget* SettingsDialog::build_windows_tab() {
  decorate_csd_ = new QCheckBox(tr("Also cover apps that draw their own title bar"));
  csd_height_ = new QSpinBox;
  csd_height_->setRange(8, 200);
  csd_height_->setSuffix(tr(" px"));
  connect(decorate_csd_, &QCheckBox::toggled, this, [this](bool on) {
    csd_height_->setEnabled(on);
    commit();
  });
  connect(csd_height_, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  auto* csd = section_form();
  csd->addRow(check_with_hint(decorate_csd_, tr("Chrome, VS Code, GTK header bars… Their title bar often holds "
                                                "tabs or menus, so this is off by default.")));
  csd->addRow(tr("Title bar height:"), csd_height_);

  avoid_buttons_ = new QCheckBox(tr("Keep clear of the window buttons"));
  margin_left_ = new QSpinBox;
  margin_right_ = new QSpinBox;
  for (QSpinBox* s : {margin_left_, margin_right_}) {
    s->setRange(0, 1000);
    s->setSuffix(tr(" px"));
    connect(s, &QSpinBox::valueChanged, this, &SettingsDialog::commit);
  }
  connect(avoid_buttons_, &QCheckBox::toggled, this, [this](bool on) {
    margin_left_->setEnabled(on);
    margin_right_->setEnabled(on);
    commit();
  });
  auto* buttons = section_form();
  buttons->addRow(check_with_hint(avoid_buttons_, tr("Used wherever the title bar is not recreated (including "
                                                     "app-drawn title bars), since CaptionFX cannot see the buttons there.")));
  buttons->addRow(tr("Space on the left:"), margin_left_);
  buttons->addRow(tr("Space on the right:"), margin_right_);

  exclude_ = new QPlainTextEdit;
  exclude_->setPlaceholderText(tr("One application per line"));
  exclude_->setFixedHeight(QFontMetrics(exclude_->font()).lineSpacing() * 5 + 12);
  connect(exclude_, &QPlainTextEdit::textChanged, this, &SettingsDialog::commit);
  auto* never = new QVBoxLayout;
  never->addWidget(exclude_);
  never->addWidget(hint(tr("Application class names (WM_CLASS), for example the panel and the desktop.")));

  app_heights_ = new QTableWidget(0, 2);
  app_heights_->setHorizontalHeaderLabels({tr("Application"), tr("Title bar height (0 = off)")});
  app_heights_->horizontalHeader()->setSectionResizeMode(0, QHeaderView::Stretch);
  app_heights_->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
  app_heights_->verticalHeader()->hide();
  app_heights_->setSelectionBehavior(QAbstractItemView::SelectRows);
  app_heights_->setFixedHeight(QFontMetrics(app_heights_->font()).lineSpacing() * 7);
  connect(app_heights_, &QTableWidget::cellChanged, this, &SettingsDialog::commit);
  auto* add_current = new QPushButton(tr("Add the last active window"));
  auto* remove = new QPushButton(tr("Remove"));
  connect(add_current, &QPushButton::clicked, this, [this] {
    // The settings window itself is excluded, so the last decorated window is still known.
    const auto stats = app_.controller().stats();
    Config c = app_.config();
    // Works for skipped windows too (e.g. Chrome with app-drawn title bars off).
    // CaptionFX's own windows (this one) are decorated too, but never the one meant here.
    const bool own = stats.last_target && (stats.last_target->app_id == "captionfx" ||
                                            stats.last_target->app_id == "Captionfx");
    const std::string id = !stats.last_focused_app.empty() ? stats.last_focused_app
                           : stats.last_target && !own      ? stats.last_target->app_id
                                                            : std::string("app-class");
    if (!c.overlay.app_heights.count(id)) c.overlay.app_heights[id] = c.overlay.csd_height;
    app_.update_config(c);
  });
  connect(remove, &QPushButton::clicked, this, [this] {
    const int row = app_heights_->currentRow();
    if (row >= 0) {
      app_heights_->removeRow(row);
      commit();
    }
  });
  auto* per_app = new QVBoxLayout;
  per_app->addWidget(app_heights_);
  per_app->addWidget(hbox({add_current, remove}));
  per_app->addWidget(hint(tr("0 turns the effect off for that application. For apps that draw their own title "
                             "bar, any other value is the height to cover, even when such apps are off above.")));

  target_status_ = new QLabel;
  target_status_->setWordWrap(true);
  overlay_status_ = new QLabel;
  overlay_status_->setWordWrap(true);
  dim(target_status_);
  dim(overlay_status_);
  auto* status = section_form();
  status->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
  status->addRow(tr("Active window:"), target_status_);
  status->addRow(tr("Overlay:"), overlay_status_);

  return scroll_page({section(tr("Apps with their own title bar"), csd), section(tr("Window buttons"), buttons),
                      section(tr("Never decorate"), never), section(tr("Per-application"), per_app),
                      section(tr("Status"), status)});
}

QWidget* SettingsDialog::build_about_tab() {
  const QString url = QStringLiteral(CAPTIONFX_PROJECT_URL);
  auto* icon = new QLabel;
  icon->setPixmap(app_icon().pixmap(96, 96));
  icon->setAlignment(Qt::AlignCenter);
  auto* name = new QLabel(QStringLiteral("CaptionFX"));
  QFont big = name->font();
  big.setPointSizeF(big.pointSizeF() * 1.8);
  big.setBold(true);
  name->setFont(big);
  name->setAlignment(Qt::AlignCenter);
  auto* version = new QLabel(tr("Version %1").arg(QStringLiteral(CAPTIONFX_VERSION_STRING)));
  version->setAlignment(Qt::AlignCenter);
  dim(version);
  auto* blurb = new QLabel(tr("Audio effects in the active window's title bar. The successor to Title Toy (2002) "
                              "and CaptionFX 2.0 (2003)."));
  blurb->setWordWrap(true);
  blurb->setAlignment(Qt::AlignCenter);
  auto* link = new QLabel(QStringLiteral("<a href=\"%1\">%1</a>").arg(url));
  link->setTextFormat(Qt::RichText);
  link->setOpenExternalLinks(true);
  link->setTextInteractionFlags(Qt::TextBrowserInteraction);
  link->setAlignment(Qt::AlignCenter);

  auto* source = new QPushButton(tr("Source code"));
  auto* issue = new QPushButton(tr("Report an issue"));
  auto* folder = new QPushButton(tr("Open config folder"));
  connect(source, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url)); });
  connect(issue, &QPushButton::clicked, this, [url] { QDesktopServices::openUrl(QUrl(url + QStringLiteral("/issues"))); });
  connect(folder, &QPushButton::clicked, this, [this] {
    QDesktopServices::openUrl(QUrl::fromLocalFile(QString::fromStdString(app_.config_path().parent_path().string())));
  });
  auto* buttons = new QHBoxLayout;
  buttons->addStretch(1);
  for (QPushButton* b : {source, issue, folder}) buttons->addWidget(b);
  buttons->addStretch(1);

  auto* credits = new QLabel(tr("Written by %1 · MIT License · Built with Qt %2")
                                 .arg(QStringLiteral(CAPTIONFX_PROJECT_AUTHOR), QString::fromLatin1(qVersion())));
  credits->setAlignment(Qt::AlignCenter);
  credits->setWordWrap(true);
  dim(credits);

  auto* page = new QWidget;
  auto* layout = new QVBoxLayout(page);
  layout->setContentsMargins(24, 24, 24, 24);
  layout->addStretch(1);
  layout->addWidget(icon);
  layout->addSpacing(6);
  layout->addWidget(name);
  layout->addWidget(version);
  layout->addSpacing(12);
  layout->addWidget(blurb);
  layout->addWidget(link);
  layout->addSpacing(12);
  layout->addLayout(buttons);
  layout->addStretch(2);
  layout->addWidget(credits);
  return page;
}

void SettingsDialog::fill_effect_lists() {
  fill_catalog_list(colors_, classic_color_catalog());
  fill_catalog_list(fade_, classic_fade_catalog());
  fill_catalog_list(draw_, classic_draw_catalog());
}

void SettingsDialog::load_from_config() {
  loading_ = true;
  const Config& c = app_.config();
  {
    // Select the effect in the list (a hand-set path gets its own entry).
    const QString want = c.effect.classic ? kClassicId : QString::fromStdString(c.effect.shader);
    int row = -1;
    for (int i = 0; i < effects_->count(); ++i)
      if (effects_->item(i)->data(Qt::UserRole).toString() == want) row = i;
    if (row < 0 && !c.effect.classic && !c.effect.shader.empty()) {
      // Not in the library: a hand-set path, or an effect whose file was deleted.
      const QString name = QString::fromStdString(c.effect.shader);
      effects_->insertItem(0, find_shader(c.effect.shader).empty() ? tr("%1  (missing)").arg(name) : name);
      effects_->item(0)->setData(Qt::UserRole, want);
      row = 0;
    }
    const QSignalBlocker block(effects_);
    effects_->setCurrentRow(row);
  }
  sync_options(c);
  select_id(colors_, c.effect.colors);
  select_id(fade_, c.effect.fade);
  select_id(draw_, c.effect.draw);
  show_title_->setChecked(c.effect.show_title);
  draw_background_->setChecked(c.effect.draw_background);
  text_bar_->setCurrentIndex(std::max(0, text_bar_->findData(qs(to_string(c.effect.text_bar)))));
  text_bar_button_->setEnabled(c.effect.text_bar == TextBar::Custom);
  text_bar_pick_ = c.effect.text_bar_custom;
  paint_text_bar_button();

  enabled_->setChecked(c.enabled);
  titlebar_enabled_->setChecked(c.titlebar_enabled);
  widget_enabled_->setChecked(c.widget.enabled);
  widget_dock_->setCurrentIndex(std::max(0, widget_dock_->findData(qs(to_string(c.widget.dock)))));
  if (widget_screen_->findData(qs(c.widget.screen)) < 0)  // a screen that isn't connected now
    widget_screen_->addItem(tr("%1 (not connected)").arg(qs(c.widget.screen)), qs(c.widget.screen));
  widget_screen_->setCurrentIndex(std::max(0, widget_screen_->findData(qs(c.widget.screen))));
  widget_width_->setValue(c.widget.width);
  widget_width_->setEnabled(c.widget.dock == WidgetDock::None);
  widget_height_->setValue(c.widget.height);
  widget_reserve_->setChecked(c.widget.reserve_space);
  widget_reserve_->setEnabled(c.widget.dock != WidgetDock::None);
  widget_on_top_->setChecked(c.widget.always_on_top);
  widget_on_top_->setEnabled(c.widget.dock == WidgetDock::None);  // docked: always above
  widget_click_through_->setChecked(c.widget.click_through);
  widget_song_->setChecked(c.widget.show_song);
  widget_hide_fullscreen_->setChecked(c.widget.hide_fullscreen);
  widget_background_->setCurrentIndex(std::max(0, widget_background_->findData(qs(to_string(c.widget.background)))));
  widget_opacity_->setValue(static_cast<int>(c.widget.opacity * 100 + 0.5f));
  widget_opacity_label_->setText(QStringLiteral("%1 %").arg(widget_opacity_->value()));
  widget_reset_->setEnabled(c.widget.dock == WidgetDock::None);
  if (!app_.widget_can_place()) {
    // Wayland without layer-shell or the GNOME Shell extension: the compositor places windows,
    // so no docking and no saved position.
    widget_dock_->setEnabled(false);
    widget_dock_->setToolTip(tr("Here the compositor decides where windows go, so the widget floats "
                                "wherever it puts it."));
    widget_reset_->setEnabled(false);
    widget_reserve_->setEnabled(false);
  }
#ifdef __APPLE__
  widget_reserve_->setEnabled(false);
#endif
  tray_animate_->setChecked(c.tray.animate);
  tray_fps_->setValue(c.tray.fps);
  tray_options_->setEnabled(c.tray.animate);
  widget_options_->setEnabled(c.widget.enabled);
  opacity_->setValue(static_cast<int>(c.opacity * 100));
  opacity_label_->setText(QStringLiteral("%1 %").arg(opacity_->value()));
  fps_->setValue(c.fps);
  title_source_->setCurrentIndex(std::max(0, title_source_->findData(qs(to_string(c.title_source)))));
  song_seconds_->setValue(c.song_title_seconds);
  song_seconds_->setEnabled(c.title_source == TitleSource::SongThenWindow);
  song_after_pause_->setChecked(c.song_title_after_pause);
  song_after_pause_->setEnabled(c.title_source == TitleSource::SongThenWindow);
  title_transition_->setCurrentIndex(
      std::max(0, title_transition_->findData(qs(to_string(c.effect.title_transition)))));
  start_at_login_->setChecked(c.start_at_login);
  hide_when_silent_->setChecked(c.hide_when_silent);

  audio_enabled_->setChecked(c.audio_enabled);
  audio_device_->setText(QString::fromStdString(c.audio_device));
  sensitivity_->setValue(static_cast<int>(c.sensitivity * 100));
  sensitivity_label_->setText(QStringLiteral("%1x").arg(c.sensitivity, 0, 'f', 2));

  decorate_csd_->setChecked(c.overlay.decorate_csd);
  recreate_->setChecked(c.overlay.recreate_title_bar);
  title_halo_->setChecked(c.overlay.title_halo);
  title_halo_->setEnabled(c.overlay.recreate_title_bar);
  button_edge_->setCurrentIndex(std::max(0, button_edge_->findData(qs(to_string(c.overlay.button_edge)))));
  button_fade_->setValue(c.overlay.button_fade);
  button_fade_->setEnabled(c.overlay.button_edge == ButtonEdge::FadeBefore ||
                           c.overlay.button_edge == ButtonEdge::FadeUnder || !c.overlay.recreate_title_bar);
  csd_height_->setValue(c.overlay.csd_height);
  csd_height_->setEnabled(c.overlay.decorate_csd);
  avoid_buttons_->setChecked(c.overlay.avoid_buttons);
  margin_left_->setValue(c.overlay.button_margin_left);
  margin_right_->setValue(c.overlay.button_margin_right);
  margin_left_->setEnabled(c.overlay.avoid_buttons);
  margin_right_->setEnabled(c.overlay.avoid_buttons);
  hide_fullscreen_->setChecked(c.overlay.hide_fullscreen);
  QStringList excl;
  for (const auto& e : c.overlay.exclude) excl << QString::fromStdString(e);
  if (exclude_->toPlainText() != excl.join('\n')) exclude_->setPlainText(excl.join('\n'));
  app_heights_->setRowCount(0);
  for (const auto& [id, h] : c.overlay.app_heights) {
    const int row = app_heights_->rowCount();
    app_heights_->insertRow(row);
    app_heights_->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(id)));
    app_heights_->setItem(row, 1, new QTableWidgetItem(QString::number(h)));
  }
  preview_->set_settings(c.effect, c.opacity);
  loading_ = false;
}

void SettingsDialog::paint_text_bar_button() {
  paint_swatch(text_bar_button_, QColor::fromRgbF(text_bar_pick_.r, text_bar_pick_.g, text_bar_pick_.b));
}

void SettingsDialog::commit() {
  if (loading_) return;
  Config c = app_.config();
  if (auto* item = effects_->currentItem()) {
    const QString id = item->data(Qt::UserRole).toString();
    c.effect.classic = id == kClassicId;
    if (!c.effect.classic) c.effect.shader = id.toStdString();
  }
  if (c.effect.classic) {  // the lists belong to the Title Toy originals
    c.effect.colors = selected_id(colors_, c.effect.colors);
    c.effect.fade = selected_id(fade_, c.effect.fade);
    c.effect.draw = selected_id(draw_, c.effect.draw);
  }
  c.effect.show_title = show_title_->isChecked();
  c.effect.draw_background = draw_background_->isChecked();
  c.effect.text_bar = text_bar_from_string(text_bar_->currentData().toString().toStdString()).value_or(TextBar::Match);
  c.effect.text_bar_custom = text_bar_pick_;

  c.enabled = enabled_->isChecked();
  c.titlebar_enabled = titlebar_enabled_->isChecked();
  c.widget.enabled = widget_enabled_->isChecked();
  c.widget.dock = widget_dock_from_string(widget_dock_->currentData().toString().toStdString()).value_or(WidgetDock::None);
  c.widget.screen = widget_screen_->currentData().toString().toStdString();
  c.widget.width = widget_width_->value();
  c.widget.height = widget_height_->value();
  c.widget.reserve_space = widget_reserve_->isChecked();
  c.widget.always_on_top = widget_on_top_->isChecked();
  c.widget.click_through = widget_click_through_->isChecked();
  c.widget.show_song = widget_song_->isChecked();
  c.widget.hide_fullscreen = widget_hide_fullscreen_->isChecked();
  c.widget.background =
      widget_background_from_string(widget_background_->currentData().toString().toStdString()).value_or(WidgetBackground::Panel);
  c.widget.opacity = widget_opacity_->value() / 100.0f;
  if (widget_reset_pending_) {
    widget_reset_pending_ = false;
    c.widget.x = c.widget.y = -1;  // centred near the top of its screen again
  }
  c.tray.animate = tray_animate_->isChecked();
  c.tray.fps = tray_fps_->value();
  c.opacity = opacity_->value() / 100.0f;
  c.fps = fps_->value();
  c.title_source = title_source_from_string(title_source_->currentData().toString().toStdString());
  c.song_title_seconds = static_cast<float>(song_seconds_->value());
  c.song_title_after_pause = song_after_pause_->isChecked();
  c.effect.title_transition =
      title_transition_from_string(title_transition_->currentData().toString().toStdString());
  c.start_at_login = start_at_login_->isChecked();
  c.hide_when_silent = hide_when_silent_->isChecked();

  c.audio_enabled = audio_enabled_->isChecked();
  c.audio_device = audio_device_->text().trimmed().toStdString();
  c.sensitivity = sensitivity_->value() / 100.0f;

  c.overlay.decorate_csd = decorate_csd_->isChecked();
  c.overlay.recreate_title_bar = recreate_->isChecked();
  c.overlay.title_halo = title_halo_->isChecked();
  c.overlay.button_edge = button_edge_from_string(button_edge_->currentData().toString().toStdString());
  c.overlay.button_fade = button_fade_->value();
  c.overlay.csd_height = csd_height_->value();
  c.overlay.avoid_buttons = avoid_buttons_->isChecked();
  c.overlay.button_margin_left = margin_left_->value();
  c.overlay.button_margin_right = margin_right_->value();
  c.overlay.hide_fullscreen = hide_fullscreen_->isChecked();
  c.overlay.exclude.clear();
  for (const QString& line : exclude_->toPlainText().split('\n', Qt::SkipEmptyParts))
    if (!line.trimmed().isEmpty()) c.overlay.exclude.push_back(line.trimmed().toStdString());
  c.overlay.app_heights.clear();
  for (int row = 0; row < app_heights_->rowCount(); ++row) {
    auto* id = app_heights_->item(row, 0);
    auto* h = app_heights_->item(row, 1);
    if (id && !id->text().trimmed().isEmpty())
      c.overlay.app_heights[id->text().trimmed().toStdString()] = h ? std::clamp(h->text().toInt(), 0, 400) : 0;
  }
  app_.update_config(c);
}

namespace {
/// Everything the dialog shows about the library, to tell whether it changed.
std::string library_signature(const std::vector<ShaderInfo>& infos) {
  std::string sig;
  for (const auto& info : infos) {
    sig += info.id + '\x1f' + info.title + '\x1f' + info.description + '\x1f' + info.path.string() + '\x1f' +
           (info.user ? "u" : "") + '\x1f';
    for (const auto& p : info.params) {
      sig += p.name + ',' + p.label + ',' + std::to_string(static_cast<int>(p.type)) + ',' + p.value_string() + ',' +
             std::to_string(p.min) + ',' + std::to_string(p.max) + ',';
      for (const auto& c : p.choices) sig += c + '|';
      sig += ';';
    }
    sig += '\n';
  }
  return sig;
}
}  // namespace

void SettingsDialog::watch_effect_dirs() {
  if (!effects_watcher_) return;
  QStringList want;
  for (const auto& dir : shader_search_dirs()) {
    std::error_code ec;
    if (std::filesystem::is_directory(dir, ec)) {
      want << QString::fromStdString(dir.string());
    } else if (dir == user_shader_dir() && std::filesystem::is_directory(dir.parent_path(), ec)) {
      want << QString::fromStdString(dir.parent_path().string());  // notice it being created
    }
  }
  // The user's own files too, so editing one (its name, description or options) shows up.
  for (const auto& info : infos_)
    if (info.user) want << QString::fromStdString(info.path.string());
  // Editors often replace a file (drops the watch); re-adding is harmless.
  const QStringList watched = effects_watcher_->directories() + effects_watcher_->files();
  QStringList add;
  for (const QString& p : want)
    if (!watched.contains(p)) add << p;
  if (!add.isEmpty()) effects_watcher_->addPaths(add);
}

void SettingsDialog::refresh_library() {
  const auto fresh = list_shader_infos();
  if (library_signature(fresh) != library_signature(infos_)) {
    reload_library();
    options_id_.clear();  // declarations may have changed
    load_from_config();
  }
  watch_effect_dirs();
}

void SettingsDialog::showEvent(QShowEvent* event) {
  QDialog::showEvent(event);
  refresh_library();
}

void SettingsDialog::reload_library() {
  const QString current = effects_->currentItem() ? effects_->currentItem()->data(Qt::UserRole).toString() : QString();
  const QSignalBlocker block(effects_);
  effects_->clear();
  infos_ = list_shader_infos();
  for (const auto& info : infos_) {
    QString label = QString::fromStdString(info.title);
    if (info.user) label += tr("  (user)");
    auto* item = new QListWidgetItem(label, effects_);
    item->setData(Qt::UserRole, QString::fromStdString(info.id));
    item->setToolTip(QString::fromStdString(info.description));
  }
  auto* gap = new QListWidgetItem(effects_);  // visual separator
  gap->setFlags(Qt::NoItemFlags);
  gap->setSizeHint(QSize(0, 8));
  auto* classic = new QListWidgetItem(tr("Title Toy (2002) originals"), effects_);
  classic->setData(Qt::UserRole, kClassicId);
  classic->setToolTip(tr("The exact effects of the 2002 Winamp plugin"));
  QFont italic = classic->font();
  italic.setItalic(true);
  classic->setFont(italic);
  for (int i = 0; i < effects_->count(); ++i)
    if (effects_->item(i)->data(Qt::UserRole).toString() == current) effects_->setCurrentRow(i);
}

const ShaderInfo* SettingsDialog::info_for(const std::string& id) const {
  for (const auto& info : infos_)
    if (info.id == id) return &info;
  return nullptr;
}

std::map<std::string, std::string> SettingsDialog::values_for(const Config& c, const std::string& id) {
  std::map<std::string, std::string> values;
  const std::string prefix = id + ".";
  for (const auto& [key, value] : c.effect.shader_params)
    if (key.rfind(prefix, 0) == 0) values[key.substr(prefix.size())] = value;
  return values;
}

void SettingsDialog::sync_options(const Config& c) {
  if (c.effect.classic) {
    effect_title_->setText(tr("Title Toy (2002) originals"));
    library_desc_->setText(tr("The exact effects of the original Winamp plugin, recreated from its code."));
    library_desc_->setVisible(true);
    details_->setCurrentIndex(1);
    reset_options_->setEnabled(false);
    edit_code_->setEnabled(false);
    return;
  }
  const std::string& id = c.effect.shader;
  const ShaderInfo* info = info_for(id);
  effect_title_->setText(info ? QString::fromStdString(info->title) : QString::fromStdString(id));
  library_desc_->setText(info ? QString::fromStdString(info->description) : QString());
  library_desc_->setVisible(info && !info->description.empty());
  details_->setCurrentIndex(0);
  reset_options_->setEnabled(info && !info->params.empty());
  edit_code_->setEnabled(info != nullptr);
  const auto values = values_for(c, id);
  // Rebuild only for a different effect or values changed elsewhere (not mid-drag).
  if (id != options_id_ || values != options_values_) {
    options_id_ = id;
    options_values_ = values;
    options_->set_options(info ? info->params : std::vector<ShaderParam>{}, values);
  }
}

void SettingsDialog::set_option(const std::string& name, const std::string& value) {
  Config c = app_.config();
  if (c.effect.shader.empty()) return;
  c.effect.shader_params[c.effect.shader + "." + name] = value;
  options_values_[name] = value;  // keeps sync_options from rebuilding the panel
  app_.update_config(c);
}

void SettingsDialog::reset_options() {
  Config c = app_.config();
  const std::string prefix = c.effect.shader + ".";
  std::erase_if(c.effect.shader_params, [&](const auto& kv) { return kv.first.rfind(prefix, 0) == 0; });
  app_.update_config(c);  // sync_options sees different values and rebuilds with defaults
}

void SettingsDialog::open_editor(const std::string& id) {
  auto* editor = new ShaderEditor(app_, id);
  connect(editor, &ShaderEditor::saved, this, [this](const std::string&) {
    reload_library();
    options_id_.clear();  // declarations may have changed
    load_from_config();
  });
  editor->show();
}

void SettingsDialog::refresh_status() {
  for (const StatusDisplay& d : app_.controller().status().displays) {
    QLabel* label = d.name == "titlebar" ? titlebar_status_ : d.name == "widget" ? widget_status_
                    : d.name == "tray"   ? tray_status_ : nullptr;
    if (!label) continue;
    QString text;
    if (!d.reason.empty() && d.reason != "switched off") text = QString::fromStdString(d.reason);
    else if (d.visible && d.name == "widget")
      text = tr("Showing at %1×%2, %3 fps%4.").arg(d.rect.w).arg(d.rect.h).arg(d.fps, 0, 'f', 0)
                 .arg(d.reserved ? tr(", its strip reserved") : QString());
    else if (d.visible && d.name == "tray") text = tr("Drawing at %1 fps.").arg(d.fps, 0, 'f', 1);
    label->setText(text);
    label->setVisible(!text.isEmpty());
  }
  const auto s = app_.controller().stats();
  actual_fps_->setText(tr("running at %1 fps, %2 ms per frame").arg(s.fps, 0, 'f', 1).arg(s.render_ms, 0, 'f', 2));
  level_->setValue(static_cast<int>(app_.controller().audio().level * 1000));
  audio_status_->setText(QString::fromStdString(s.audio_status));
  now_playing_->setText(s.now_playing.empty() ? tr("(nothing)") : QString::fromStdString(s.now_playing));
  overlay_status_->setText(QString::fromStdString(s.overlay_status));
  // Only worth showing when something is wrong: the built-in stand-in is being drawn.
  shader_status_->setVisible(s.shader_fallback);
  shader_status_->setStyleSheet(QStringLiteral("color: #e0a040;"));
  shader_status_->setText(tr("OpenGL effects are unavailable, so a basic built-in version of this effect is shown.\n%1")
                              .arg(QString::fromStdString(s.shader_status)));
  // While this window has focus nothing is decorated, so show the last decorated window.
  if (const auto& target = s.target ? s.target : s.last_target) {
    const auto& t = *target;
    target_status_->setText(QStringLiteral("%1%2 — %3x%4 at %5,%6%7")
                                .arg(s.target ? QString() : tr("last: "))
                                .arg(QString::fromStdString(t.app_id))
                                .arg(t.strip.w)
                                .arg(t.strip.h)
                                .arg(t.strip.x)
                                .arg(t.strip.y)
                                .arg(t.csd ? tr(" (app-drawn title bar)") : QString()));
  } else {
    target_status_->setText(tr("(none)"));
  }
}

}  // namespace captionfx
