#include "formula_completion.h"
#include "calculator_style.h"
#include "calculation_catalog.h"

#include <QAbstractItemView>
#include <QCompleter>
#include <QFontDatabase>
#include <QFontMetrics>
#include <QInputMethodEvent>
#include <QFocusEvent>
#include <QKeyEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QStandardItemModel>
#include <QStyledItemDelegate>
#include <QTextCursor>
#include <QTimer>

namespace {
constexpr int EntryRole = Qt::UserRole + 1;
constexpr int ProgrammerRole = Qt::UserRole + 2;
bool isQueryCharacter(QChar ch) { return ch.isLetterOrNumber() || ch == QLatin1Char('_'); }

QFont signatureFont(const QFont &ui)
{
    QFont font = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    if (ui.pointSizeF() > 0) font.setPointSizeF(ui.pointSizeF());
    else if (ui.pixelSize() > 0) font.setPixelSize(ui.pixelSize());
    font.setBold(true);
    return font;
}

class CompletionItemDelegate : public QStyledItemDelegate
{
public:
    explicit CompletionItemDelegate(QObject *parent = nullptr) : QStyledItemDelegate(parent) {}

    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        const int line = option.fontMetrics.height();
        const int first = qMax(line, QFontMetrics(signatureFont(option.font)).height());
        return QSize(qMax(1, option.rect.width()), first + line + 16);
    }

    void paint(QPainter *painter, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto &entries = CalculationCatalog::entries(index.data(ProgrammerRole).toBool());
        const int entryIndex = index.data(EntryRole).toInt();
        if (entryIndex < 0 || entryIndex >= entries.size())
        {
            QStyledItemDelegate::paint(painter, option, index);
            return;
        }
        const auto &entry = entries.at(entryIndex);
        const QPalette &pal = option.palette;
        const QColor base = pal.color(QPalette::Base);
        const QColor text = pal.color(QPalette::Text);
        const QColor accent = pal.color(QPalette::Highlight);
        const QColor muted = CalculatorStyle::blend(base, text, 75);
        const bool selected = option.state & QStyle::State_Selected;
        const bool hovered = option.state & QStyle::State_MouseOver;
        painter->save();
        painter->setClipRect(option.rect, Qt::IntersectClip);
        painter->fillRect(option.rect, selected ? CalculatorStyle::blend(base, accent, base.lightness() < 128 ? 24 : 12)
                                                : hovered ? CalculatorStyle::blend(base, text, 7) : base);
        if (selected)
            painter->fillRect(option.rect.left(), option.rect.top() + 5, 3, option.rect.height() - 10, accent);

        const QFont mono = signatureFont(option.font);
        const QFontMetrics monoFm(mono);
        const QFontMetrics &fm = option.fontMetrics;
        const QRect inner = option.rect.adjusted(12, 6, -12, -6);
        const QRect first(inner.left(), inner.top(), inner.width(), qMax(fm.height(), monoFm.height()));
        const QRect second(inner.left(), inner.bottom() - fm.height() + 1, inner.width(), fm.height());
        const int signatureWidth = monoFm.horizontalAdvance(entry.signature);
        const int nameWidth = fm.horizontalAdvance(entry.title);
        const int gap = 12;
        const bool titleFits = signatureWidth + gap + nameWidth <= inner.width();
        painter->setFont(mono);
        painter->setPen(text);
        painter->drawText(first, Qt::AlignLeft | Qt::AlignVCenter,
                          monoFm.elidedText(entry.signature, Qt::ElideRight, inner.width()));
        painter->setFont(option.font);
        if (titleFits)
        {
            painter->drawText(first.adjusted(signatureWidth + gap, 0, 0, 0),
                              Qt::AlignLeft | Qt::AlignVCenter, entry.title);
            painter->setPen(muted);
            if (signatureWidth + nameWidth + 2 * gap + fm.horizontalAdvance(entry.category) <= inner.width())
                painter->drawText(first, Qt::AlignRight | Qt::AlignVCenter, entry.category);
        }
        // 先让出分类位置；极窄窗口把中文名称移到第二行，避免和签名重叠。
        const QString detail = titleFits ? entry.example : entry.title + QStringLiteral("  ·  ") + entry.example;
        painter->drawText(second, Qt::AlignLeft | Qt::AlignVCenter,
                          fm.elidedText(detail, Qt::ElideRight, inner.width()));
        painter->restore();
    }
};
}

