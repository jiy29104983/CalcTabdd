#pragma once

#include "custom_formula.h"

namespace NumberSeries {
constexpr int maximumCount = 256;
constexpr int maximumLength = 16384;

struct InputError
{
    QString message;
    int position = 0;
    int length = 0;
};

struct Statistic
{
    QString label;
    QString expression;
    NumericValue value;
    QString error;
};

// 只读十进制字面量，整组成功才替换输出。批量代入时每行只能填一个值。
InputError parse(const QString &text, bool onePerLine, QVector<NumericValue> &output);
QString generate(const QString &first, const QString &step, int count, QString &output);
QVector<Statistic> summarize(const QVector<NumericValue> &values);

// 本次试算共用一份公式、参数和数学 ans，逐行返回独立结果，不经过历史模型。
class Trial
{
public:
    QString prepare(const CustomFormula &formula, const QString &parameters,
                    const QString &variable, const NumericValue &answer);
    CalculationResult evaluate(const NumericValue &value) const;
    int position() const { return m_position; }
    int length() const { return m_length; }

private:
    CustomFormula m_formula;
    QString m_parameters;
    NumericValue m_answer;
    int m_position = -1;
    int m_length = 0;
};
}
