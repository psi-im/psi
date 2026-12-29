#include "psioptionseditor.h"
#include "iconset.h"
#include "dialoggeometry.h"

#include "common.h"
#include "psioptions.h"
#include "textutil.h"
#include "ui_optioneditor.h"

#include <QColorDialog>
#include <QDialog>
#include <QHBoxLayout>
#include <QMessageBox>
#include <QTextDocument>
#include <QVBoxLayout>
#include <QVariant>

class OptionEditor : public QDialog, protected Ui_OptionEditor {
    Q_OBJECT
public:
    OptionEditor(bool new_, QString name, QVariant value);

signals:
    void commit(QString name, QVariant value);

protected slots:
    void finished();

protected:
    struct supportedType {
        const char *name;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
        QVariant::Type typ;
#else
        QMetaType::Type typ;
#endif
    };
    static supportedType supportedTypes[];
};

OptionEditor::supportedType OptionEditor::supportedTypes[] = {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    { "bool", QVariant::Bool },
    { "int", QVariant::Int },
    { "QKeySequence", QVariant::KeySequence },
    { "QSize", QVariant::Size },
    { "QString", QVariant::String },
    { "QColor", QVariant::Color },
    //    {"QStringList", QVariant::StringList},  doesn't work
    { nullptr, QVariant::Invalid }
#else
    { "bool", QMetaType::Bool },
    { "int", QMetaType::Int },
    { "QKeySequence", QMetaType::QKeySequence },
    { "QSize", QMetaType::QSize },
    { "QString", QMetaType::QString },
    { "QColor", QMetaType::QColor },
    //    {"QStringList", QMetaType::QStringList},  doesn't work
    { nullptr, QMetaType::Nullptr }
#endif
};

