#include "formula_highlighter.h"
#include "calculator_style.h"
#include "numeric_value.h"

#include <QRegularExpression>
#include <QSignalBlocker>
#include <QWidget>

FormulaHighlighter::FormulaHighlighter(QWidget *editor, QTextDocument *document)
    : QSyntaxHighlighter(editor), m_editor(editor)
{
    setDocument(document);
    updateColors();
}

void FormulaHighlighter::updateColors()
{
    const bool dark = CalculatorStyle::surfacePalette(m_editor).color(QPalette::Window).lightness() < 128;
    const QColor operation(dark ? "#8ec7ff" : "#205fac");
    if (m_operation == operation) return;
    m_operation = operation;
    m_function = QColor(dark ? "#c7adff" : "#7245b8");
    m_constant = QColor(dark ? "#68dfc8" : "#007568");
    m_identifier = QColor(dark ? "#ffc483" : "#95510c");
    // 变更颜色不应触发编辑器的输入、撤销、补全或自动保存逻辑。
    const QSignalBlocker blocker(m_editor);
    rehighlight();
}

void FormulaHighlighter::highlightBlock(const QString &text)
{
    if (text.size() > 4096) return;
    // 只着色，不解释语义。先完整跳过进制数和带指数的数字，避免把其中的 e 误作常量。
    static const QRegularExpression tokens(QStringLiteral(
        "0[xX][0-9a-fA-F_]+|0[bB][01_]+|0[oO][0-7_]+|"
        "(?:[0-9][0-9_]*\\.?[0-9_]*|\\.[0-9]+)(?:[eE][+-]?[0-9]+)?|"
        "([a-zA-Z_][a-zA-Z_0-9]*)|([+*/%&|^~<>=×÷−-]+)"));
    auto it = tokens.globalMatch(text);
    while (it.hasNext())
    {
        const auto token = it.next();
        if (token.capturedStart(2) >= 0)
        {
            setFormat(token.capturedStart(), token.capturedLength(), m_operation);
            continue;
        }
        if (token.capturedStart(1) < 0) continue;
        const auto name = token.captured(1).toLower();
        int next = token.capturedEnd();
        while (next < text.size() && text.at(next).isSpace()) ++next;
        const bool function = next < text.size() && text.at(next) == QLatin1Char('(')
            && NumericValue::minimumArgumentCount(name) != 0;
        const bool constant = name == QStringLiteral("ans") || name == QStringLiteral("pi") || name == QStringLiteral("e");
        setFormat(token.capturedStart(), token.capturedLength(), function ? m_function : constant ? m_constant : m_identifier);
    }
}
