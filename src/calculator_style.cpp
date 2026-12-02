#include "calculator_style.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QAbstractButton>
#include <QEvent>
#include <QFontMetrics>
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
        if (m_button->objectName() == QStringLiteral("reuseFormula") ||
            m_button->objectName() == QStringLiteral("recordActions"))
        {
            if (QWidget *parent = m_button->parentWidget())
            {
                auto *reuse = parent->findChild<QAbstractButton *>(QStringLiteral("reuseFormula"), Qt::FindDirectChildrenOnly);
                auto *more = parent->findChild<QAbstractButton *>(QStringLiteral("recordActions"), Qt::FindDirectChildrenOnly);
                if (reuse && more)
                {
                    const int width = qMax(metrics.horizontalAdvance(reuse->text()) + 26,
                                           metrics.horizontalAdvance(more->text()) + 36);
                    reuse->setFixedWidth(width);
                    more->setFixedWidth(width);
                }
            }
        }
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

QColor blend(const QColor &base, const QColor &ink, int percent)
{
    return QColor((base.red() * (100 - percent) + ink.red() * percent) / 100,
                  (base.green() * (100 - percent) + ink.green() * percent) / 100,
                  (base.blue() * (100 - percent) + ink.blue() * percent) / 100);
}
}

void CalculatorStyle::prepareButton(QAbstractButton *button)
{
    button->ensurePolished();
    if (auto *metrics = button->findChild<ButtonMetrics *>(QStringLiteral("calculatorButtonMetrics"), Qt::FindDirectChildrenOnly))
        metrics->updateMetrics();
    else
        new ButtonMetrics(button);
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

QString CalculatorStyle::sheet(const QPalette &source, const QFont &font)
{
    const QPalette colors = palette(source);
    const QColor background = colors.color(QPalette::Window);
    const QColor base = colors.color(QPalette::Base);
    const QColor text = colors.color(QPalette::Text);
    const QColor accent = colors.color(QPalette::Highlight);
    const bool dark = background.lightness() < 128;
    // 所有控件共用同一组色值；颜色来自所属窗口，不设置全局应用样式。
    QString css = QStringLiteral(R"(
        QDialog, QLabel, QPushButton, QToolButton, QMenu, QLineEdit, QComboBox, QTabBar, QTextBrowser { font-size: @uiSize; }
        QLabel#calculatorTitle { font-size: @titleSize; font-weight: bold; }
        RecordText#recordFormula { font-size: @formulaSize; }
        RecordText#recordResult[error="false"] { font-size: @resultSize; font-weight: bold; }
        QDialog, QWidget#calctabddPage { background: @window; color: @text; }
        QLabel { color: @text; background: transparent; }
        RecordText#recordFormula, RecordText#recordResult, RecordText#recordHex,
        RecordText#recordBin, RecordText#recordOct { color: @text; background: transparent; border: none; padding: 0; margin: 0; }
        RecordText#recordSources { color: @muted; background: transparent; border: none; padding: 0; margin: 0; }
        QLabel#recordCount, QLabel#recordNumber,
        QLabel#emptyHistory, QLabel#helpMatchCount, QLabel#clearSessionDetails,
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
        QLabel#recordCount { background: @hover; border-radius: 10px; padding: 3px 10px; font-size: @captionSize; }
        QLabel#answerBadge {
            background: @accentSoft; color: @text; border: 1px solid @accentBorder;
            border-radius: 10px; padding: 3px 10px; font-size: @captionSize; font-weight: bold;
        }
        QLabel#answerBadge:hover { border-color: @accent; }
        QLabel#recordNumber {
            background: @hover; color: @muted; border-radius: 4px;
            padding: 2px 7px; font-size: @captionSize; font-weight: bold;
        }
        QLabel#recordModeBadge {
            background: @accentSoft; color: @muted; border: 1px solid @accentBorder;
            border-radius: 4px; padding: 1px 7px; font-size: @captionSize;
        }
        QLabel#recordStatusBadge {
            background: @errorBackground; color: @error; border: 1px solid @errorBorder;
            border-radius: 4px; padding: 1px 7px; font-size: @captionSize; font-weight: bold;
        }
        RecordText#recordCustomMeta {
            background: @hover; color: @muted; border: none; border-radius: 4px;
            padding: 3px 8px; font-size: @captionSize;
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
        QLabel#emptyHistory {
            background: @card; color: @muted; border: 1px dashed @border;
            border-radius: 10px; padding: 22px 20px;
        }
        QFrame#calculatorHeader { background: @base; border-bottom: 1px solid @border; }
        QScrollArea#formulaComposerScroll { background: @base; border: none; }
        QFrame#formulaComposer { background: @base; border-top: 1px solid @border; }
        QFrame#modeSwitcher { background: @hover; border: 1px solid @border; border-radius: 7px; }
        QScrollArea#calculationHistory, QWidget#historyCanvas { background: @window; border: none; }
        QFrame#calculationRecord {
            background: @card; border: 1px solid @border;
            border-left: 3px solid @accent; border-radius: 8px;
        }
        QFrame#calculationRecord[error="true"] {
            background: @errorCard; border: 1px solid @errorBorder;
            border-left: 3px solid @error; border-radius: 8px;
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
        QPushButton[role="quiet"], QToolButton[role="quiet"] {
            background: @quietBg; border: 1px solid @quietBorder; color: @muted;
        }
        QPushButton[role="quiet"]:hover, QToolButton[role="quiet"]:hover {
            background: @hover; border-color: @border; color: @text;
        }
        QToolButton[modeSegment="true"] {
            background: transparent; color: @muted; border: 1px solid transparent;
            border-radius: 5px; padding: 3px 12px; font-size: @captionSize;
        }
        QToolButton[modeSegment="true"]:hover { color: @text; background: @quietBg; }
        QToolButton[modeSegment="true"]:checked {
            background: @base; color: @text; border: 1px solid @border; font-weight: bold;
        }
        QPushButton[role="primary"] {
            background: @accent; color: @accentText; border: 1px solid @accent; font-weight: bold;
        }
        QPushButton[role="primary"]:hover { background: @accentHover; border-color: @accentHover; }
        QPushButton[role="primary"]:pressed { background: @accentPressed; border-color: @accentPressed; }
        QPushButton[role="primary"]:focus { border: 2px solid @accentFocus; padding: 4px 11px; }
        QPushButton[role="danger"] { color: @error; border-color: @error; }
        QPushButton[role="danger"]:hover { background: @errorBackground; }
        QPushButton[role="danger"]:focus { border: 2px solid @error; padding: 4px 11px; }
        QPushButton:disabled, QToolButton:disabled { background: @window; color: @disabled; border-color: @border; }
        QPlainTextEdit, QLineEdit, QTextBrowser, QComboBox {
            background: @base; color: @text; border: 1px solid @border;
            border-radius: 6px; padding: 7px 8px; selection-background-color: @accent; selection-color: @accentText;
        }
        QPlainTextEdit:focus, QLineEdit:focus, QTextBrowser:focus, QComboBox:focus { border-color: @accent; }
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
    css.replace(QStringLiteral("@accentPressed"), accent.darker(120).name());
    css.replace(QStringLiteral("@accentHover"), accent.darker(110).name());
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
    css.replace(QStringLiteral("@quietBg"), blend(base, text, dark ? 4 : 3).name());
    css.replace(QStringLiteral("@window"), background.name());
    css.replace(QStringLiteral("@card"), (dark ? blend(base, text, 4) : base).name());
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
QLayoutItem *itemAtHelper(const QList<QLayoutItem *> &items, int index)
{
    return items.value(index);
}
QLayoutItem *ButtonFlowLayout::itemAt(int index) const
{
    return itemAtHelper(m_items, index);
}
QLayoutItem *ButtonFlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

