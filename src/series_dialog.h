#pragma once

#include "number_series.h"
#include "tool_dialog.h"

class CalculationHistory;
class QComboBox;
class QBoxLayout;
class QPlainTextEdit;
class QTableWidget;
class SeriesChart;
class StatisticButton;
class RecordText;

struct SeriesDraft
{
    QString text;
    QString definition;
    QString variable;
};

class SeriesDialog final : public ToolDialog
{
public:
    SeriesDialog(const CalculationHistory &history, const CustomFormula &formula, const QString &parameters,
                 const SeriesDraft &draft, QWidget *parent);
    SeriesDraft draft() const;

protected:
    void resizeEvent(QResizeEvent *event) override;
    bool eventFilter(QObject *object, QEvent *event) override;

private:
    bool batch() const { return !m_formula.name().isEmpty(); }
    void createInput(const CalculationHistory &history, const SeriesDraft &draft);
    void createResults();
    void fill(const QString &text);
    void invalidate();
    void run();
    void runNextRows();
    void display();
    void selectDatum(int index);
    void selectStatistic(int index);
    void copyTable();
    void insert();
    CustomFormula m_formula;
    QString m_parameters;
    NumericValue m_answer;
    NumberSeries::Trial m_trial;
    QVector<NumericValue> m_values;
    QVector<NumberSeries::Statistic> m_stats;
    QVector<CalculationResult> m_rows;
    QTimer *m_runner = nullptr;
    QBoxLayout *m_columns = nullptr;
    QComboBox *m_variable = nullptr;
    QPlainTextEdit *m_editor = nullptr;
    QWidget *m_empty = nullptr;
    QWidget *m_results = nullptr;
    SeriesChart *m_chart = nullptr;
    QLabel *m_count = nullptr;
    RecordText *m_point = nullptr;
    QTableWidget *m_table = nullptr;
    QVector<StatisticButton *> m_metrics;
    RecordText *m_detail = nullptr;
    QPushButton *m_run = nullptr;
    QPushButton *m_copy = nullptr;
    QPushButton *m_copyTable = nullptr;
    bool m_composing = false;
    int m_selected = -1;
};
