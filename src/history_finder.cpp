#include "history_finder.h"
#include "calculation_history.h"
#include "calculator_style.h"
#include "record_text.h"

#include <QAbstractListModel>
#include <QBoxLayout>
#include <QComboBox>
#include <QInputMethodEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPainter>
#include <QPushButton>
#include <QStyledItemDelegate>

namespace {
enum Filter { All, Normal, Custom, Programmer, Errors };

Filter recordMode(const CalculationRecord &record)
{
    return record.programmer ? Programmer : record.customDefinition.isEmpty() ? Normal : Custom;
}

bool matches(const CalculationRecord &record, const QString &needle)
{
    if (needle.isEmpty()) return true;
    if (record.expression.contains(needle, Qt::CaseInsensitive)
        || record.result.text.contains(needle, Qt::CaseInsensitive)
        || record.customDefinition.contains(needle, Qt::CaseInsensitive)
        || record.parameterInput.contains(needle, Qt::CaseInsensitive)) return true;
    if (!record.programmer || !record.result.ok) return false;
    const auto &value = record.programmerValue;
    if (needle.startsWith(QStringLiteral("0b"), Qt::CaseInsensitive))
        return (QStringLiteral("0b") + QString::number(value.bits(), 2).rightJustified(
            value.config().bitWidth, QLatin1Char('0'))).startsWith(needle, Qt::CaseInsensitive);
    if (needle.startsWith(QStringLiteral("0o"), Qt::CaseInsensitive))
        return value.octalText().startsWith(needle, Qt::CaseInsensitive);
    return value.hexText().contains(needle, Qt::CaseInsensitive);
}

QString caption(const CalculationRecord &record)
{
    QString mode;
    if (record.programmer)
        mode = QStringLiteral("程序员 · %1%2").arg(record.programmerConfig.isSigned ? QLatin1Char('S') : QLatin1Char('U'))
                                               .arg(record.programmerConfig.bitWidth);
    else mode = record.customDefinition.isEmpty() ? QStringLiteral("普通计算") : QStringLiteral("自定义公式");
    return QStringLiteral("#%1    %2").arg(record.id, 2, 10, QLatin1Char('0')).arg(mode);
}
}

// 搜索期间持有共享的只读历史快照。列表只保留命中的索引，视图按需绘制可见行。
class HistoryMatches final : public QAbstractListModel
{
public:
    HistoryMatches(const CalculationHistory &history, QObject *parent)
        : QAbstractListModel(parent), m_records(history.records()) {}
    int rowCount(const QModelIndex &parent = {}) const override { return parent.isValid() ? 0 : m_indexes.size(); }
    int total() const { return m_records.size(); }
    const CalculationRecord *at(int row) const
    {
        return row >= 0 && row < m_indexes.size() ? &m_records.at(m_indexes.at(row)) : nullptr;
    }
    QVariant data(const QModelIndex &index, int role) const override
    {
        const auto *record = at(index.row());
        if (!record) return {};
        if (role == Qt::UserRole) return record->id;
        if (role == Qt::DisplayRole || role == Qt::AccessibleTextRole)
            return caption(*record) + QLatin1Char(' ') + record->expression + QLatin1Char(' ') + record->result.text;
        return {};
    }
    void find(const QString &query, int filter)
    {
        const QString needle = query.trimmed();
        const bool byId = needle.startsWith(QLatin1Char('#'));
        const quint64 id = byId ? needle.mid(1).toULongLong() : 0;
        beginResetModel();
        m_indexes.clear();
        for (int i = m_records.size() - 1; i >= 0; --i)
        {
            const auto &record = m_records.at(i);
            if (filter == Errors ? record.result.ok : (filter != All && filter != recordMode(record))) continue;
            if (byId ? record.id == id : matches(record, needle)) m_indexes.append(i);
        }
        endResetModel();
    }
private:
    const QVector<CalculationRecord> m_records;
    QVector<int> m_indexes;
};