QSize ButtonFlowLayout::minimumSize() const
{
    QSize size;
    for (auto *item : m_items) size = size.expandedTo(item->minimumSize());
    return size;
}

QSize ButtonFlowLayout::sizeHint() const
{
    int width = 0;
    for (auto *item : m_items) width += item->sizeHint().width() + spacing();
    return QSize(qMax(0, width - spacing()), minimumSize().height());
}

int ButtonFlowLayout::heightForWidth(int width) const
{
    return arrange(QRect(0, 0, width, 0), false);
}
void ButtonFlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    arrange(rect, true);
}

int ButtonFlowLayout::arrange(const QRect &rect, bool apply) const
{
    int x = rect.x();
    int y = rect.y();
    int height = 0;
    for (auto *item : m_items)
    {
        if (item->isEmpty()) continue;
        const QSize size = item->sizeHint();
        if (x > rect.x() && x + size.width() > rect.x() + rect.width())
        {
            x = rect.x();
            y += height + spacing();
            height = 0;
        }
        if (apply) item->setGeometry(QRect(QPoint(x, y), size));
        x += size.width() + spacing();
        height = qMax(height, size.height());
    }
    return y + height - rect.y();
}

HeaderFlowLayout::HeaderFlowLayout(int leadingCount, int trailingCount)
    : m_leading(leadingCount), m_trailing(trailingCount)
{
    setContentsMargins(0, 0, 0, 0);
    setSpacing(8);
}

