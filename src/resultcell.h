#pragma once

#include <QHBoxLayout>
#include <QLabel>
#include <QVBoxLayout>

// A small title with a bold value under it, used in the disk and network panels.
inline QLabel *addResultCell(QHBoxLayout *row, const QString &title, const QString &tip)
{
    auto *v = new QVBoxLayout;
    auto *t = new QLabel(title);
    t->setAlignment(Qt::AlignCenter);
    auto *l = new QLabel("—");
    l->setAlignment(Qt::AlignCenter);
    l->setMinimumWidth(125);
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setToolTip(tip);
    QFont f = l->font();
    f.setBold(true);
    l->setFont(f);
    v->addWidget(t);
    v->addWidget(l);
    row->addLayout(v, 1);
    return l;
}