namespace {
class MatchDelegate final : public QStyledItemDelegate
{
public:
    explicit MatchDelegate(QListView *parent) : QStyledItemDelegate(parent) {}
    QSize sizeHint(const QStyleOptionViewItem &option, const QModelIndex &) const override
    {
        return QSize(1, option.fontMetrics.height() * 2 + 22);
    }
    void paint(QPainter *p, const QStyleOptionViewItem &option, const QModelIndex &index) const override
    {
        const auto *model = static_cast<const HistoryMatches *>(index.model());
        const auto *record = model->at(index.row());
        if (!record) return;
        const auto &pal = option.palette;
        const auto base = pal.color(QPalette::Base), text = pal.color(QPalette::Text);
        const bool dark = base.lightness() < 128;
        const auto accent = pal.color(QPalette::Highlight);
        const auto muted = CalculatorStyle::blend(base, text, 70);
        const auto active = dark ? CalculatorStyle::blend(accent, Qt::white, 45) : accent.darker(140);
        const auto error = QColor(dark ? "#ffafa3" : "#b3443b");
        const bool selected = option.state & QStyle::State_Selected;
        p->save();
        p->setClipRect(option.rect);
        const auto &fm = option.fontMetrics;
        const auto r = option.rect.adjusted(12, 7, -12, -7);
        if (selected || option.state & QStyle::State_MouseOver)
            p->fillRect(option.rect, CalculatorStyle::blend(base, accent, selected ? (dark ? 22 : 12) : 6));
        if (selected) p->fillRect(option.rect.left(), r.top(), 3, r.height(), accent);
        p->setFont(option.font);
        p->setPen(selected ? active : muted);
        const auto header = caption(*record);
        const int labelWidth = qMin(r.width() / 2, fm.horizontalAdvance(header) + 16);
        const QRect top(r.left(), r.top(), r.width(), fm.height() + 2);
        p->drawText(top, Qt::AlignLeft | Qt::AlignVCenter, fm.elidedText(header, Qt::ElideRight, labelWidth - 6));
        p->setPen(text);
        const auto expression = record->customDefinition.isEmpty() ? record->expression : record->customDefinition;
        p->drawText(top.adjusted(labelWidth, 0, 0, 0), Qt::AlignLeft | Qt::AlignVCenter,
                    fm.elidedText(expression.simplified(), Qt::ElideRight, r.width() - labelWidth));
        QFont bold = option.font;
        bold.setBold(true);
        p->setFont(bold);
        p->setPen(record->result.ok ? (selected ? active : text) : error);
        const auto result = (record->result.ok ? QStringLiteral("= ") : QStringLiteral("无法计算 · ")) + record->result.text;
        p->drawText(r, Qt::AlignLeft | Qt::AlignBottom, p->fontMetrics().elidedText(result, Qt::ElideMiddle, r.width()));
        p->restore();
    }
};
}

HistoryFinder::HistoryFinder(const CalculationHistory &history, bool allowInsert, QWidget *parent)
    : ToolDialog(CalculatorTool::History, QStringLiteral("从新到旧查找整个会话。上下键选择，Enter 召回，Ctrl+Enter 插入数值。"), parent),
      m_allowInsert(allowInsert)
{
    setObjectName(QStringLiteral("historyFinder"));
    auto *row = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setObjectName(QStringLiteral("historyQuery"));
    m_search->setAccessibleName(QStringLiteral("搜索计算记录"));
    m_search->setPlaceholderText(QStringLiteral("算式、参数、结果、错误或 #编号"));
    m_search->setClearButtonEnabled(true);
    m_search->installEventFilter(this);
    row->addWidget(m_search, 1);
    m_filter = new QComboBox(this);
    m_filter->setAccessibleName(QStringLiteral("筛选记录"));
    m_filter->setObjectName(QStringLiteral("historyFilter"));
    m_filter->addItems({QStringLiteral("全部记录"), QStringLiteral("普通计算"), QStringLiteral("自定义公式"),
                        QStringLiteral("程序员"), QStringLiteral("仅失败")});
    row->addWidget(m_filter);
    m_content->addLayout(row);

    m_count = label(QString(), QStringLiteral("historyMatchCount"), this);
    m_content->addWidget(m_count);
    m_results = new QListView(this);
    m_results->setObjectName(QStringLiteral("historyMatches"));
    m_results->setAccessibleName(QStringLiteral("匹配的记录"));
    m_results->setUniformItemSizes(true);
    m_results->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_results->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_results->setMinimumHeight(fontMetrics().height() * 6 + 66);
    m_results->setMouseTracking(true);
    m_model = new HistoryMatches(history, this);
    m_results->setModel(m_model);
    m_results->setItemDelegate(new MatchDelegate(m_results));
    m_results->installEventFilter(this);
    m_content->addWidget(m_results, 1);
    m_detail = new RecordText(QString(), this, 5);
    m_detail->setObjectName(QStringLiteral("historyPreview"));
    m_detail->setAccessibleName(QStringLiteral("原记录详情"));
    m_content->addWidget(m_detail);
    m_copy = button(QStringLiteral("复制数值"), QStringLiteral("copyFoundValue"), this);
    m_insertValue = button(QStringLiteral("插入数值"), QStringLiteral("insertFoundValue"), this);
    m_insert->setText(QStringLiteral("召回公式"));
    m_insert->setObjectName(QStringLiteral("recallFoundFormula"));
    m_actions->addWidget(m_copy);
    m_actions->addWidget(m_insertValue);
    m_actions->addWidget(m_insert);

    connect(m_results->selectionModel(), &QItemSelectionModel::currentChanged, this, &HistoryFinder::refresh);
    connect(m_results, &QListView::doubleClicked, this, [this]() { choose(Action::Recall); });
    connect(m_search, &QLineEdit::textChanged, this, &HistoryFinder::filter);
    connect(m_filter, QOverload<int>::of(&QComboBox::currentIndexChanged), this, &HistoryFinder::filter);
    connect(m_insert, &QPushButton::clicked, this, [this]() { choose(Action::Recall); });
    connect(m_insertValue, &QPushButton::clicked, this, [this]() { choose(Action::Insert); });
    connect(m_copy, &QPushButton::clicked, this, [this]() {
        const auto *record = m_model->at(m_results->currentIndex().row());
        if (record && !m_composing)
            copyText(record->valueText(), QStringLiteral("已复制数值，重新输入时不保留计算来源"));
    });
    filter();
    m_search->setFocus();
}

