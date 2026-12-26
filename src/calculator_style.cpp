#include "calculator_style.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QAbstractButton>
#include <QEvent>
#include <QFontMetrics>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QVariant>

namespace {
class ButtonMetrics : public QObject
{
public:
    explicit ButtonMetrics(QAbstractButton *button) : QObject(button), m_button(button)
    {
        setObjectName(QStringLiteral("calculatorButtonMetrics"));
        button->installEventFilter(this);
        updateMetrics();
    }
    void updateMetrics()
    {
        const QFontMetrics metrics(m_button->font());
        const bool compact = m_button->property("compact").toBool();
        m_button->setFixedHeight(compact ? qMax(28, metrics.height() + 10)
                                         : qMax(34, metrics.height() + 16));
    }
protected:
    bool eventFilter(QObject *object, QEvent *event) override
    {
        if (event->type() == QEvent::FontChange || event->type() == QEvent::StyleChange) updateMetrics();
        return QObject::eventFilter(object, event);
    }
private:
    QAbstractButton *m_button;
};

}

QColor CalculatorStyle::blend(const QColor &base, const QColor &ink, int percent)
{
    return QColor((base.red() * (100 - percent) + ink.red() * percent) / 100,
                  (base.green() * (100 - percent) + ink.green() * percent) / 100,
                  (base.blue() * (100 - percent) + ink.blue() * percent) / 100);
}

void CalculatorStyle::prepareButton(QAbstractButton *button)
{
    button->ensurePolished();
    if (auto *metrics = button->findChild<ButtonMetrics *>(QStringLiteral("calculatorButtonMetrics"), Qt::FindDirectChildrenOnly))
        metrics->updateMetrics();
    else
        new ButtonMetrics(button);
}

void CalculatorStyle::applyPlaceholderColor(QWidget *editor, const QPalette &source)
{
    // Qt 5.15.2 下深层输入框可能沿用系统的浅色主题占位色。样式表生效后单独设置该角色。
    auto colors = editor->palette();
    colors.setColor(QPalette::PlaceholderText, blend(source.color(QPalette::Base), source.color(QPalette::Text), 68));
    editor->setPalette(colors);
}

QPalette CalculatorStyle::palette(const QPalette &source)
{
    QPalette colors = source;
    const QColor background = source.color(QPalette::Window);
    const QColor text = source.color(QPalette::Text);
    colors.setColor(QPalette::WindowText, text);
    colors.setColor(QPalette::Button, blend(background, text, 5));
    colors.setColor(QPalette::ButtonText, text);
    colors.setColor(QPalette::AlternateBase, blend(source.color(QPalette::Base), text, 5));
    colors.setColor(QPalette::Disabled, QPalette::ButtonText, blend(background, text, 45));
    colors.setColor(QPalette::Disabled, QPalette::Text, blend(background, text, 45));
    return colors;
}

QPalette CalculatorStyle::surfacePalette(const QWidget *widget)
{
    // 样式表可能使深层自绘控件退回应用默认调色板。只取当前计算器或工具窗口的配色。
    while (!widget->isWindow() && widget->objectName() != QStringLiteral("calctabddPage"))
        widget = widget->parentWidget();
    return widget->palette();
}