FormulaCompletion::FormulaCompletion(QPlainTextEdit *input, bool definition)
    : QObject(input), m_input(input), m_completer(new QCompleter(this)), m_model(new QStandardItemModel(this)), m_definition(definition)
{
    m_completer->setModel(m_model);
    m_completer->setCompletionMode(QCompleter::UnfilteredPopupCompletion);
    m_completer->setMaxVisibleItems(6);
    m_completer->setWrapAround(true);
    m_completer->setWidget(input);
    m_completer->popup()->setObjectName(QStringLiteral("formulaCompletionPopup"));
    m_completer->popup()->setAccessibleName(QStringLiteral("函数和常量候选"));
    m_completer->popup()->setMouseTracking(true);
    m_completer->popup()->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_completer->popup()->setAttribute(Qt::WA_WindowPropagation, true);
    m_completer->popup()->setItemDelegate(new CompletionItemDelegate(m_completer->popup()));
    // Install after QCompleter so Ctrl+Enter and IME keys keep their own meaning.
    input->installEventFilter(this);
    m_completer->popup()->installEventFilter(this);
    connect(input, &QPlainTextEdit::textChanged, this, [this]() {
        m_dismissedPosition = -1;
        refresh();
    });
    connect(input, &QPlainTextEdit::cursorPositionChanged, this, &FormulaCompletion::refresh);
    connect(input, &QPlainTextEdit::selectionChanged, this, &FormulaCompletion::refresh);
    connect(m_completer, QOverload<const QModelIndex &>::of(&QCompleter::activated), this,
            [this](const QModelIndex &index) { insertCurrent(index.data(EntryRole).toInt()); });
    connect(m_completer, QOverload<const QModelIndex &>::of(&QCompleter::highlighted), this,
            [this](const QModelIndex &index) {
        if (!index.isValid()) return;
        const auto &entry = CalculationCatalog::entries(m_programmer).at(index.data(EntryRole).toInt());
        emit hintChanged(entry.signature + QStringLiteral(" · ") + entry.title);
    });
}

FormulaCompletion::Token FormulaCompletion::tokenAtCursor() const
{
    const QTextCursor cursor = m_input->textCursor();
    if (cursor.isNull() || cursor.hasSelection()) return {};
    const QString text = m_input->toPlainText();
    int start = cursor.position();
    if (start < 0 || start > text.size()) return {};
    while (start > 0 && isQueryCharacter(text.at(start - 1))) --start;
    if (start == 0 || text.at(start - 1) != QLatin1Char('@')) return {};
    --start;
    int previous = start - 1;
    while (previous >= 0 && text.at(previous).isSpace()) --previous;
    if (!m_programmer && previous >= 0 && !QStringLiteral("(,+-*/%^×÷−").contains(text.at(previous))
        && !(m_definition && text.at(previous) == QLatin1Char('='))) return {};
    int end = cursor.position();
    while (end < text.size() && isQueryCharacter(text.at(end))) ++end;
    return {start, end, text.mid(start + 1, cursor.position() - start - 1)};
}

bool FormulaCompletion::hasVisiblePopup() const
{
    return m_completer->popup()->isVisible();
}

void FormulaCompletion::hide()
{
    m_completer->popup()->hide();
}

void FormulaCompletion::setEnabled(bool enabled)
{
    m_enabled = enabled;
    if (!enabled) hide();
}

void FormulaCompletion::setProgrammerMode(bool programmer)
{
    if (m_programmer == programmer) return;
    hide();
    m_model->clear();
    m_programmer = programmer;
    m_dismissedPosition = -1;
    m_completer->popup()->setAccessibleName(programmer ? QStringLiteral("整数和位运算候选") : QStringLiteral("函数和常量候选"));
}

void FormulaCompletion::refresh()
{
    if (m_inserting) return;
    if (!m_enabled || m_composing || !m_input->hasFocus() || !m_input->isVisible())
    {
        hide();
        return;
    }
    const Token token = tokenAtCursor();
    if (token.start < 0 || m_dismissedPosition == m_input->textCursor().position())
    {
        hide();
        return;
    }
    m_model->clear();
    const auto &entries = CalculationCatalog::entries(m_programmer);
    const QString needle = token.query.trimmed();
    QVector<int> exactMatches, prefixMatches, otherMatches;
    for (int index = 0; index < entries.size(); ++index)
    {
        const auto &entry = entries.at(index);
        if (!entry.isCompletion() || !entry.matches(needle, true)) continue;
        if (!needle.isEmpty() && entry.name.compare(needle, Qt::CaseInsensitive) == 0)
            exactMatches.append(index);
        else if (needle.isEmpty() || entry.name.startsWith(needle, Qt::CaseInsensitive))
            prefixMatches.append(index);
        else
            otherMatches.append(index);
    }
    for (const QVector<int> *group : {&exactMatches, &prefixMatches, &otherMatches})
    {
        for (int index : *group)
        {
            const auto &entry = entries.at(index);
            auto *item = new QStandardItem(QStringLiteral("[%1] %2 — %3\n示例：%4")
                .arg(entry.category, entry.signature, entry.title, entry.example));
            item->setData(index, EntryRole);
            item->setData(m_programmer, ProgrammerRole);
            item->setToolTip(entry.description);
            m_model->appendRow(item);
        }
    }
    if (!m_model->rowCount())
    {
        hide();
        emit hintChanged(m_programmer ? QStringLiteral("没有匹配的整数或位运算候选；可修改 @ 后的中文关键词")
            : QStringLiteral("没有匹配的函数或常量；可修改 @ 后的名称或中文关键词"));
        return;
    }
    auto *popup = m_completer->popup();
    const QFont uiFont = m_input->parentWidget() ? m_input->parentWidget()->font() : m_input->font();
    popup->setFont(uiFont);
    popup->setPalette(CalculatorStyle::palette(m_input->palette()));
    const QString sheet = CalculatorStyle::sheet(m_input->palette(), uiFont);
    if (popup->styleSheet() != sheet) popup->setStyleSheet(sheet);
    m_completer->setCompletionPrefix(QString());
    m_completer->setCurrentRow(0);
    QRect position = m_input->cursorRect();
    const int available = m_input->viewport()->width();
    position.setWidth(qMin(available, qMax(440, popup->fontMetrics().height() * 25)));
    position.moveLeft(qBound(0, position.left(), available - position.width()));
    position.translate(m_input->viewport()->pos());
    m_completer->complete(position);
    popup->setCurrentIndex(m_completer->completionModel()->index(0, 0));
}

