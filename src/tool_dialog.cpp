#include "tool_dialog.h"
#include "calculator_style.h"

#include <QApplication>
#include <QClipboard>
#include <QEvent>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QStyle>
#include <QVBoxLayout>

ToolDialog::ToolDialog(CalculatorTool tool, const QString &description, QWidget *parent)
    : QDialog(parent), m_tool(tool)
{
    setAttribute(Qt::WA_DeleteOnClose);
    setAttribute(Qt::WA_WindowPropagation);
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);
    const auto title = CalculatorArt::title(tool);
    setWindowTitle(QStringLiteral("CalcTabdd · ") + title);
    setPalette(parent->palette());
    setFont(parent->font());
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);
    m_scroll = new QScrollArea(this);
    m_scroll->setObjectName(QStringLiteral("toolScroll"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setFocusPolicy(Qt::NoFocus);
    auto *body = new QWidget(m_scroll);
    body->setObjectName(QStringLiteral("toolCanvas"));
    m_content = new QVBoxLayout(body);
    m_content->setContentsMargins(18, 16, 18, 16);
    m_content->setSpacing(14);
    auto *heading = new QHBoxLayout;
    heading->setSpacing(12);
    m_icon = new QLabel(body);
    m_icon->setObjectName(QStringLiteral("toolIcon"));
    m_icon->setAlignment(Qt::AlignCenter);
    refreshIcon();
    heading->addWidget(m_icon, 0, Qt::AlignVCenter);
    auto *titles = new QVBoxLayout;
    titles->setSpacing(2);
    titles->addWidget(label(title, QStringLiteral("toolTitle"), body));
    titles->addWidget(label(description, QStringLiteral("toolDescription"), body));
    heading->addLayout(titles, 1);
    m_content->addLayout(heading);
    m_scroll->setWidget(body);
    layout->addWidget(m_scroll, 1);

    auto *footer = new QFrame(this);
    footer->setObjectName(QStringLiteral("toolFooter"));
    auto *footerLayout = new QVBoxLayout(footer);
    footerLayout->setContentsMargins(18, 10, 18, 12);
    footerLayout->setSpacing(6);
    m_feedback = label(QString(), QStringLiteral("toolFeedback"), footer);
    m_feedback->hide();
    footerLayout->addWidget(m_feedback);
    m_actions = new ButtonFlowLayout;
    m_actions->setSpacing(8);
    footerLayout->addLayout(m_actions);
    auto *close = button(QStringLiteral("关闭"), QStringLiteral("closeTool"), footer);
    connect(close, &QPushButton::clicked, this, &QDialog::reject);
    m_actions->addWidget(close);
    m_actions->alignRightFromHere();
    m_insert = button(QString(), QStringLiteral("insertToolResult"), footer);
    m_insert->setProperty("role", QStringLiteral("primary"));
    layout->addWidget(footer);
    const QSize available = screen() ? screen()->availableGeometry().size() : QSize(1024, 768);
    const int unit = fontMetrics().height();
    resize(QSize(qMax(880, 46 * unit), qMax(610, 32 * unit)).boundedTo(available - QSize(44, 70)));
}

QLabel *ToolDialog::label(const QString &text, const QString &name, QWidget *parent)
{
    auto *item = new QLabel(parent);
    item->setObjectName(name);
    item->setTextFormat(Qt::PlainText);
    item->setWordWrap(true);
    item->setText(text);
    return item;
}

QPushButton *ToolDialog::button(const QString &text, const QString &name, QWidget *parent)
{
    auto *item = new QPushButton(text, parent);
    item->setObjectName(name);
    item->setAutoDefault(false);
    item->setCursor(Qt::PointingHandCursor);
    CalculatorStyle::prepareButton(item);
    return item;
}

void ToolDialog::refreshIcon()
{
    const int size = qMax(38, fontMetrics().height() * 2);
    m_icon->setFixedSize(size, size);
    m_icon->setPixmap(CalculatorArt::icon(m_tool, palette()).pixmap(size * 2 / 3));
}

void ToolDialog::changeEvent(QEvent *event)
{
    QDialog::changeEvent(event);
    if (m_icon && (event->type() == QEvent::FontChange || event->type() == QEvent::PaletteChange))
        refreshIcon();
}

void ToolDialog::showFeedback(const QString &message, bool error)
{
    m_feedback->setText(message);
    m_feedback->setProperty("error", error);
    m_feedback->style()->unpolish(m_feedback);
    m_feedback->style()->polish(m_feedback);
    m_feedback->setVisible(!message.isEmpty());
}

void ToolDialog::copyText(const QString &text, const QString &message)
{
    if (text.isEmpty()) return;
    QApplication::clipboard()->setText(text);
    showFeedback(message);
}

void ToolDialog::finishEdit(const QString &text, int position, int length)
{
    if (text.isEmpty()) return;
    m_text = text;
    m_position = position;
    m_length = length;
    accept();
}