QString CalculatorStyle::sheet(const QPalette &source, const QFont &font)
{
    const QPalette colors = palette(source);
    const QColor background = colors.color(QPalette::Window);
    const QColor base = colors.color(QPalette::Base);
    const QColor text = colors.color(QPalette::Text);
    const QColor accent = colors.color(QPalette::Highlight);
    const bool dark = background.lightness() < 128;
    const QColor accentInk = dark ? blend(accent, Qt::white, 40) : accent.darker(138);
    const QColor canvas = dark ? blend(background, Qt::black, 22)
                               : blend(blend(background, Qt::white, 63), accent, 5);
    // 所有控件共用同一组色值；颜色来自所属窗口，不设置全局应用样式。
    QString css = QStringLiteral(R"(
        QDialog, QLabel, QPushButton, QToolButton, QMenu, QLineEdit, QComboBox, QTabBar, QTextBrowser { font-size: @uiSize; }
        QLabel#calculatorTitle, QLabel#confirmationTitle { font-size: @titleSize; font-weight: bold; }
        RecordText#recordFormula { font-size: @formulaSize; }
        RecordText#recordResult[error="false"] { font-size: @resultSize; font-weight: bold; }
        QDialog, QWidget#calctabddPage { background: @window; color: @text; }
        QLabel { color: @text; background: transparent; }
        RecordText#recordFormula, RecordText#recordResult, RecordText#recordHex,
        RecordText#recordBin, RecordText#recordOct { color: @text; background: transparent; border: none; padding: 0; margin: 0; }
        RecordText#recordSources { color: @muted; background: transparent; border: none; padding: 0; margin: 0; }
        QLabel#recordCount, QLabel#recordNumber,
        QLabel#emptyHistory, QLabel#helpMatchCount, QLabel#confirmationDetails, QLabel#clearSessionDetails,
        QLabel#sessionSaveStatus, QLabel#programmerHint { color: @muted; }
        QFrame#sessionStatusBar { background: transparent; border-bottom: 1px solid @border; }
        QFrame#sessionStatusBar[error="true"] { border-bottom-color: @errorBorder; }
        QLabel#sessionSaveStatus { border: none; background: transparent; }
        QLabel#sessionSaveStatus[error="true"] { color: @error; }
        QToolButton#closeSessionStatusButton {
            background: transparent; color: @muted; border: 1px solid transparent;
            border-radius: 4px; padding: 1px 6px; font-weight: bold;
        }
        QToolButton#closeSessionStatusButton:hover { background: @hover; border-color: @border; color: @text; }
        QToolButton#sessionButton[active="true"] { border-color: @accentBorder; background: @accentSoft; }
        QToolButton#sessionButton[error="true"] { color: @error; border-color: @errorBorder; background: @errorBackground; }
        QLabel#recordCount, QLabel#inputHints, QLabel#submitShortcut {
            color: @muted; font-size: @captionSize; padding: 2px 4px;
        }
        QLabel#answerBadge {
            background: @accentSoft; color: @accentInk; border: 1px solid transparent;
            border-radius: 6px; padding: 3px 10px; font-size: @captionSize; font-weight: bold;
        }
        QLabel#answerBadge:hover { border-color: @accent; }
        QLabel#recordNumber {
            color: @muted; padding: 1px 4px; font-size: @captionSize;
        }
        QLabel#recordModeBadge {
            color: @accentInk; font-size: @captionSize; font-weight: bold; padding: 1px 0;
        }
        QLabel#recordStatusBadge {
            background: @errorBackground; color: @error; border: 1px solid @errorBorder;
            border-radius: 4px; padding: 1px 7px; font-size: @captionSize; font-weight: bold;
        }
        RecordText#recordCustomMeta {
            background: transparent; color: @muted; border: none; padding: 0; font-size: @captionSize;
        }
        QLabel#customDefinitionLabel, QLabel#parameterSectionLabel {
            color: @text; font-weight: bold; font-size: @captionSize;
        }
        QLabel#customDefinitionStateBadge {
            background: @accentSoft; color: @muted; border: 1px solid @accentBorder;
            border-radius: 4px; padding: 1px 7px; font-size: @captionSize;
        }
        QLabel#customDefinitionStateBadge[pending="true"] {
            background: @warningBackground; color: @warningText; border: 1px solid @warningBorder; font-weight: bold;
        }
        QLabel#historyRecallBadge {
            background: @hover; color: @muted; border: 1px solid @quietBorder;
            border-radius: 4px; padding: 1px 8px; font-size: @captionSize;
        }
        QLabel#emptyHistory { color: @text; padding: 2px 10px; }
        QPushButton#useExample, QPushButton#openCalculatorTool {
            background: @accentSoft; border-color: @accentBorder; color: @accentInk;
            border-radius: 8px; font-weight: bold;
        }
        QPushButton#useExample:hover, QPushButton#openCalculatorTool:hover,
        QPushButton#useExample:focus, QPushButton#openCalculatorTool:focus {
            background: @accentSoft; border-color: @accent;
        }
        QFrame#calculatorHeader { background: @base; border-bottom: 1px solid @border; }
        QScrollArea#formulaComposerScroll { background: @base; border: none; }
        QFrame#formulaComposer { background: @base; border-top: 1px solid @border; }
        QFrame#modeSwitcher { background: @quietBg; border: 1px solid @quietBorder; border-radius: 9px; }
        QScrollArea#calculationHistory, QWidget#historyCanvas { background: @canvas; border: none; }
        QFrame#calculationRecord {
            background: @paper; border: 1px solid @quietBorder; border-radius: 10px;
        }
        QFrame#calculationRecord[latest="true"] {
            background: @latest; border-color: @accentBorder; border-left: 4px solid @accent;
        }
        QFrame#calculationRecord[latest="true"] RecordText#recordResult[error="false"],
        QFrame#calculationRecord[latest="true"] QLabel#recordNumber { color: @accentInk; }
        QFrame#calculationRecord[error="true"] {
            background: @errorCard; border: 1px solid @errorBorder;
            border-left: 4px solid @error; border-radius: 10px;
        }
        RecordText#recordResult[error="true"], QLabel#customDefinitionError { color: @error; }
        QPushButton, QToolButton {
            background: @button; color: @text; border: 1px solid @border;
            border-radius: 6px; padding: 5px 12px;
        }
        QToolButton { padding: 4px; }
        QToolButton[calculatorMenu="true"] { padding: 5px 24px 5px 12px; }
        QPushButton[compact="true"] { padding: 3px 10px; border-radius: 5px; font-size: @captionSize; }
        QToolButton[compact="true"][calculatorMenu="true"] { padding: 3px 22px 3px 10px; border-radius: 5px; font-size: @captionSize; }
        QToolButton::menu-indicator { subcontrol-origin: padding; subcontrol-position: right center; right: 8px; }
        QPushButton:hover, QToolButton:hover { background: @hover; border-color: @muted; }
        QPushButton:pressed, QToolButton:pressed { background: @pressed; }
        QPushButton:focus, QToolButton:focus { border-color: @accent; }
        QFrame#calculatorHeader QPushButton, QFrame#calculatorHeader QToolButton,
        QPushButton[role="quiet"], QToolButton[role="quiet"] {
            background: transparent; border: 1px solid transparent; color: @muted;
        }
        QFrame#calculatorHeader QPushButton { padding-left: 7px; padding-right: 7px; }
        QFrame#calculatorHeader QToolButton { padding-left: 6px; padding-right: 21px; }
        QFrame#calculatorHeader QPushButton:hover, QFrame#calculatorHeader QToolButton:hover,
        QPushButton[role="quiet"]:hover, QToolButton[role="quiet"]:hover {
            background: @hover; color: @text;
        }
        QFrame#calculatorHeader QPushButton:disabled, QFrame#calculatorHeader QToolButton:disabled,
        QPushButton[role="quiet"]:disabled, QToolButton[role="quiet"]:disabled { color: @disabled; }
        QFrame#calculatorHeader QPushButton:focus, QFrame#calculatorHeader QToolButton:focus,
        QPushButton[role="quiet"]:focus, QToolButton[role="quiet"]:focus { border-color: @accent; }
        QPushButton#applyDefinitionButton:enabled { color: @accentInk; }
        QToolButton[modeSegment="true"] {
            background: transparent; color: @muted; border: 1px solid transparent;
            border-radius: 5px; padding: 3px 9px; font-size: @captionSize;
        }
        QToolButton[modeSegment="true"]:hover { color: @text; background: @quietBg; }
        QToolButton[modeSegment="true"]:checked {
            background: @paper; color: @accentInk; border: 1px solid @accentBorder; font-weight: bold;
        }
        QToolButton[modeSegment="true"]:focus { border-color: @accent; }
        QPushButton[role="primary"] {
            background: @primary; color: @accentText; border: 1px solid @primary; font-weight: bold;
        }
        QPushButton[role="primary"]:hover { background: @accentHover; border-color: @accentHover; }
        QPushButton[role="primary"]:pressed { background: @accentPressed; border-color: @accentPressed; }
        QPushButton[role="primary"]:focus { border: 2px solid @accentFocus; padding: 4px 11px; }
        QPushButton[role="danger"] { color: @error; border-color: @error; }
        QPushButton[role="danger"]:hover { background: @errorBackground; }
        QPushButton[role="danger"]:focus { border: 2px solid @error; padding: 4px 11px; }
        QPushButton:disabled, QToolButton:disabled { background: @window; color: @disabled; border-color: @border; }
        QPlainTextEdit, QLineEdit, QTextBrowser, QComboBox, QSpinBox {
            background: @base; color: @text; border: 1px solid @border;
            border-radius: 8px; padding: 7px 8px; selection-background-color: @accent; selection-color: @accentText;
        }
        QPlainTextEdit:focus, QLineEdit:focus, QTextBrowser:focus, QComboBox:focus, QSpinBox:focus { border-color: @accent; }
        QComboBox { padding: 5px 8px; }
        QAbstractItemView { background: @base; color: @text; selection-background-color: @accent; selection-color: @accentText; }
        QAbstractItemView#formulaCompletionPopup { border: 1px solid @border; border-radius: 6px; padding: 4px; outline: none; }
        QAbstractItemView#formulaCompletionPopup::item { padding: 4px 6px; border-radius: 5px; }
        QMenu { background: @base; color: @text; border: 1px solid @border; padding: 6px; }
        QMenu::item { padding: 7px 24px; border-radius: 4px; }
        QMenu::item:selected { background: @accent; color: @accentText; }
        QMenu::item:disabled { color: @disabled; }
        QMenu::separator { height: 1px; background: @border; margin: 5px 8px; }
        QTabWidget::pane { border: 1px solid @border; border-radius: 6px; }
        QTabBar::tab { background: @window; color: @text; padding: 9px 18px; border-bottom: 2px solid transparent; }
        QTabBar::tab:selected { background: @base; border-bottom-color: @accent; font-weight: bold; }
        QTabBar::tab:hover { background: @hover; }
        QScrollBar:vertical { background: @window; width: 12px; margin: 0; }
        QScrollBar:horizontal { background: @window; height: 12px; margin: 0; }
        QScrollBar::handle:vertical { background: @border; min-height: 28px; border-radius: 5px; margin: 2px; }
        QScrollBar::handle:horizontal { background: @border; min-width: 28px; border-radius: 5px; margin: 2px; }
        QScrollBar::handle:hover { background: @muted; }
        QScrollBar::add-line, QScrollBar::sub-line { width: 0; height: 0; }
        QScrollBar::add-page, QScrollBar::sub-page { background: transparent; }
        QToolTip { background: @base; color: @text; border: 1px solid @border; padding: 5px; }
        QScrollArea#toolScroll, QWidget#toolCanvas { background: @canvas; border: none; }
        QFrame#toolFooter { background: @paper; border-top: 1px solid @quietBorder; }
        QFrame#toolCard { background: @paper; border: 1px solid @quietBorder; border-radius: 12px; }
        QLabel#toolIcon { background: @accentSoft; border: 1px solid @accentBorder; border-radius: 10px; }
        QLabel#toolTitle { font-size: @titleSize; font-weight: bold; }
        QLabel#toolSection, QLabel#bitSummary, QLabel#seriesSummary, QLabel#historyMatchCount { font-weight: bold; }
        QLabel#toolHint, QLabel#toolDescription, QLabel#toolFeedback {
            color: @muted; font-size: @captionSize;
        }
        QLabel#toolFeedback[error="true"] { color: @error; }
        QLabel#radixLabel { color: @accentInk; font-size: @captionSize; font-weight: bold; }
        QLabel#nibbleHex {
            background: @accentSoft; border-radius: 4px; color: @accentInk; font-weight: bold; font-size: @captionSize;
        }
        RecordText#seriesDetail, RecordText#trialFormula, RecordText[readout="true"], RecordText#historyPreview,
        RecordText#seriesPoint, RecordText#trialFixed {
            background: transparent; border: none; padding: 0; margin: 0; color: @text;
        }
        RecordText#trialFormula { color: @accentInk; font-weight: bold; }
        RecordText#trialFixed { color: @muted; font-size: @captionSize; }
        RecordText#seriesPoint { color: @accentInk; font-size: @captionSize; font-weight: bold; }
        QListView#historyMatches {
            background: @paper; border: 1px solid @quietBorder; border-radius: 9px; outline: none; padding: 5px;
        }
        QListView#historyMatches:focus { border-color: @accent; }
        QPlainTextEdit#seriesInput { padding: 7px; }
        QPushButton#showSeriesGenerator:checked { background: @accentSoft; border-color: @accentBorder; color: @accentInk; }
        QTableWidget#trialResults {
            alternate-background-color: @canvas; background: @paper; border: 1px solid @border;
            border-radius: 6px; outline: none; color: @text;
            selection-background-color: @accentSoft; selection-color: @accentInk;
        }
        QTableWidget#trialResults::item { padding: 0 6px; }
        QTableWidget#trialResults QHeaderView::section, QTableWidget#trialResults QTableCornerButton::section {
            background: @quietBg; color: @muted; border: none; padding: 5px; font-size: @captionSize;
        }
    )");
    const bool pixels = font.pointSizeF() <= 0;
    const qreal size = pixels ? font.pixelSize() : font.pointSizeF();
    const QString unit = pixels ? QStringLiteral("px") : QStringLiteral("pt");
    css.replace(QStringLiteral("@captionSize"), QString::number(qMax(9.0, size - 1.0)) + unit);
    css.replace(QStringLiteral("@uiSize"), QString::number(size) + unit);
    css.replace(QStringLiteral("@titleSize"), QString::number(size + 2) + unit);
    css.replace(QStringLiteral("@formulaSize"), QString::number(qMax(11.0, size + 1)) + unit);
    css.replace(QStringLiteral("@resultSize"), QString::number(qMax(11.0, size + 1) + 4) + unit);
    // 替换长标记在先，避免 @accent 吞掉 @accentText 等标记。
    const auto primary = colors.color(QPalette::HighlightedText).lightness() > 180
        && accent.lightness() > 100 ? accent.darker(120) : accent;
    css.replace(QStringLiteral("@primary"), primary.name());
    css.replace(QStringLiteral("@accentPressed"), primary.darker(120).name());
    css.replace(QStringLiteral("@accentHover"), primary.darker(108).name());
    css.replace(QStringLiteral("@accentFocus"), (dark ? accent.lighter(135) : accent.darker(125)).name());
    css.replace(QStringLiteral("@accentBorder"), blend(base, accent, dark ? 38 : 28).name());
    css.replace(QStringLiteral("@accentSoft"), blend(base, accent, dark ? 18 : 10).name());
    css.replace(QStringLiteral("@accentText"), colors.color(QPalette::HighlightedText).name());
    const QColor error(dark ? "#f2a49a" : "#b3443b");
    css.replace(QStringLiteral("@errorBackground"), blend(background, error, 12).name());
    css.replace(QStringLiteral("@errorBorder"), blend(background, error, 32).name());
    css.replace(QStringLiteral("@errorCard"), blend(base, error, dark ? 8 : 5).name());
    css.replace(QStringLiteral("@error"), error.name());
    const QColor warning(dark ? "#f0c36d" : "#9a6700");
    css.replace(QStringLiteral("@warningBackground"), blend(base, warning, dark ? 18 : 12).name());
    css.replace(QStringLiteral("@warningBorder"), blend(base, warning, 36).name());
    css.replace(QStringLiteral("@warningText"), warning.name());
    css.replace(QStringLiteral("@quietBorder"), blend(background, text, dark ? 14 : 11).name());
    css.replace(QStringLiteral("@quietBg"), blend(base, text, dark ? 7 : 6).name());
    css.replace(QStringLiteral("@window"), background.name());
    const auto paper = dark ? blend(background, text, 3) : blend(base, Qt::white, 90);
    css.replace(QStringLiteral("@paper"), paper.name());
    css.replace(QStringLiteral("@canvas"), canvas.name());
    css.replace(QStringLiteral("@latest"), blend(paper, accent, dark ? 14 : 6).name());
    css.replace(QStringLiteral("@accentInk"), accentInk.name());
    css.replace(QStringLiteral("@base"), base.name());
    css.replace(QStringLiteral("@text"), text.name());
    css.replace(QStringLiteral("@border"), blend(background, text, dark ? 18 : 15).name());
    css.replace(QStringLiteral("@muted"), blend(background, text, 70).name());
    css.replace(QStringLiteral("@disabled"), blend(background, text, 45).name());
    css.replace(QStringLiteral("@button"), colors.color(QPalette::Button).name());
    css.replace(QStringLiteral("@hover"), blend(background, text, 8).name());
    css.replace(QStringLiteral("@pressed"), blend(background, text, 14).name());
    css.replace(QStringLiteral("@accent"), accent.name());
    return css;
}

