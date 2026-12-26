#pragma once

#include <QWidget>
#include <QVector>

// 横轴按输入顺序等距排列。空字符串表示失败行，断开曲线并保留其位置。
class SeriesChart final : public QWidget
{
    Q_OBJECT
public:
    explicit SeriesChart(QWidget *parent);
    void setValues(const QStringList &values);
    void setIndex(int index);
    int index() const { return m_index; }

signals:
    void selected(int index);

protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *event) override;
    void mouseMoveEvent(QMouseEvent *event) override;
    void keyPressEvent(QKeyEvent *event) override;

private:
    QRectF plotArea() const;
    void selectAt(int x);
    QVector<double> m_heights;
    QStringList m_values;
    QString m_minimum;
    QString m_maximum;
    int m_index = -1;
};
