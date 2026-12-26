#pragma once

#include "tool_dialog.h"

class CalculationHistory;
class QComboBox;
class QLineEdit;
class QListView;
class RecordText;
class HistoryMatches;

class HistoryFinder final : public ToolDialog
{
public:
    enum class Action { Recall, Insert };
    HistoryFinder(const CalculationHistory &history, bool allowInsert, QWidget *parent);
    quint64 selectedId() const { return m_id; }
    Action action() const { return m_action; }

protected:
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    void filter();
    void refresh();
    void choose(Action action);
    QLineEdit *m_search = nullptr;
    QComboBox *m_filter = nullptr;
    QLabel *m_count = nullptr;
    QListView *m_results = nullptr;
    RecordText *m_detail = nullptr;
    HistoryMatches *m_model = nullptr;
    QPushButton *m_copy = nullptr;
    QPushButton *m_insertValue = nullptr;
    const bool m_allowInsert;
    bool m_composing = false;
    quint64 m_id = 0;
    Action m_action = Action::Recall;
};