void CalculatorStyle::applyDialog(QDialog *dialog, const QPalette &source)
{
    if (!dialog) return;
    dialog->setPalette(palette(source));
    if (dialog->parentWidget()) dialog->setFont(dialog->parentWidget()->font());
    dialog->setStyleSheet(sheet(source, dialog->font()));
    for (auto *edit : dialog->findChildren<QLineEdit *>())
        if (!edit->placeholderText().isEmpty()) applyPlaceholderColor(edit, source);
    for (auto *edit : dialog->findChildren<QPlainTextEdit *>())
        if (!edit->placeholderText().isEmpty()) applyPlaceholderColor(edit, source);
    for (auto *box : dialog->findChildren<QDialogButtonBox *>())
        for (auto *button : box->buttons()) prepareButton(button);
}

ButtonFlowLayout::ButtonFlowLayout()
{
    setContentsMargins(0, 0, 0, 0);
    setSpacing(8);
}

ButtonFlowLayout::~ButtonFlowLayout()
{
    while (auto *item = takeAt(0)) delete item;
}

void ButtonFlowLayout::addItem(QLayoutItem *item)
{
    m_items.append(item);
}
int ButtonFlowLayout::count() const
{
    return m_items.size();
}
QLayoutItem *ButtonFlowLayout::itemAt(int index) const
{
    return m_items.value(index);
}
QLayoutItem *ButtonFlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