void HistoryFinder::filter()
{
    m_model->find(m_search->text(), m_filter->currentIndex());
    m_count->setText(m_model->rowCount() ? QStringLiteral("匹配 %1 条  ·  共 %2 条").arg(m_model->rowCount()).arg(m_model->total())
                                         : QStringLiteral("没有匹配记录，请更换关键词或筛选条件"));
    m_results->setCurrentIndex(m_model->index(0, 0));
    m_results->scrollToTop();
    refresh();
}

void HistoryFinder::refresh()
{
    const auto *record = m_model->at(m_results->currentIndex().row());
    const bool available = record && !m_composing;
    m_insert->setEnabled(available);
    m_copy->setEnabled(available && record->result.ok);
    m_insertValue->setEnabled(m_allowInsert && m_copy->isEnabled());
    m_detail->setVisible(record != nullptr);
    showFeedback(QString());
    if (record)
    {
        const auto definition = record->customDefinition.isEmpty() ? QString()
            : record->customDefinition + QLatin1Char('\n') + record->parameterInput + QLatin1Char('\n');
        m_detail->setPlainText(definition + record->calculationText());
    }
}

void HistoryFinder::choose(Action action)
{
    if (m_composing || (action == Action::Insert ? !m_insertValue->isEnabled() : !m_insert->isEnabled())) return;
    const auto *record = m_model->at(m_results->currentIndex().row());
    if (!record) return;
    m_id = record->id;
    m_action = action;
    accept();
}

bool HistoryFinder::eventFilter(QObject *object, QEvent *event)
{
    if (object == m_search && event->type() == QEvent::InputMethod)
    {
        m_composing = !static_cast<QInputMethodEvent *>(event)->preeditString().isEmpty();
        refresh();
    }
    if (!m_composing && (object == m_search || object == m_results)
        && (event->type() == QEvent::ShortcutOverride || event->type() == QEvent::KeyPress))
    {
        const auto *key = static_cast<QKeyEvent *>(event);
        const auto mods = key->modifiers() & ~Qt::KeypadModifier;
        const bool enter = (key->key() == Qt::Key_Return || key->key() == Qt::Key_Enter)
            && (mods == Qt::ControlModifier || mods == Qt::NoModifier);
        const bool move = object == m_search && mods == Qt::NoModifier
            && (key->key() == Qt::Key_Up || key->key() == Qt::Key_Down);
        if (enter || move)
        {
            event->accept();
            if (event->type() == QEvent::KeyPress)
            {
                if (enter) choose(mods == Qt::ControlModifier ? Action::Insert : Action::Recall);
                else if (m_model->rowCount() > 0)
                {
                    const int next = m_results->currentIndex().row() + (key->key() == Qt::Key_Up ? -1 : 1);
                    m_results->setCurrentIndex(m_model->index(qBound(0, next, m_model->rowCount() - 1), 0));
                }
            }
            return true;
        }
    }
    return ToolDialog::eventFilter(object, event);
}
