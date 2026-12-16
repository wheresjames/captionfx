#include "shader_editor.hpp"

#include "app.hpp"
#include "effect_options.hpp"

#include <captionfx/text.hpp>

#include <QCloseEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QMessageBox>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QSplitter>
#include <QTextBlock>
#include <QTextBrowser>
#include <QToolTip>
#include <QVBoxLayout>

#include <fstream>
#include <sstream>

namespace captionfx {
namespace {

std::string read_text(const std::filesystem::path& p) {
  std::ifstream in(p, std::ios::binary);
  std::stringstream ss;
  ss << in.rdbuf();
  return ss.str();
}

/// "My Cool Effect" -> "my_cool_effect"
std::string slug(const std::string& name) {
  std::string out;
  for (char c : name) {
    if (std::isalnum(static_cast<unsigned char>(c))) out += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    else if (!out.empty() && out.back() != '_') out += '_';
  }
  while (!out.empty() && out.back() == '_') out.pop_back();
  return out.empty() ? "effect" : out;
}

/// Replaces (or adds) the "// @name" line.
std::string with_name(const std::string& source, const std::string& name) {
  static const QRegularExpression re(QStringLiteral("^//\\s*@name\\b.*$"), QRegularExpression::MultilineOption);
  QString text = QString::fromStdString(source);
  const QString line = QStringLiteral("// @name ") + QString::fromStdString(name);
  if (re.match(text).hasMatch()) text.replace(re, line);
  else text = line + QStringLiteral("\n") + text;
  return text.toStdString();
}

std::map<int, QString> parse_errors(const std::string& log) {
  std::map<int, QString> errors;
  for (const auto& [line, message] : parse_shader_errors(log)) errors[line] = QString::fromStdString(message);
  return errors;
}

const char* kReference = R"(
<h3>Writing an effect</h3>
<p>Define <code>void mainImage(out vec4 fragColor, in vec2 fragCoord)</code>.
<code>fragCoord</code> is in pixels from the <b>bottom-left</b> of the title strip.
Changes compile while typing; the preview uses live audio.</p>
<table cellspacing="4">
<tr><td><code>iResolution</code></td><td>strip size in pixels (xy)</td></tr>
<tr><td><code>iTime</code>, <code>iTimeDelta</code>, <code>iFrame</code></td><td>seconds, frame time, frame count</td></tr>
<tr><td><code>iChannel0</code></td><td>audio: <code>texture(iChannel0, vec2(x, 0.25)).r</code> is the spectrum (0..1, bass on the left);
<code>vec2(x, 0.75)</code> the waveform (0.5 = silence)</td></tr>
<tr><td><code>iChannel1</code></td><td>the previous frame, for trails and fades</td></tr>
<tr><td><code>cfxLevel</code>, <code>cfxPeak</code></td><td>loudness 0..1, peak hold</td></tr>
<tr><td><code>cfxBeat</code>, <code>cfxBeats</code></td><td>1 on a beat fading to 0; beat count</td></tr>
<tr><td><code>cfxExcite</code></td><td>excitement 0..1, as in Title Toy: loudness against the song's recent level
(soft passages low, big ones high)</td></tr>
<tr><td><code>cfxShock</code>, <code>cfxShocks</code></td><td>1 as a hard hit rises past the top, then a quick fade; shock count
(Title Toy's white flash)</td></tr>
<tr><td><code>cfxMood(e)</code></td><td>Title Toy's colours for an excitement: cool green when calm, red when hot,
white on a shock &mdash; e.g. <code>cfxMood(cfxExcite)</code></td></tr>
<tr><td><code>cfxEnergy</code>, <code>cfxBrightness</code>, <code>cfxRoughness</code>, <code>cfxPunch</code>, <code>cfxPulse</code></td>
<td>the song's mood, <code>vec2(fast, slow)</code> 0..1: calm/intense, warm/bright, tonal/noisy, squashed/punchy,
sparse/driving (<code>// @needs mood</code>)</td></tr>
<tr><td><code>cfxTempo</code>, <code>cfxTempoConfidence</code>, <code>cfxBeatPhase</code></td><td>BPM, 0..1, 0 on each beat
rising to 1 (<code>// @needs tempo</code>)</td></tr>
<tr><td><code>cfxSpeech</code></td><td>someone talking, 0..1 (<code>// @needs speech</code>)</td></tr>
<tr><td><code>cfxBuild</code>, <code>cfxDrop</code>, <code>cfxDrops</code>, <code>cfxSection</code></td><td>build-up 0..1, drop flash and
count, section counter (<code>// @needs sections</code>)</td></tr>
<tr><td><code>#include "mood.glsl"</code></td><td>the mood plus the standard Mood colours / Mood strength options and
<code>cfx_mood_intensity()</code> (one overall calm..intense), <code>cfx_mood_color()</code>, <code>cfx_mood_tint(own)</code>,
<code>cfx_mood_speed()</code>, <code>cfx_mood_calm()</code></td></tr>
<tr><td><code>cfxAccent</code></td><td>desktop accent colour</td></tr>
<tr><td><code>cfxTitleArea</code></td><td>where the title text sits (x, y, w, h)</td></tr>
<tr><td><code>cfxScale</code></td><td>device-pixel ratio</td></tr>
<tr><td><code>cfxBackground</code></td><td>the global <i>Draw background</i>: when false, draw only the foreground (with alpha)</td></tr>
<tr><td><code>cfxLight(light, bg)</code>, <code>cfxLightOf(prev)</code></td><td>light over a background, or just the light
as alpha when <code>cfxBackground</code> is off; the light back from <code>iChannel1</code></td></tr>
<tr><td><code>cfxScene(color, back, coverage, light)</code></td><td>a scene painted over <code>back</code> with <code>mix()</code>:
without a background, only what covers it (<code>coverage</code>) and the glow (<code>light</code>)</td></tr>
<tr><td><code>cfxHash(x)</code>, <code>cfxHash2(p)</code></td><td>random 0..1 from a float, vec2 or vec3; stays random
for the large, ever-growing inputs that time gives (a <code>fract(sin(x)*43758.5)</code> hash turns into stripes)</td></tr>
<tr><td><code>cfxIntensity()</code></td><td>overall calm (0) .. intense (1); needs <code>// @needs mood speech</code></td></tr>
</table>
<h3>Options</h3>
<p>Comment lines become controls in Settings:</p>
<pre>// @name My Effect
// @description One line shown under the effect name.
// @param speed 0.0 3.0 1.0 "Speed"     // slider: uniform float speed;
// @color tint #40c0ff "Colour"          // colour: uniform vec3 tint;
// @toggle flash 1 "Flash on beats"      // checkbox: uniform bool flash;
// @choice style "Bars|Dots|Wave" 0 "Style" // drop-down: uniform int style; (0, 1, 2)</pre>
<h3>Memory, title and shared code</h3>
<p><code>cfxPrevState(fragCoord)</code> is what this pixel stored last frame; assign
<code>cfxState = vec4(...)</code> to remember something (peaks, particles).
<code>texture(cfxTitleMask, fragCoord / iResolution.xy).r</code> is the title text coverage;
add <code>// @titletext</code> if the effect draws the title itself.
<code>#include "palette.glsl"</code> adds the shared Colours and Trail options and functions
(<code>cfx_palette(t)</code>, <code>cfx_trail(fragCoord)</code>, <code>cfx_hash</code>, <code>cfx_hsv</code>).</p>
)";

}  // namespace

// ---------------------------------------------------------------------------
// Highlighter

GlslHighlighter::GlslHighlighter(QTextDocument* doc, bool dark) : QSyntaxHighlighter(doc) {
  auto fmt = [](const QColor& c, bool bold = false, bool italic = false) {
    QTextCharFormat f;
    f.setForeground(c);
    if (bold) f.setFontWeight(QFont::Bold);
    f.setFontItalic(italic);
    return f;
  };
  const QColor keyword = dark ? QColor(0xc6, 0x78, 0xdd) : QColor(0x80, 0x20, 0xa0);
  const QColor type = dark ? QColor(0x56, 0xb6, 0xc2) : QColor(0x00, 0x70, 0x80);
  const QColor builtin = dark ? QColor(0x61, 0xaf, 0xef) : QColor(0x10, 0x50, 0xc0);
  const QColor input = dark ? QColor(0xe5, 0xc0, 0x7b) : QColor(0x98, 0x60, 0x00);
  const QColor number = dark ? QColor(0xd1, 0x9a, 0x66) : QColor(0xa0, 0x40, 0x00);
  const QColor preproc = dark ? QColor(0x98, 0xc3, 0x79) : QColor(0x30, 0x80, 0x20);
  auto words = [&](const char* list, const QTextCharFormat& f) {
    rules_.push_back({QRegularExpression(QStringLiteral("\\b(%1)\\b").arg(QString::fromLatin1(list))), f});
  };
  words("if|else|for|while|do|return|break|continue|discard|switch|case|default|const|in|out|inout|uniform|"
        "struct|precision|highp|mediump|lowp|true|false",
        fmt(keyword, true));
  words("void|bool|int|uint|float|[biu]?vec[234]|mat[234](x[234])?|sampler2D|sampler3D|samplerCube", fmt(type));
  words("abs|sign|floor|ceil|trunc|round|fract|mod|modf|min|max|clamp|mix|step|smoothstep|length|distance|dot|"
        "cross|normalize|reflect|refract|pow|exp|log|exp2|log2|sqrt|inversesqrt|sin|cos|tan|asin|acos|atan|"
        "sinh|cosh|tanh|radians|degrees|texture|texelFetch|textureSize|dFdx|dFdy|fwidth|any|all|not|"
        "lessThan|greaterThan|equal|transpose|inverse|determinant",
        fmt(builtin));
  words("iResolution|iTime|iTimeDelta|iFrame|iChannel0|iChannel1|cfx[A-Za-z]+|mainImage|fragColor|fragCoord",
        fmt(input, true));
  rules_.push_back({QRegularExpression(QStringLiteral("\\b\\d+\\.?\\d*([eE][-+]?\\d+)?[fu]?\\b|\\.\\d+\\b")), fmt(number)});
  rules_.push_back({QRegularExpression(QStringLiteral("^\\s*#.*$")), fmt(preproc)});
  comment_ = fmt(dark ? QColor(0x7f, 0x84, 0x8e) : QColor(0x70, 0x70, 0x70), false, true);
  directive_ = fmt(preproc, true, true);
}

void GlslHighlighter::highlightBlock(const QString& text) {
  for (const Rule& rule : rules_) {
    for (auto it = rule.pattern.globalMatch(text); it.hasNext();) {
      const auto m = it.next();
      setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), rule.format);
    }
  }
  // Comments last so they win; /* */ spans lines through the block state.
  int start = previousBlockState() == 1 ? 0 : -1;
  int pos = 0;
  setCurrentBlockState(0);
  while (pos < text.size()) {
    if (start >= 0) {
      const int end = static_cast<int>(text.indexOf(QStringLiteral("*/"), pos));
      if (end < 0) {
        setFormat(start, static_cast<int>(text.size()) - start, comment_);
        setCurrentBlockState(1);
        return;
      }
      setFormat(start, end + 2 - start, comment_);
      pos = end + 2;
      start = -1;
      continue;
    }
    const int line = static_cast<int>(text.indexOf(QStringLiteral("//"), pos));
    const int block = static_cast<int>(text.indexOf(QStringLiteral("/*"), pos));
    if (line >= 0 && (block < 0 || line < block)) {
      const bool option = text.indexOf(QRegularExpression(QStringLiteral("//\\s*@(name|description|param|color|toggle|choice|titletext)\\b")), line) == line;
      setFormat(line, static_cast<int>(text.size()) - line, option ? directive_ : comment_);
      return;
    }
    if (block < 0) return;
    start = block;
    pos = block + 2;
  }
  if (start >= 0) {
    setFormat(start, static_cast<int>(text.size()) - start, comment_);
    setCurrentBlockState(1);
  }
}

// ---------------------------------------------------------------------------
// Code view

namespace {
class Margin : public QWidget {
 public:
  explicit Margin(CodeView* view) : QWidget(view), view_(view) {}
  QSize sizeHint() const override { return {view_->margin_width(), 0}; }

 protected:
  void paintEvent(QPaintEvent* event) override { view_->paint_margin(event); }

 private:
  CodeView* view_;
};
}  // namespace

CodeView::CodeView(QWidget* parent) : QPlainTextEdit(parent) {
  margin_ = new Margin(this);
  setFont(QFontDatabase::systemFont(QFontDatabase::FixedFont));
  setLineWrapMode(QPlainTextEdit::NoWrap);
  setTabStopDistance(fontMetrics().horizontalAdvance(QLatin1Char(' ')) * 2);
  connect(this, &QPlainTextEdit::blockCountChanged, this, &CodeView::update_margin_width);
  connect(this, &QPlainTextEdit::updateRequest, this, &CodeView::update_margin);
  connect(this, &QPlainTextEdit::cursorPositionChanged, this, &CodeView::refresh_selections);
  update_margin_width();
}

int CodeView::margin_width() const {
  int digits = 1;
  for (int n = std::max(1, blockCount()); n >= 10; n /= 10) ++digits;
  return 10 + fontMetrics().horizontalAdvance(QLatin1Char('9')) * std::max(3, digits);
}

void CodeView::update_margin_width() { setViewportMargins(margin_width(), 0, 0, 0); }

void CodeView::update_margin(const QRect& rect, int dy) {
  if (dy) margin_->scroll(0, dy);
  else margin_->update(0, rect.y(), margin_->width(), rect.height());
}

void CodeView::resizeEvent(QResizeEvent* event) {
  QPlainTextEdit::resizeEvent(event);
  const QRect cr = contentsRect();
  margin_->setGeometry(QRect(cr.left(), cr.top(), margin_width(), cr.height()));
}

void CodeView::paint_margin(QPaintEvent* event) {
  QPainter p(margin_);
  p.fillRect(event->rect(), palette().alternateBase());
  QTextBlock block = firstVisibleBlock();
  int number = block.blockNumber() + 1;
  int top = static_cast<int>(blockBoundingGeometry(block).translated(contentOffset()).top());
  int bottom = top + static_cast<int>(blockBoundingRect(block).height());
  while (block.isValid() && top <= event->rect().bottom()) {
    if (block.isVisible() && bottom >= event->rect().top()) {
      const bool error = errors_.count(number) > 0;
      if (error) p.fillRect(0, top, margin_->width(), fontMetrics().height(), QColor(200, 40, 40, 160));
      p.setPen(error ? Qt::white : palette().color(QPalette::PlaceholderText));
      p.drawText(0, top, margin_->width() - 5, fontMetrics().height(), Qt::AlignRight, QString::number(number));
    }
    block = block.next();
    top = bottom;
    bottom = top + static_cast<int>(blockBoundingRect(block).height());
    ++number;
  }
}

void CodeView::set_errors(std::map<int, QString> errors) {
  errors_ = std::move(errors);
  refresh_selections();
  margin_->update();
}

void CodeView::refresh_selections() {
  QList<QTextEdit::ExtraSelection> selections;
  QTextEdit::ExtraSelection current;  // subtle current-line band
  current.format.setBackground(palette().color(QPalette::AlternateBase));
  current.format.setProperty(QTextFormat::FullWidthSelection, true);
  current.cursor = textCursor();
  current.cursor.clearSelection();
  selections.append(current);
  for (const auto& [line, message] : errors_) {
    const QTextBlock block = document()->findBlockByNumber(line - 1);
    if (!block.isValid()) continue;
    QTextEdit::ExtraSelection sel;
    sel.format.setUnderlineStyle(QTextCharFormat::WaveUnderline);
    sel.format.setUnderlineColor(QColor(230, 50, 50));
    sel.cursor = QTextCursor(block);
    sel.cursor.movePosition(QTextCursor::EndOfBlock, QTextCursor::KeepAnchor);
    selections.append(sel);
  }
  setExtraSelections(selections);
}

bool CodeView::event(QEvent* event) {
  if (event->type() == QEvent::ToolTip) {
    auto* help = static_cast<QHelpEvent*>(event);
    const QPoint inViewport = viewport()->mapFrom(this, help->pos());
    const int line = cursorForPosition(inViewport).blockNumber() + 1;
    const bool overMargin = help->pos().x() < margin_width();
    const int marginLine =
        overMargin ? cursorForPosition(QPoint(0, inViewport.y())).blockNumber() + 1 : line;
    if (auto it = errors_.find(marginLine); it != errors_.end()) QToolTip::showText(help->globalPos(), it->second, this);
    else QToolTip::hideText();
    return true;
  }
  return QPlainTextEdit::event(event);
}

// ---------------------------------------------------------------------------
// Preview

EditorPreview::EditorPreview(App& app, QWidget* parent) : QWidget(parent), app_(app) {
  setMinimumHeight(56);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
  renderer_ = make_shader_renderer(&unavailable_);
  timer_.setTimerType(Qt::PreciseTimer);
  connect(&timer_, &QTimer::timeout, this, qOverload<>(&QWidget::update));
  timer_.start(16);
}

bool EditorPreview::compile(const std::string& source, std::string* error) {
  if (!renderer_) {
    if (error) *error = unavailable_;
    return false;
  }
  // A failed load keeps the previous program, so the preview never goes blank while typing.
  const bool ok = renderer_->load(source, error);
  if (ok) {
    compiled_ = true;
    time_ = 0.0;
    frame_ = 0;
  }
  return ok;
}

void EditorPreview::paintEvent(QPaintEvent*) {
  QPainter p(this);
  const qreal dpr = devicePixelRatioF();
  const QRect bar(6, 6, width() - 12, 36);
  p.fillRect(rect(), palette().window());
  p.fillRect(bar, QColor(30, 31, 40));
  if (renderer_ && compiled_) {
    const AudioFrame audio = app_.controller().audio();
    if (audio.beat_count != beats_seen_) beat_ = 1.0f;
    beats_seen_ = audio.beat_count;
    const float dt = timer_.interval() / 1000.0f;
    beat_ *= std::pow(0.5f, dt / 0.15f);
    time_ += dt;
    ShaderInputs in;
    in.width = static_cast<int>(bar.width() * dpr);
    in.height = static_cast<int>(bar.height() * dpr);
    in.time = static_cast<float>(time_);
    in.dt = dt;
    in.frame = frame_++;
    fill_shader_audio(audio, in);
    in.beat = beat_;
    in.accent = app_.controller().accent();
    in.title_area = {in.width / 4, 0, in.width / 2, in.height};
    in.scale = static_cast<float>(dpr);
    in.params = values_;
    // A sample title for effects that use cfxTitleMask.
    if (TextRenderer* text = app_.controller().text(); text && title_mask_.empty()) {
      title_mask_ = text->render("Window Title", in.height * 0.5f, true);
    }
    in.title_mask = &title_mask_;
    in.title_x = (in.width - title_mask_.width) / 2;
    in.title_y = (in.height - title_mask_.height) / 2;
    in.title_generation = static_cast<std::uint64_t>(in.width) << 32 | static_cast<std::uint64_t>(in.height);
    std::string error;
    if (renderer_->render(in, surface_, &error)) {
      pixels_.resize(static_cast<size_t>(surface_.width()) * surface_.height());
      surface_.to_argb32(pixels_);
      QImage image(reinterpret_cast<const uchar*>(pixels_.data()), surface_.width(), surface_.height(),
                   surface_.width() * 4, QImage::Format_ARGB32_Premultiplied);
      image.setDevicePixelRatio(dpr);
      p.drawImage(bar.topLeft(), image);
    }
  }
  QFont f = font();
  f.setBold(true);
  p.setFont(f);
  p.setPen(Qt::white);
  p.drawText(bar, Qt::AlignCenter, tr("Window Title"));
  if (!renderer_) {
    p.setPen(palette().color(QPalette::PlaceholderText));
    p.drawText(rect().adjusted(8, 44, -8, 0), Qt::AlignLeft | Qt::AlignTop,
               tr("Preview unavailable: %1").arg(QString::fromStdString(unavailable_)));
  }
}

// ---------------------------------------------------------------------------
// Editor window

ShaderEditor::ShaderEditor(App& app, const std::string& id, QWidget* parent) : QDialog(parent), app_(app) {
  setAttribute(Qt::WA_DeleteOnClose);
  setWindowIcon(app_icon());
  resize(1100, 720);

  auto* new_button = new QPushButton(tr("New"));
  save_ = new QPushButton(tr("Save"));
  auto* copy_button = new QPushButton(tr("Save as copy..."));
  auto* revert_button = new QPushButton(tr("Revert"));
  auto* use_button = new QPushButton(tr("Use this effect"));
  auto* help_button = new QPushButton(tr("Reference"));
  help_button->setCheckable(true);
  save_->setShortcut(QKeySequence::Save);
  connect(new_button, &QPushButton::clicked, this, [this] {
    if (confirm_discard()) new_effect();
  });
  connect(save_, &QPushButton::clicked, this, [this] { save(); });
  connect(copy_button, &QPushButton::clicked, this, [this] { save_as_copy(); });
  connect(revert_button, &QPushButton::clicked, this, &ShaderEditor::revert);
  connect(use_button, &QPushButton::clicked, this, &ShaderEditor::use_effect);

  location_ = new QLabel;
  location_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  auto* toolbar = new QHBoxLayout;
  for (QPushButton* b : {new_button, save_, copy_button, revert_button, use_button}) toolbar->addWidget(b);
  toolbar->addStretch();
  toolbar->addWidget(help_button);

  code_ = new CodeView;
  const bool dark = palette().color(QPalette::Base).lightness() < 128;
  highlighter_ = new GlslHighlighter(code_->document(), dark);

  preview_ = new EditorPreview(app_);
  options_ = new EffectOptionsPanel;
  connect(options_, &EffectOptionsPanel::option_changed, this, [this](const std::string& name, const std::string& v) {
    values_[name] = v;
    preview_->set_values(values_);
  });
  status_ = new QLabel;
  status_->setWordWrap(true);
  status_->setTextInteractionFlags(Qt::TextSelectableByMouse);
  help_ = new QTextBrowser;
  help_->setHtml(QString::fromUtf8(kReference));
  help_->setVisible(false);
  connect(help_button, &QPushButton::toggled, help_, &QWidget::setVisible);

  auto* side = new QWidget;
  auto* side_layout = new QVBoxLayout(side);
  side_layout->addWidget(new QLabel(tr("<b>Preview</b> (live audio)")));
  side_layout->addWidget(preview_);
  side_layout->addWidget(new QLabel(tr("<b>Options</b> (preview only; set the saved values in Settings)")));
  side_layout->addWidget(options_);
  side_layout->addWidget(status_);
  side_layout->addWidget(help_, 1);
  side_layout->addStretch();

  auto* split = new QSplitter;
  split->addWidget(code_);
  split->addWidget(side);
  split->setStretchFactor(0, 3);
  split->setStretchFactor(1, 2);

  auto* layout = new QVBoxLayout(this);
  layout->addLayout(toolbar);
  layout->addWidget(location_);
  layout->addWidget(split, 1);

  compile_timer_.setSingleShot(true);
  compile_timer_.setInterval(400);
  connect(&compile_timer_, &QTimer::timeout, this, &ShaderEditor::recompile);
  connect(code_, &QPlainTextEdit::textChanged, this, [this] {
    compile_timer_.start();
    update_title();
  });

  if (id.empty()) new_effect();
  else open_effect(id);
}

void ShaderEditor::open_effect(const std::string& id) {
  const auto path = find_shader(id);
  if (path.empty()) return new_effect();
  const ShaderInfo info = read_shader_info(path);
  id_ = info.id;
  path_ = path;
  user_file_ = info.user;
  title_ = info.title;
  saved_text_ = read_text(path);
  // Start from the values the user configured for this effect.
  values_.clear();
  const std::string prefix = id_ + ".";
  for (const auto& [key, value] : app_.config().effect.shader_params)
    if (key.rfind(prefix, 0) == 0) values_[key.substr(prefix.size())] = value;
  code_->setPlainText(QString::fromStdString(saved_text_));
  offer_draft();
  recompile();
  update_title();
}

void ShaderEditor::new_effect() {
  id_.clear();
  path_.clear();
  user_file_ = false;
  title_.clear();
  saved_text_.clear();
  values_.clear();
  code_->setPlainText(QString::fromStdString(new_shader_template("My Effect")));
  saved_text_ = code_->toPlainText().toStdString();  // the template: nothing to lose yet
  offer_draft();
  recompile();
  update_title();
}

void ShaderEditor::recompile() {
  const std::filesystem::path dir = path_.empty() ? user_shader_dir() : path_.parent_path();
  std::string include_error;
  const std::string source = expand_shader_includes(code_->toPlainText().toStdString(), dir, &include_error);
  std::string error;
  bool ok = preview_->compile(source, &error);
  if (!include_error.empty()) {
    ok = false;
    error = include_error + error;
  }
  code_->set_errors(ok ? std::map<int, QString>{} : parse_errors(error));
  if (ok) {
    status_->setText(tr("Compiled. %1 option(s).").arg(parse_shader_params(source).size()));
    status_->setStyleSheet(QString());
  } else {
    status_->setText(tr("Does not compile (the preview keeps showing the last working version):\n%1")
                         .arg(QString::fromStdString(error)));
    status_->setStyleSheet(QStringLiteral("color: #e05050;"));
  }
  // Rebuild the controls only when the declarations change, so sliders keep focus.
  const auto declared = parse_shader_params(source);
  bool same = declared.size() == declared_.size();
  for (size_t i = 0; same && i < declared.size(); ++i)
    same = declared[i].name == declared_[i].name && declared[i].type == declared_[i].type &&
           declared[i].label == declared_[i].label && declared[i].min == declared_[i].min &&
           declared[i].max == declared_[i].max;
  if (!same) {
    declared_ = declared;
    options_->set_options(declared_, values_);
  }
  preview_->set_values(values_);
}

bool ShaderEditor::write_file(const std::filesystem::path& path) {
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  const std::string text = code_->toPlainText().toStdString();
  out << text;
  if (!out) {
    QMessageBox::warning(this, tr("Save effect"), tr("Cannot write %1").arg(QString::fromStdString(path.string())));
    return false;
  }
  saved_text_ = text;
  title_ = read_shader_info(path).title;  // once per save, not per keystroke
  std::filesystem::remove(draft_path(), ec);  // saved: no draft to offer any more
  update_title();
  return true;
}

bool ShaderEditor::save() {
  if (!user_file_) return save_as_copy();  // bundled effects are read-only
  if (!write_file(path_)) return false;
  emit saved(id_);
  return true;
}

bool ShaderEditor::save_as_copy() {
  const QString base = QString::fromStdString(title_);
  bool ok = false;
  const QString name = QInputDialog::getText(this, tr("Save as copy"), tr("Effect name:"), QLineEdit::Normal,
                                             path_.empty() ? tr("My Effect") : tr("%1 (my version)").arg(base), &ok)
                           .trimmed();
  if (!ok || name.isEmpty()) return false;
  const auto dir = user_shader_dir();
  std::string id = slug(name.toStdString());
  std::error_code ec;
  for (int n = 2; std::filesystem::exists(dir / (id + ".glsl"), ec); ++n) id = slug(name.toStdString()) + "_" + std::to_string(n);
  const std::string text = with_name(code_->toPlainText().toStdString(), name.toStdString());
  code_->setPlainText(QString::fromStdString(text));
  path_ = dir / (id + ".glsl");
  id_ = id;
  user_file_ = true;
  if (!write_file(path_)) return false;
  emit saved(id_);
  return true;
}

void ShaderEditor::revert() {
  if (code_->toPlainText().toStdString() == saved_text_) return;
  if (QMessageBox::question(this, tr("Revert"), tr("Discard the changes?")) != QMessageBox::Yes) return;
  if (path_.empty()) new_effect();
  else code_->setPlainText(QString::fromStdString(saved_text_));
}

void ShaderEditor::use_effect() {
  if (id_.empty() || code_->toPlainText().toStdString() != saved_text_) {
    if (QMessageBox::question(this, tr("Use this effect"), tr("Save the effect first?")) != QMessageBox::Yes || !save())
      return;
  }
  Config c = app_.config();
  c.effect.shader = id_;
  c.effect.classic = false;
  app_.update_config(c);
}

void ShaderEditor::update_title() {
  const bool dirty = code_->toPlainText().toStdString() != saved_text_;
  const QString name = id_.empty() ? tr("New effect") : QString::fromStdString(title_);
  setWindowTitle(tr("Edit Effect - %1%2").arg(name, dirty ? QStringLiteral(" *") : QString()));
  if (path_.empty()) location_->setText(tr("Not saved yet. Save stores it in %1").arg(QString::fromStdString(user_shader_dir().string())));
  else if (!user_file_)
    location_->setText(tr("Read-only (not in the user effects folder): Save creates an editable copy. %1")
                           .arg(QString::fromStdString(path_.string())));
  else location_->setText(QString::fromStdString(path_.string()));
}

bool ShaderEditor::dirty() const { return code_->toPlainText().toStdString() != saved_text_; }

std::filesystem::path ShaderEditor::draft_path() const {
  // Beside the config this CaptionFX uses (--config), so test setups keep theirs apart.
  return app_.config_path().parent_path() / "drafts" / ((id_.empty() ? std::string("new") : id_) + ".glsl");
}

void ShaderEditor::save_draft() {
  if (!dirty()) return;
  const auto path = draft_path();
  std::error_code ec;
  std::filesystem::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary | std::ios::trunc);
  out << code_->toPlainText().toStdString();
}

void ShaderEditor::offer_draft() {
  const auto path = draft_path();
  std::error_code ec;
  if (!std::filesystem::exists(path, ec)) return;
  const std::string draft = read_text(path);
  std::filesystem::remove(path, ec);  // offered once
  if (draft.empty() || draft == code_->toPlainText().toStdString()) return;
  if (QMessageBox::question(this, tr("Unsaved changes"),
                            tr("CaptionFX quit while this effect had unsaved changes. Restore them?")) ==
      QMessageBox::Yes)
    code_->setPlainText(QString::fromStdString(draft));  // unsaved again, until saved
}

bool ShaderEditor::confirm_discard() {
  if (!dirty()) return true;
  const auto answer = QMessageBox::question(this, tr("Unsaved changes"), tr("Save the changes first?"),
                                            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
  if (answer == QMessageBox::Save) return save();
  return answer == QMessageBox::Discard;
}

void ShaderEditor::closeEvent(QCloseEvent* event) {
  if (confirm_discard()) event->accept();
  else event->ignore();
}

}  // namespace captionfx