HeaderFlowLayout::~HeaderFlowLayout()
{
    while (auto *item = takeAt(0)) delete item;
}

void HeaderFlowLayout::addItem(QLayoutItem *item)
{
    m_items.append(item);
}

int HeaderFlowLayout::count() const
{
    return m_items.size();
}

QLayoutItem *HeaderFlowLayout::itemAt(int index) const
{
    return itemAtHelper(m_items, index);
}

QLayoutItem *HeaderFlowLayout::takeAt(int index)
{
    return index >= 0 && index < m_items.size() ? m_items.takeAt(index) : nullptr;
}

QSize HeaderFlowLayout::minimumSize() const
{
    QSize size;
    for (auto *item : m_items) size = size.expandedTo(item->minimumSize());
    int left = 0, top = 0, right = 0, bottom = 0;
    getContentsMargins(&left, &top, &right, &bottom);
    return size + QSize(left + right, top + bottom);
}

QSize HeaderFlowLayout::sizeHint() const
{
    int width = 0;
    for (auto *item : m_items) width += item->sizeHint().width() + spacing();
    int left = 0, top = 0, right = 0, bottom = 0;
    getContentsMargins(&left, &top, &right, &bottom);
    return QSize(qMax(0, width - spacing()) + left + right, minimumSize().height());
}

int HeaderFlowLayout::heightForWidth(int width) const
{
    int left = 0, top = 0, right = 0, bottom = 0;
    getContentsMargins(&left, &top, &right, &bottom);
    return arrange(QRect(0, 0, qMax(1, width - left - right), 0), false) + top + bottom;
}

void HeaderFlowLayout::setGeometry(const QRect &rect)
{
    QLayout::setGeometry(rect);
    int left = 0, top = 0, right = 0, bottom = 0;
    getContentsMargins(&left, &top, &right, &bottom);
    arrange(rect.adjusted(left, top, -right, -bottom), true);
}

