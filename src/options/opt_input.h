#ifndef OPT_TABINPUT_H
#define OPT_TABINPUT_H

#include "optionstab.h"
#include "psicon.h"

class QWidget;

class OptionsTabInput : public OptionsTab {
    Q_OBJECT
public:
    OptionsTabInput(QObject *parent);
    ~OptionsTabInput();

    QWidget *widget();
    void     applyOptions();
    void     restoreOptions();
    void     setData(PsiCon *psi, QWidget *);
    bool     stretchable() const;

private:
    QWidget *w_;
    PsiCon  *psi_;
    bool     dictionariesChanged_ = false;
};

#endif // OPT_TABINPUT_H