OptionEditor::OptionEditor(bool new_, QString name_, QVariant value_)
{
    setupUi(this);
    setWindowIcon(IconsetFactory::icon("psi/advanced-plus").icon());
    setAttribute(Qt::WA_DeleteOnClose);

    if (new_) {
        setWindowTitle(CAP(tr("Option Editor")));
    } else {
        setWindowTitle(CAP(tr("Edit Option %1").arg(name_)));
    }
    connect(buttonBox, SIGNAL(accepted()), this, SLOT(finished()));
    for (int i = 0; supportedTypes[i].name; i++) {
        cb_typ->addItem(supportedTypes[i].name);
    }
    le_option->setText(name_);
    if (!new_) {
        le_option->setReadOnly(false);
        lb_comment->setText(PsiOptions::instance()->getComment(name_));
    }
    if (value_.isValid()) {
        bool ok = false;
        for (int i = 0; supportedTypes[i].name; i++) {
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
            if (value_.type() == supportedTypes[i].typ) {
#else
            if (value_.typeId() == supportedTypes[i].typ) {
#endif
                cb_typ->setCurrentIndex(i);
                le_value->setText(value_.toString());
                ok = true;
                break;
            }
        }
        if (!ok) {
            QMessageBox::critical(this, CAP(tr("Option Editor")), tr("Can't edit this type of setting, sorry."),
                                  QMessageBox::Close);
            deleteLater();
        }
    }
    resize(sizeHint());
    show();
    DialogGeometry::fitAfterShow(this);
}

void OptionEditor::finished()
{
    QString option = le_option->text();
    if (option.isEmpty() || option.endsWith(".") || option.contains("..") || !PsiOptions::isValidName(option)) {
        QMessageBox::critical(this, CAP(tr("Option Editor")),
                              tr("Please enter option name.\n\n"
                                 "Option names may not be empty, end in '.' or contain '..'."),
                              QMessageBox::Close);
        return;
    }
    QVariant strval(le_value->text());
    auto     type   = supportedTypes[cb_typ->currentIndex()].typ;
    QVariant newval = strval;
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    newval.convert(int(type));
#else
    newval.convert(QMetaType(type));
#endif
    PsiOptions::instance()->setOption(option, newval);

    accept();
}

PsiOptionsEditor::PsiOptionsEditor(QWidget *parent) : QWidget(parent)
{
    setAttribute(Qt::WA_DeleteOnClose, true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    o_   = PsiOptions::instance();
    tm_  = new OptionsTreeModel(o_, this);
    tpm_ = new QSortFilterProxyModel(this);
    tpm_->setSourceModel(tm_);
    tpm_->setFilterRole(OptionsTreeModel::SearchRole);
    tpm_->setFilterKeyColumn(-1);
    tpm_->setFilterCaseSensitivity(Qt::CaseInsensitive);
    tpm_->setRecursiveFilteringEnabled(true);

    QVBoxLayout *layout = new QVBoxLayout(this);

    QHBoxLayout *filterLayout = new QHBoxLayout;
    filterLayout->setSpacing(5);
    le_filter = new QLineEdit(this);
    le_filter->setProperty("isOption", false);
    le_filter->setToolTip(tr("Options filter"));
    lb_filter = new QLabel(tr("Filter"), this);
    filterLayout->addWidget(lb_filter);
    filterLayout->addWidget(le_filter);
    layout->addItem(filterLayout);
    le_filter->setClearButtonEnabled(true);
    connect(le_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        tpm_->setFilterWildcard(text);
        if (!cb_->isChecked() && !text.isEmpty())
            tv_->expandAll();
    });

    tv_ = new QTreeView(this);
    tv_->setLayoutDirection(Qt::LeftToRight);
    tv_->setModel(tpm_);
    tv_->setAlternatingRowColors(true);
    layout->addWidget(tv_);
    tv_->setColumnHidden(1, true);
    tv_->setColumnHidden(3, true);
    tv_->resizeColumnToContents(0);
    tv_colWidth = tv_->columnWidth(0);

    QHBoxLayout *infoLine = new QHBoxLayout;
    layout->addLayout(infoLine);
    lb_path = new QLabel(this);
    lb_path->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lb_path->setToolTip(tr("Full name of the currently selected option."));
    infoLine->addWidget(lb_path);

    infoLine->addStretch(1);

    lb_type = new QLabel(this);
    lb_type->setText(tr("(no selection)"));
    lb_type->setTextFormat(Qt::RichText);

    infoLine->addWidget(lb_type);

    lb_comment = new QLabel(this);
    lb_comment->setTextInteractionFlags(Qt::TextSelectableByMouse);
    lb_comment->setText("   ");
    lb_comment->setWordWrap(true);
    lb_comment->setTextFormat(Qt::PlainText);

    layout->addWidget(lb_comment);

    QHBoxLayout *buttonLine = new QHBoxLayout;
    buttonLine->setSpacing(5);
    layout->addLayout(buttonLine);

    cb_ = new QCheckBox(this);
    cb_->setText(tr("Display options as a flat list"));
    cb_->setToolTip(tr("Display options as a flat list."));
    cb_->setProperty("isOption", false);
    connect(cb_, &QCheckBox::toggled, this, [this](bool flat) {
        tm_->setFlat(flat);
        if (!flat && !le_filter->text().isEmpty())
            tv_->expandAll();
        tv_->setCurrentIndex(tpm_->index(0, 0));
        le_filter->setFocus();
    });
    cb_->setChecked(true);
    layout->insertWidget(0, cb_);

    buttonLine->addStretch(1);

    pb_new = new QPushButton(tr("Add..."), this);
    buttonLine->addWidget(pb_new);
    connect(pb_new, SIGNAL(clicked()), SLOT(add()));

    pb_edit = new QPushButton(tr("Edit..."), this);
    buttonLine->addWidget(pb_edit);
    connect(pb_edit, SIGNAL(clicked()), SLOT(edit()));

    pb_delete = new QPushButton(tr("Delete..."), this);
    buttonLine->addWidget(pb_delete);
    connect(pb_delete, SIGNAL(clicked()), SLOT(deleteit()));

    pb_reset = new QPushButton(tr("Reset..."), this);
    buttonLine->addWidget(pb_reset);
    connect(pb_reset, SIGNAL(clicked()), SLOT(resetit()));


    connect(tv_->selectionModel(), SIGNAL(currentChanged(const QModelIndex &, const QModelIndex &)),
            SLOT(selectionChanged(const QModelIndex &)));
    connect(tv_, SIGNAL(activated(const QModelIndex &)), SLOT(tv_edit(const QModelIndex &)));
    connect(tv_, SIGNAL(expanded(const QModelIndex &)), SLOT(updateWidth()));
    connect(tv_, SIGNAL(collapsed(const QModelIndex &)), SLOT(updateWidth()));

    selectionChanged(tv_->currentIndex());

    if (!parent) {
        show();
        DialogGeometry::fitAfterShow(this);
    }
    updateWidth();
}

void PsiOptionsEditor::tv_edit(const QModelIndex &idx)
{

    QString  option = tm_->indexToOptionName(tpm_->mapToSource(idx));
    if (option.isEmpty() || o_->isInternalNode(option))
        return;
    QVariant value = o_->getOption(option);
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    if (value.type() == QVariant::Bool) {
#else
    if (value.typeId() == QMetaType::Bool) {
#endif
        PsiOptions::instance()->setOption(option, QVariant(!value.toBool()));
#if QT_VERSION < QT_VERSION_CHECK(6, 0, 0)
    } else if (value.type() == QVariant::Color) {
#else
    } else if (value.typeId() == QMetaType::QColor) {
#endif
        QColorDialog cd(this);
        cd.setCurrentColor(value.value<QColor>());
        if (cd.exec() == QDialog::Accepted) {
            PsiOptions::instance()->setOption(option, QVariant(cd.selectedColor()));
        }
    } else {
        edit();
    }
}

void PsiOptionsEditor::updateWidth()
{
    if (tv_->columnWidth(0) == tv_colWidth) {
        tv_->resizeColumnToContents(0);
        tv_colWidth = tv_->columnWidth(0);
    }
}

void PsiOptionsEditor::selectionChanged(const QModelIndex &idx_f)
{
    pb_delete->setEnabled(idx_f.isValid());
    pb_reset->setEnabled(idx_f.isValid());
    if (!idx_f.isValid()) {
        pb_edit->setEnabled(false);
        lb_path->clear();
        lb_comment->clear();
        lb_type->setText(tr("(no selection)"));
        return;
    }
    QModelIndex idx     = tpm_->mapToSource(idx_f);
    QString     type    = tm_->data(idx.sibling(idx.row(), 1), Qt::DisplayRole).toString();
    QString     comment = tm_->data(idx.sibling(idx.row(), 3), Qt::DisplayRole).toString();
    lb_path->setText("<b>" + TextUtil::escape(tm_->indexToOptionName(idx)) + "</b>");
    lb_comment->setText(comment);
    QString option = tm_->indexToOptionName(idx);
    QString typ;
    if (o_->isInternalNode(option)) {
        typ = tr("(internal node)");
        pb_edit->setEnabled(false);
    } else {
        typ = tr("Type:") + " <b>" + TextUtil::escape(type) + "</b>";
        pb_edit->setEnabled(true);
    }
    lb_type->setText("&nbsp;&nbsp;&nbsp;" + typ);
}

void PsiOptionsEditor::add()
{
    QModelIndex idx    = tv_->currentIndex();
    QString     option = tm_->indexToOptionName(tpm_->mapToSource(idx));
    if (!option.isEmpty() && o_->isInternalNode(option)) {
        option += ".";
    } else {
        option = option.left(option.lastIndexOf(".") + 1);
    }
    new OptionEditor(true, option, QVariant());
}

void PsiOptionsEditor::edit()
{
    QModelIndex idx    = tv_->currentIndex();
    QString     option = tm_->indexToOptionName(tpm_->mapToSource(idx));
    if (!o_->isInternalNode(option)) {
        new OptionEditor(false, option, PsiOptions::instance()->getOption(option));
    }
}

void PsiOptionsEditor::deleteit()
{
    QModelIndex idx     = tv_->currentIndex();
    QString     option  = tm_->indexToOptionName(tpm_->mapToSource(idx));
    bool        sub     = false;
    QString     confirm = tr("Really delete options %1?");
    if (o_->isInternalNode(option)) {
        sub     = true;
        confirm = tr("Really delete all options starting with %1.?");
    }
    if (QMessageBox::Yes
        == QMessageBox::warning(this, CAP(tr("Option Editor")), confirm.arg(option),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)) {
        PsiOptions::instance()->removeOption(option, sub);
    }
}

void PsiOptionsEditor::resetit()
{
    QModelIndex idx     = tpm_->mapToSource(tv_->currentIndex());
    QString     option  = tm_->indexToOptionName(idx);
    QString     confirm = tr("Really reset options %1 to default value?");
    if (o_->isInternalNode(option)) {
        confirm = tr("Really reset all options starting with %1. to default value?");
    }
    if (QMessageBox::Yes
        == QMessageBox::warning(this, CAP(tr("Option Editor")), confirm.arg(option),
                                QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel)) {
        PsiOptions::instance()->resetOption(option);
    }
}

void PsiOptionsEditor::keyPressEvent(QKeyEvent *e)
{
    if (e->matches(QKeySequence::Find)) {
        le_filter->setFocus();
        le_filter->selectAll();
        return;
    }
    QWidget::keyPressEvent(e);
}

#include "psioptionseditor.moc"