int HeaderFlowLayout::arrange(const QRect &rect, bool apply) const
{
    if (m_items.size() < m_leading + m_trailing || m_leading < 1 || m_trailing < 2)
        return 0;
    QLayoutItem *titleItem = m_items.first();
    QLayoutItem *ansItem = m_items.at(m_items.size() - 2);
    QLayoutItem *countItem = m_items.last();
    QList<QLayoutItem *> actionItems;
    for (int i = m_leading; i < m_items.size() - m_trailing; ++i)
        if (!m_items.at(i)->isEmpty()) actionItems.append(m_items.at(i));

    const int gap = spacing();
    const int titleGap = gap * 2;
    const QSize titleSize = titleItem->sizeHint();
    const QSize ansSize = ansItem->sizeHint();
    const QSize countSize = countItem->sizeHint();
    int actionsWidth = 0;
    int actionsHeight = 0;
    for (QLayoutItem *item : actionItems)
    {
        const QSize s = item->sizeHint();
        actionsWidth += s.width() + gap;
        actionsHeight = qMax(actionsHeight, s.height());
    }
    if (!actionItems.isEmpty()) actionsWidth -= gap;

    const int ansSample = ansItem->widget()
        ? ansItem->widget()->fontMetrics().horizontalAdvance(QStringLiteral("ans = 000000000000")) + 24
        : 160;
    const int minSingleRow = titleSize.width() + titleGap + actionsWidth + titleGap
        + ansSample + gap + countSize.width();

    if (rect.width() >= minSingleRow)
    {
        const int rowHeight = qMax(qMax(titleSize.height(), actionsHeight),
                                   qMax(ansSize.height(), countSize.height()));
        int x = rect.x();
        if (apply)
            titleItem->setGeometry(QRect(x, rect.y() + (rowHeight - titleSize.height()) / 2,
                                         titleSize.width(), titleSize.height()));
        x += titleSize.width() + titleGap;
        for (QLayoutItem *item : actionItems)
        {
            const QSize s = item->sizeHint();
            if (apply)
                item->setGeometry(QRect(x, rect.y() + (rowHeight - s.height()) / 2, s.width(), s.height()));
            x += s.width() + gap;
        }
        const int actionsRight = actionItems.isEmpty() ? (rect.x() + titleSize.width()) : (x - gap);
        const int countX = rect.x() + rect.width() - countSize.width();
        if (apply)
            countItem->setGeometry(QRect(countX, rect.y() + (rowHeight - countSize.height()) / 2,
                                         countSize.width(), countSize.height()));
        const int availableAns = qMax(0, (countX - gap) - (actionsRight + titleGap));
        const int ansWidth = qMin(ansSize.width(), availableAns);
        if (apply)
            ansItem->setGeometry(QRect(countX - gap - ansWidth, rect.y() + (rowHeight - ansSize.height()) / 2,
                                       ansWidth, ansSize.height()));
        return rowHeight;
    }

    int y = rect.y();
    const int minBadgeAns = qMin(ansSize.width(), 64);
    if (titleSize.width() + gap + minBadgeAns + gap + countSize.width() <= rect.width())
    {
        const int row1Height = qMax(titleSize.height(), qMax(ansSize.height(), countSize.height()));
        const int countX = rect.x() + rect.width() - countSize.width();
        const int availableAns = qMax(0, countX - gap - (rect.x() + titleSize.width() + gap));
        const int ansWidth = qMin(ansSize.width(), availableAns);
        if (apply)
        {
            titleItem->setGeometry(QRect(rect.x(), y + (row1Height - titleSize.height()) / 2,
                                         titleSize.width(), titleSize.height()));
            ansItem->setGeometry(QRect(countX - gap - ansWidth, y + (row1Height - ansSize.height()) / 2,
                                       ansWidth, ansSize.height()));
            countItem->setGeometry(QRect(countX, y + (row1Height - countSize.height()) / 2,
                                         countSize.width(), countSize.height()));
        }
        y += row1Height + gap;
    }
    else
    {
        if (apply)
            titleItem->setGeometry(QRect(rect.x(), y, qMin(titleSize.width(), rect.width()), titleSize.height()));
        y += titleSize.height() + gap;
        const int badgeHeight = qMax(ansSize.height(), countSize.height());
        const int countWidth = qMin(countSize.width(), rect.width());
        const int countX = rect.x() + rect.width() - countWidth;
        const int ansWidth = qMin(ansSize.width(), qMax(0, countX - gap - rect.x()));
        if (apply)
        {
            ansItem->setGeometry(QRect(rect.x(), y + (badgeHeight - ansSize.height()) / 2, ansWidth, ansSize.height()));
            countItem->setGeometry(QRect(countX, y + (badgeHeight - countSize.height()) / 2,
                                         countWidth, countSize.height()));
        }
        y += badgeHeight + gap;
    }

    int x = rect.x();
    int rowHeight = 0;
    for (QLayoutItem *item : actionItems)
    {
        const QSize s = item->sizeHint();
        if (x > rect.x() && x + s.width() > rect.x() + rect.width())
        {
            x = rect.x();
            y += rowHeight + gap;
            rowHeight = 0;
        }
        if (apply) item->setGeometry(QRect(QPoint(x, y), s));
        x += s.width() + gap;
        rowHeight = qMax(rowHeight, s.height());
    }
    return y + rowHeight - rect.y();
}
