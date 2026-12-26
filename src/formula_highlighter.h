#pragma once

#include <QSyntaxHighlighter>

class FormulaHighlighter final : public QSyntaxHighlighter
{
    Q_OBJECT
public:
    explicit FormulaHighlighter(QWidget *editor, QTextDocument *document);
    void updateColors();

protected:
    void highlightBlock(const QString &text) override;

private:
    QWidget *m_editor;
    QColor m_operation;
    QColor m_function;
    QColor m_constant;
    QColor m_identifier;
};
