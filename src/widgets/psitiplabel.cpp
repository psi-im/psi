#include "psitiplabel.h"

#include "common.h"
#include "coloropt.h"
#include "psioptions.h"
#include "psirichtext.h"

#include <QAbstractTextDocumentLayout>
#include <QApplication>
#include <QStyle>
#include <QStyleOption>
#include <QStylePainter>
#include <QTextEdit>
#include <QTextFrame>
#include <QTimer>
#include <QToolTip>

PsiTipLabel *PsiTipLabel::instance_ = nullptr;

PsiTipLabel *PsiTipLabel::instance() { return instance_; }

PsiTipLabel::PsiTipLabel(QWidget *parent, bool managed) :
    QFrame(parent, Qt::ToolTip), doc(nullptr), isRichText(true), margin(5), enableColoring_(true), managed_(managed)
{
    if (managed_) {
        delete instance_;
        instance_ = this;
    }
}

void PsiTipLabel::init(const QString &text)
{
    setText(text);
    initUi();
    resize(sizeHint());
    if (managed_) {
        qApp->installEventFilter(this);
        startHideTimer();
    }
    setWindowOpacity(style()->styleHint(QStyle::SH_ToolTipLabel_Opacity, nullptr, this) / 255.0);
    setForegroundRole(QPalette::ToolTipText);
    setBackgroundRole(QPalette::ToolTipBase);
    setPalette(QToolTip::palette());

    enableColoring_ = PsiOptions::instance()->getOption(ColorOpt::optionPath(QStringLiteral("options.ui.look.colors.tooltip.enable"))).toBool();
    if (enableColoring_) {
        QColor textColor = ColorOpt::instance()->color("options.ui.look.colors.tooltip.text");
        QColor baseColor = ColorOpt::instance()->color("options.ui.look.colors.tooltip.background");
        if (textColor.isValid() && baseColor.isValid() && textColor != baseColor) { // looks fine
            QPalette palette(QToolTip::palette());
            palette.setColor(QPalette::ToolTipText, textColor);
            palette.setColor(QPalette::ToolTipBase, baseColor);
            palette.setColor(QPalette::WindowText, textColor);
            palette.setColor(QPalette::Window, baseColor);
            setPalette(palette);
        } else {
            enableColoring_ = false;
        }
    }
    const QString css = PsiOptions::instance()->getOption("options.ui.contactlist.tooltip.css").toString();
    if (!css.isEmpty()) {
        setStyleSheet(css);
    }
}

void PsiTipLabel::setText(const QString &text)
{
    theText_   = text;
    isRichText = false;
    if (doc) {
        if (Qt::mightBeRichText(theText_)) {
            isRichText = true;
            PsiRichText::install(doc);
            PsiRichText::setText(doc, theText_);
        } else {
            doc->setPlainText(theText_);
        }
    }
}

void PsiTipLabel::initUi()
{
    margin = 1 + style()->pixelMetric(QStyle::PM_ToolTipLabelFrameWidth, nullptr, this);
    setFrameShape(QFrame::NoFrame);

    doc             = new QTextDocument(this);
    QTextOption opt = doc->defaultTextOption();
    opt.setWrapMode(QTextOption::WordWrap);
    doc->setDefaultTextOption(opt);
    doc->setUndoRedoEnabled(false);
    doc->setDefaultFont(font());

    ensurePolished();
    setText(theText_);
}

void PsiTipLabel::startHideTimer() { hideTimer.start(10000, this); }

QString PsiTipLabel::theText() const { return theText_; }
/*
QSize PsiTipLabel::sizeForWidth(int w) const
{
    QRect br;

    int hextra = 2 * margin;
    int vextra = hextra;

    if (isRichText) {
        hextra = 1;
        vextra = 1;
    }

    PsiRichText::ensureTextLayouted(doc, w);
    const qreal oldTextWidth = doc->textWidth();

    doc->adjustSize();
    br = QRect(QPoint(0, 0), doc->size().toSize());
    doc->setTextWidth(oldTextWidth);

    QFontMetrics fm(font());
    QSize extra(hextra + 1, vextra);

    // Make it look good with the default ToolTip font on Mac, which has a small descent.
    if (fm.descent() == 2 && fm.ascent() >= 11)
        vextra++;

    const QSize contentsSize(br.width() + hextra, br.height() + vextra);
    return contentsSize;
}
*/
QSize PsiTipLabel::sizeHint() const
{
    QTextFrameFormat fmt = doc->rootFrame()->frameFormat();
    fmt.setMargin(0);
    doc->rootFrame()->setFrameFormat(fmt);
    // PsiRichText::ensureTextLayouted(doc, -1);

    doc->adjustSize();
    // br = QRect(QPoint(0, 0), doc->size().toSize());
    // this way helps to fight empty space on the right:
    QSize docSize = QSize(static_cast<int>(doc->idealWidth()), doc->size().toSize().height());

    QFontMetrics fm(font());
    QSize        extra(2 * margin + 2, 2 * margin + 1); // "+" for tip's frame
    // Make it look good with the default ToolTip font on Mac, which has a small descent.
    if (fm.descent() == 2 && fm.ascent() >= 11)
        ++extra.rheight();

    return docSize + extra;
}