void FormulaCompletion::insertCurrent(int entryIndex)
{
    const Token token = tokenAtCursor();
    const auto &entries = CalculationCatalog::entries(m_programmer);
    if (!m_enabled || m_composing || token.start < 0 || entryIndex < 0 || entryIndex >= entries.size()) return;
    const auto &entry = entries.at(entryIndex);
    if (!entry.isCompletion() || !entry.matches(token.query, true)) return;
    const QString text = m_input->toPlainText();
    // Replacing a name next to an existing call must preserve its arguments.
    int following = token.end;
    while (following < text.size() && text.at(following).isSpace()) ++following;
    const bool function = entry.kind == CalculationCatalog::Kind::Function;
    const bool existingCall = function && following < text.size() && text.at(following) == QLatin1Char('(');
    const QString insertion = existingCall ? entry.name : entry.insertion();
    const int offset = entry.kind == CalculationCatalog::Kind::BitOperator
        ? (entry.name == QStringLiteral("~") ? 2 : insertion.size())
        : entry.name.size() + (function ? 1 : 0) + (existingCall ? following - token.end : 0);
    m_inserting = true;
    QTextCursor cursor = m_input->textCursor();
    cursor.beginEditBlock();
    cursor.setPosition(token.start);
    cursor.setPosition(token.end, QTextCursor::KeepAnchor);
    cursor.insertText(insertion);
    cursor.setPosition(token.start + offset);
    cursor.endEditBlock();
    m_input->setTextCursor(cursor);
    hide();
    m_inserting = false;
    emit hintChanged(entry.signature + QStringLiteral(" · ") + entry.title);
}

bool FormulaCompletion::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_input)
    {
        if (event->type() == QEvent::InputMethod)
        {
            m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
            hide();
            // A committed string is installed by QPlainTextEdit after this filter returns.
            if (!m_composing) QTimer::singleShot(0, this, [this]() { refresh(); });
        }
        if (event->type() == QEvent::Hide) hide();
        if (event->type() == QEvent::FocusOut &&
            static_cast<QFocusEvent *>(event)->reason() != Qt::PopupFocusReason) hide();
    }
    if (event->type() != QEvent::KeyPress && event->type() != QEvent::ShortcutOverride)
        return QObject::eventFilter(object, event);
    if (m_composing || !m_completer->popup()->isVisible()) return false;
    auto *key = static_cast<QKeyEvent *>(event);
    const bool enter = key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter;
    const Qt::KeyboardModifiers modifiers = key->modifiers() & ~Qt::KeypadModifier;
    // 候选可见时不让历史召回替换正在补全的输入；普通方向键仍选择候选。
    if (modifiers == Qt::AltModifier && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down))
    {
        key->accept();
        return true;
    }
    const bool submit = enter && modifiers == Qt::ControlModifier;
    const bool confirm = (enter || key->key() == Qt::Key_Tab) && modifiers == Qt::NoModifier;
    const bool cancel = key->key() == Qt::Key_Escape && modifiers == Qt::NoModifier;
    const bool navigate = (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down) && modifiers == Qt::NoModifier;
    if (!submit && !confirm && !cancel && !navigate) return false;
    key->accept();
    if (event->type() == QEvent::ShortcutOverride) return true;
    if (submit) emit calculationRequested();
    else if (confirm)
    {
        const QModelIndex index = m_completer->popup()->currentIndex();
        if (index.isValid()) insertCurrent(index.data(EntryRole).toInt());
    }
    else if (cancel)
    {
        m_dismissedPosition = m_input->textCursor().position();
        hide();
        emit hintChanged(QStringLiteral("已关闭补全候选；可继续编辑，或删除未完成的 @ 查询"));
    }
    else
    {
        const int count = m_completer->completionModel()->rowCount();
        if (count)
        {
            int row = m_completer->popup()->currentIndex().row();
            row = (row + (key->key() == Qt::Key_Down ? 1 : -1) + count) % count;
            m_completer->popup()->setCurrentIndex(m_completer->completionModel()->index(row, 0));
        }
    }
    return true;
}