QSize ButtonFlowLayout::minimumSize() const
{
    QSize size;
    for (auto *item : m_items) size = size.expandedTo(item->minimumSize());
    return size.grownBy(contentsMargins());
}

QSize ButtonFlowLayout::sizeHint() const
{
    int width = 0;
    for (auto *item : m_items) width += item->sizeHint().width() + spacing();
    const auto margins = contentsMargins();
    return QSize(qMax(0, width - spacing()) + margins.left() + margins.right(), minimumSize().height());
}

int ButtonFlowLayout::heightForWidth(int width) const
{
    const auto margins = contentsMargins();
    const int available = qMax(1, width - margins.left() - margins.right());
    return arrange(QRect(0, 0, available, 0), false) + margins.top() + margins.bottom();
}

void ButtonFlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    arrange(rect.marginsRemoved(contentsMargins()), true);
}

static int arrangeButtons(const QList<QLayoutItem *> &items, const QRect &rect, int gap, bool apply)
{
    int x = rect.x();
    int y = rect.y();
    int height = 0;
    for (auto *item : items)
    {
        if (item->isEmpty()) continue;
        const QSize size = item->sizeHint();
        if (x > rect.x() && x + size.width() > rect.x() + rect.width())
        {
            x = rect.x();
            y += height + gap;
            height = 0;
        }
        if (apply) item->setGeometry(QRect(QPoint(x, y), size));
        x += size.width() + gap;
        height = qMax(height, size.height());
    }
    return y + height - rect.y();
}

