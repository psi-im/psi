#include "opt_input.h"

#include "psioptions.h"
#include "spellchecker/spellchecker.h"
#include "ui_opt_input.h"

#include <QCheckBox>
#include <QSignalBlocker>
#include <QTreeWidget>
#include <QWidget>

static const QString ENABLED_OPTION    = QStringLiteral("options.ui.spell-check.enabled");
static const QString DICTS_OPTION      = QStringLiteral("options.ui.spell-check.langs");
static const QString AUTORESIZE_OPTION = QStringLiteral("options.ui.chat.use-expanding-line-edit");
static const uint    FullName          = 0;

class OptInputUI : public QWidget, public Ui::OptInput {
public:
    OptInputUI() : QWidget() { setupUi(this); }
};

OptionsTabInput::OptionsTabInput(QObject *parent) :
    OptionsTab(parent, "input", "", tr("Input"), tr("Input options"), "psi/action_templates_edit"), w_(nullptr),
    psi_(nullptr)
{
}

OptionsTabInput::~OptionsTabInput() { }

QWidget *OptionsTabInput::widget()
{
    if (w_) {
        return nullptr;
    }

    w_            = new OptInputUI();
    OptInputUI *d = static_cast<OptInputUI *>(w_);

    w_->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);

    d->isSpellCheck->setToolTip(tr("Check this option if you want your spelling to be checked"));

    connect(d->isSpellCheck, &QCheckBox::toggled, d->groupBoxDicts, &QWidget::setEnabled);
    connect(d->availDicts, &QTreeWidget::itemChanged, this, [this]() {
        dictionariesChanged_ = true;
        emit dataChanged();
    });

    d->ck_autoCapitalize->setToolTip(
        tr("Enables automatic substitution of the first letter in a sentence to the same capital letter"));

    return w_;
}

void OptionsTabInput::applyOptions()
{
    if (!w_) {
        return;
    }

    auto *d = static_cast<OptInputUI *>(w_);
    auto *o = PsiOptions::instance();

    if (dictionariesChanged_) {
        QStringList selected;
        for (int row = 0; row < d->availDicts->topLevelItemCount(); ++row) {
            const auto *item = d->availDicts->topLevelItem(row);
            if (item->checkState(FullName) == Qt::Checked)
                selected.append(item->data(FullName, Qt::UserRole).toString());
        }
        selected.sort();
        dictionariesChanged_ = false;
        o->setOption(DICTS_OPTION, selected.join(QLatin1Char(' ')));
    }
    o->setOption(ENABLED_OPTION, d->isSpellCheck->isChecked());
    o->setOption(AUTORESIZE_OPTION, d->isAutoResize->isChecked());
    o->setOption("options.ui.chat.auto-capitalize", d->ck_autoCapitalize->isChecked());
}

void OptionsTabInput::restoreOptions()
{
    if (!w_) {
        return;
    }

    OptInputUI *d = static_cast<OptInputUI *>(w_);
    PsiOptions *o = PsiOptions::instance();

    d->isAutoResize->setChecked(o->getOption(AUTORESIZE_OPTION).toBool());
    const bool enabled = o->getOption(ENABLED_OPTION).toBool();
    d->isSpellCheck->setChecked(enabled);
    d->groupBoxDicts->setEnabled(enabled);

    const auto available = SpellChecker::instance()->getAllLanguages();
    const auto selected  = SpellChecker::selectedLanguages(available, o->getOption(DICTS_OPTION).toString());
    d->dictsWarnLabel->setVisible(available.isEmpty() && !SpellChecker::instance()->available());

    dictionariesChanged_ = false;
    const QSignalBlocker blocker(d->availDicts);
    d->availDicts->clear();
    for (const auto &id : available) {
        auto *item = new QTreeWidgetItem(d->availDicts);
        const auto tag = LanguageManager::toString(id);
        auto label = LanguageManager::languageName(id);
        if (id.country || id.script)
            label += QStringLiteral(" (%1)").arg(tag);
        item->setText(FullName, label);
        item->setData(FullName, Qt::UserRole, tag);
        item->setCheckState(FullName, selected.contains(id) ? Qt::Checked : Qt::Unchecked);
    }
    d->availDicts->sortItems(FullName, Qt::AscendingOrder);
    d->ck_autoCapitalize->setChecked(o->getOption("options.ui.chat.auto-capitalize").toBool());
}

void OptionsTabInput::setData(PsiCon *psi, QWidget *) { psi_ = psi; }

bool OptionsTabInput::stretchable() const { return true; }
