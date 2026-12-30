// SPDX-FileCopyrightText: 2018 Citra Emulator Project
// SPDX-License-Identifier: GPL-2.0-or-later

#include <QDialogButtonBox>
#include <QEvent>
#include <QKeyCombination>
#include <QKeyEvent>
#include <QKeySequenceEdit>
#include <QVBoxLayout>
#include "storm_switch/common/storm_physical_key.h"
#include "storm_switch/util/sequence_dialog/sequence_dialog.h"

SequenceDialog::SequenceDialog(QWidget* parent) : QDialog(parent) {
    setProperty("_stormNoControllerNav", true);
    setWindowTitle(tr("Enter a hotkey"));

    key_sequence = new QKeySequenceEdit;
    key_sequence->installEventFilter(this);

    auto* const buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->setCenterButtons(true);

    auto* const layout = new QVBoxLayout(this);
    layout->addWidget(key_sequence);
    layout->addWidget(buttons);

    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

SequenceDialog::~SequenceDialog() = default;

QKeySequence SequenceDialog::GetSequence() const {
    // Only the first key is returned. The other 3, if present, are ignored.
    return QKeySequence(key_sequence->keySequence()[0]);
}

bool SequenceDialog::focusNextPrevChild(bool next) {
    return false;
}

bool SequenceDialog::eventFilter(QObject* obj, QEvent* event) {
    if (obj == key_sequence && event && event->type() == QEvent::KeyPress) {
        auto* key_event = static_cast<QKeyEvent*>(event);
        const int raw_key = key_event->key();
        if (raw_key != Qt::Key_Shift && raw_key != Qt::Key_Control && raw_key != Qt::Key_Alt &&
            raw_key != Qt::Key_AltGr && raw_key != Qt::Key_Meta && raw_key != Qt::Key_Super_L &&
            raw_key != Qt::Key_Super_R && raw_key != Qt::Key_Escape) {
            const int canonical_key = StormInput::ResolveCanonicalPhysicalQtKey(key_event);
            if (canonical_key != Qt::Key_unknown && canonical_key != 0) {
                const Qt::KeyboardModifiers mods =
                    key_event->modifiers() &
                    (Qt::ShiftModifier | Qt::ControlModifier | Qt::AltModifier |
                     Qt::MetaModifier | Qt::KeypadModifier);
                key_sequence->setKeySequence(
                    QKeySequence(QKeyCombination(mods, static_cast<Qt::Key>(canonical_key))));
                return true;
            }
        }
    }
    return QDialog::eventFilter(obj, event);
}

void SequenceDialog::closeEvent(QCloseEvent*) {
    reject();
}
