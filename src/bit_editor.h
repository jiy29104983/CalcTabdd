#pragma once

#include "programmer_value.h"
#include "tool_dialog.h"

class QGridLayout;
class QAbstractButton;
class QLineEdit;
class RecordText;

class BitEditor final : public ToolDialog
{
public:
    BitEditor(ProgrammerConfig config, const ProgrammerValue &answer, const QString &input, QWidget *parent);

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void loadAnswer();
    void loadInput();
    void editBits(quint64 bits);
    void shift(IntegerBinary operation);
    void arrange();
    void refresh();
    ProgrammerConfig m_config;
    ProgrammerValue m_answer;
    ProgrammerValue m_value;
    QLineEdit *m_input = nullptr;
    QGridLayout *m_grid = nullptr;
    QLabel *m_count = nullptr;
    QVector<QAbstractButton *> m_bits;
    QVector<QLabel *> m_nibbles;
    QVector<RecordText *> m_readouts;
    int m_columns = 0;
    bool m_composing = false;
};
