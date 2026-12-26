#pragma once

#include "calculator_art.h"
#include <QDialog>

class ButtonFlowLayout;
class QLabel;
class QPushButton;
class QScrollArea;
class QVBoxLayout;

// 独立的窗口模态工具。只有调用 finishEdit() 后，页面才会执行一次文本编辑。
class ToolDialog : public QDialog
{
public:
    ToolDialog(CalculatorTool tool, const QString &description, QWidget *parent);
    QString insertion() const { return m_text; }
    int position() const { return m_position; }
    int length() const { return m_length; }

protected:
    QLabel *label(const QString &text, const QString &name, QWidget *parent);
    QPushButton *button(const QString &text, const QString &name, QWidget *parent);
    void showFeedback(const QString &message, bool error = false);
    void copyText(const QString &text, const QString &message);
    void finishEdit(const QString &text, int position = -1, int length = 0);
    void changeEvent(QEvent *event) override;
    QScrollArea *m_scroll = nullptr;
    QVBoxLayout *m_content = nullptr;
    ButtonFlowLayout *m_actions = nullptr;
    QPushButton *m_insert = nullptr;

private:
    void refreshIcon();
    CalculatorTool m_tool;
    QLabel *m_icon = nullptr;
    QLabel *m_feedback = nullptr;
    QString m_text;
    int m_position = -1;
    int m_length = 0;
};
