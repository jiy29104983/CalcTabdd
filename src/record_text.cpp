#include "record_text.h"
#include <QAbstractTextDocumentLayout>
#include <QResizeEvent>
#include <QTextDocument>
#include <QtMath>

RecordText::RecordText(const QString &text, QWidget *parent, int maximumLines)
    : QTextBrowser(parent), m_maximumLines(maximumLines)
{
    setFrameShape(QFrame::NoFrame);
    setReadOnly(true);
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setUndoRedoEnabled(false);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setVerticalScrollBarPolicy(maximumLines > 0 ? Qt::ScrollBarAsNeeded : Qt::ScrollBarAlwaysOff);
    setWordWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
    setTextInteractionFlags(Qt::TextSelectableByMouse | Qt::TextSelectableByKeyboard);
    setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    document()->setDocumentMargin(0);
    for (const QWidget *w = parent; w; w = w->parentWidget())
    {
        if (w->width() > 120)
        {
            document()->setTextWidth(w->width() - 32);
            break;
        }
    }
    connect(document()->documentLayout(), &QAbstractTextDocumentLayout::documentSizeChanged,
            this, [this]() { updateHeight(); });
    setPlainText(text);
}

void RecordText::resizeEvent(QResizeEvent *event)
{
    QTextBrowser::resizeEvent(event);
    updateHeight();
}

void RecordText::updateHeight()
{
    const int line = fontMetrics().height();
    const int full = qMax(line, qCeil(document()->documentLayout()->documentSize().height()));
    const int required = (m_maximumLines ? qMin(full, m_maximumLines * line) : full) + 2 * frameWidth();
    if (height() != required || minimumHeight() != required) setFixedHeight(required);
}