QSize PsiTipLabel::minimumSizeHint() const
{
    return sizeHint();
    // qWarning("PsiTipLabel::minimumSizeHint");
    // ensurePolished();
    // QSize sh = sizeForWidth(-1);
    // QSize msh(-1, -1);
    //
    // msh.rheight() = sizeForWidth(QWIDGETSIZE_MAX).height(); // height for one line
    // msh.rwidth()  = sizeForWidth(0).width(); // wrap ? size of biggest word : min doc size
    // if (sh.height() < msh.height())
    //     msh.rheight() = sh.height();
    //
    // return msh;
}

void PsiTipLabel::paintEvent(QPaintEvent *)
{
    QStylePainter     p(this);
    QStyleOptionFrame opt;
    opt.initFrom(this);
    if (enableColoring_) {
        p.drawPrimitive(QStyle::PE_Frame, opt);
    } else {
        p.drawPrimitive(QStyle::PE_PanelTipLabel, opt);
    }
    p.end();

    // stolen from QLabel::paintEvent
    QPainter painter(this);
    drawFrame(&painter);
    QRect cr = contentsRect();
    cr.adjust(margin, margin, -margin, -margin);

    PsiRichText::ensureTextLayouted(doc, width() - 2 * margin);
    QAbstractTextDocumentLayout *layout = doc->documentLayout();
    // QRect lr = rect();
    QRect lr = cr;

    QAbstractTextDocumentLayout::PaintContext context;

    // Adjust the palette
    context.palette = palette();
    if (foregroundRole() != QPalette::Text && isEnabled())
        context.palette.setColor(QPalette::Text, context.palette.color(foregroundRole()));

    painter.save();
    painter.translate(lr.x() + 1, lr.y() + 1);
    painter.setClipRect(lr.translated(-lr.x() - 1, -lr.y() - 1));
    layout->draw(&painter, context);
    painter.restore();
}

PsiTipLabel::~PsiTipLabel()
{
    if (instance_ == this)
        instance_ = nullptr;
}

void PsiTipLabel::hideTip()
{
    hide();
    // timer based deletion to prevent animation
    deleteTimer.start(250, this);
}

#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
void PsiTipLabel::enterEvent(QEvent *e)
#else
void PsiTipLabel::enterEvent(QEnterEvent *e)
#endif
{
    Q_UNUSED(e);
    if (managed_)
        hideTip();
}

void PsiTipLabel::timerEvent(QTimerEvent *e)
{
    if (e->timerId() == hideTimer.timerId())
        hideTip();
    else if (e->timerId() == deleteTimer.timerId())
        deleteLater();
}

bool PsiTipLabel::eventFilter(QObject *, QEvent *e)
{
    switch (e->type()) {
    case QEvent::KeyPress:
    case QEvent::KeyRelease: {
        int                   key  = static_cast<QKeyEvent *>(e)->key();
        Qt::KeyboardModifiers mody = static_cast<QKeyEvent *>(e)->modifiers();

        if ((mody & Qt::KeyboardModifierMask)
            || (key == Qt::Key_Shift || key == Qt::Key_Control || key == Qt::Key_Alt || key == Qt::Key_Meta))
            break;
    }
        PSI_FALLSTHROUGH; // falls through
    case QEvent::Leave:
    case QEvent::WindowActivate:
    case QEvent::WindowDeactivate:
    case QEvent::MouseButtonPress:
    case QEvent::MouseButtonRelease:
    case QEvent::MouseButtonDblClick:
    case QEvent::FocusIn:
    case QEvent::FocusOut:
    case QEvent::Wheel:
        hideTip();
    default:;
    }
    return false;
}