int ButtonFlowLayout::arrange(const QRect &rect, bool apply) const
{
    if (m_rightStart < 0) return arrangeButtons(m_items, rect, spacing(), apply);
    // 记录和定义的次要操作靠右。空间不足时整组移到下一行，避免挤占正文。
    const auto before = m_items.mid(0, m_rightStart);
    const auto after = m_items.mid(m_rightStart);
    const int gap = spacing();
    const auto width = [gap](const QList<QLayoutItem *> &items) {
        int total = 0;
        for (auto *item : items)
            if (!item->isEmpty()) total += item->sizeHint().width() + gap;
        return qMax(0, total - gap);
    };
    const int right = width(after);
    const int first = arrangeButtons(before, rect, gap, apply);
    const int offset = width(before) + gap + right > rect.width() ? first + gap : 0;
    const int available = qMin(right, rect.width());
    const QRect actions(rect.x() + rect.width() - available, rect.y() + offset, available, 0);
    return qMax(first, offset + arrangeButtons(after, actions, gap, apply));
}

int HeaderFlowLayout::arrange(const QRect &rect, bool apply) const
{
    if (m_items.size() < 3) return 0;
    auto *title = m_items.first();
    auto *ans = m_items.at(m_items.size() - 2);
    auto *count = m_items.last();
    const int gap = spacing();
    QList<QLayoutItem *> actions;
    int actionsWidth = 0;
    int actionsHeight = 0;
    for (int i = 1; i < m_items.size() - 2; ++i)
    {
        auto *item = m_items.at(i);
        if (item->isEmpty()) continue;
        if (!actions.isEmpty()) actionsWidth += gap;
        actions.append(item);
        const QSize size = item->sizeHint();
        actionsWidth += size.width();
        actionsHeight = qMax(actionsHeight, size.height());
    }

    const QSize titleSize = title->sizeHint();
    const QSize ansSize = ans->sizeHint();
    const QSize countSize = count->sizeHint();
    // 宽屏预留可读的 ans 空间；放不下时先把操作移到下方，极窄时再让标题独占一行。
    const int ansSample = qMin(ansSize.width(), ans->widget()
        ? ans->widget()->fontMetrics().horizontalAdvance(QStringLiteral("ans = 000000000000")) + 24
        : ansSize.width());
    const int groupGap = gap * 2;
    const bool singleRow = rect.width() >= titleSize.width() + groupGap + actionsWidth + groupGap
        + ansSample + gap + countSize.width();
    const bool separateTitle = !singleRow
        && rect.width() < titleSize.width() + qMin(ansSize.width(), 64) + countSize.width() + 2 * gap;
    int y = rect.y();
    int rowHeight = qMax(ansSize.height(), countSize.height());
    if (separateTitle)
    {
        if (apply) title->setGeometry(QRect(rect.x(), y, qMin(titleSize.width(), rect.width()), titleSize.height()));
        y += titleSize.height() + gap;
    }
    else rowHeight = qMax(rowHeight, titleSize.height());
    if (singleRow) rowHeight = qMax(rowHeight, actionsHeight);

    if (apply)
    {
        const auto place = [y, rowHeight](QLayoutItem *item, int x, int width) {
            const int height = item->sizeHint().height();
            item->setGeometry(QRect(x, y + (rowHeight - height) / 2, width, height));
        };
        int left = rect.x();
        if (!separateTitle)
        {
            place(title, left, titleSize.width());
            left += titleSize.width() + (singleRow ? groupGap : gap);
        }
        if (singleRow)
        {
            for (auto *item : actions)
            {
                const int width = item->sizeHint().width();
                place(item, left, width);
                left += width + gap;
            }
            if (!actions.isEmpty()) left += gap;
        }
        const int countWidth = qMin(countSize.width(), rect.width());
        const int countX = rect.x() + rect.width() - countWidth;
        const int ansWidth = qMin(ansSize.width(), qMax(0, countX - gap - left));
        place(ans, separateTitle ? left : countX - gap - ansWidth, ansWidth);
        place(count, countX, countWidth);
    }
    if (singleRow) return rowHeight;
    y += rowHeight + gap;
    return y - rect.y() + arrangeButtons(actions, QRect(rect.x(), y, rect.width(), 0), gap, apply);
}
