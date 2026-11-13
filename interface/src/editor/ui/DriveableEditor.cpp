//
//  DriveableEditor.cpp
//  interface/src/editor/ui
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#include "DriveableEditor.h"

#include <QtCore/QTimer>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QPushButton>

#include <DependencyManager.h>

#include "../CollisionBaker.h"

DriveableEditor::DriveableEditor(const PropertySpec& spec, QWidget* parent) : PropertyEditor(spec, parent) {
    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    _line = new QLabel(this);
    _line->setObjectName("EditorInspectorNote");
    _line->setWordWrap(true);
    layout->addWidget(_line, 1);
    _button = new QPushButton(this);
    _button->setObjectName("EditorInspectorButton");
    layout->addWidget(_button, 0, Qt::AlignTop);
    connect(_button, &QPushButton::clicked, this, &DriveableEditor::press);

    auto baker = DependencyManager::get<CollisionBaker>();
    connect(baker.data(), &CollisionBaker::changed, this, [this](const QUuid& id) {
        if (id.isNull() || _ids.contains(id)) {
            refresh();
        }
    });
    connect(baker.data(), &CollisionBaker::finished, this, [this](const QUuid& id, bool ok, const QString& words) {
        if (ok) {
            _problems.remove(id);
        } else {
            _problems.insert(id, words);
        }
        if (_ids.contains(id)) {
            refresh();
        }
    });
    _lookTimer = new QTimer(this);
    _lookTimer->setInterval(1000);
    connect(_lookTimer, &QTimer::timeout, this, [this] {
        if (!isVisible()) {
            _lookTimer->stop();
            return;
        }
        auto baker = DependencyManager::get<CollisionBaker>();
        for (const QUuid& id : _ids) {
            baker->look(id);
        }
    });
    refresh();
}

QWidget* DriveableEditor::createLabel(QWidget* parent) {
    return new QWidget(parent);
}

void DriveableEditor::setValue(const QVariant& value, bool mixed) {
    _value = value;
    _mixed = mixed;
    refresh();
}

void DriveableEditor::setEntities(const QList<QUuid>& ids) {
    _ids = ids;
    refresh();
}

void DriveableEditor::words(const QList<QUuid>& ids, const QString& lastProblem, QString& line, QString& button) {
    auto baker = DependencyManager::get<CollisionBaker>();
    line.clear();
    button.clear();
    if (ids.isEmpty()) {
        return;
    }
    if (ids.size() > 1) {
        // several: how many can be driven on, and one button for those that can't yet
        int driveable = 0, working = 0, canBake = 0, changed = 0, gone = 0;
        for (const QUuid& id : ids) {
            switch (baker->state(id)) {
                case CollisionBaker::State::Driveable: driveable++; break;
                case CollisionBaker::State::Changed: driveable++; changed++; break;
                case CollisionBaker::State::Gone: driveable++; gone++; break;
                case CollisionBaker::State::Working: working++; break;
                case CollisionBaker::State::NotYet: canBake += baker->refusal(id).isEmpty() ? 1 : 0; break;
                default: break;
            }
        }
        line = working > 0 ? QString("Making driveable… %1 to go").arg(working)
            : QString("Vehicles can drive on %1 of these %2").arg(driveable).arg(ids.size());
        if (working == 0 && changed > 0) {
            line += QString("; %1 changed since").arg(changed);
        }
        if (working == 0 && gone > 0) {
            line += QString("; %1 with a collision file that is private or gone").arg(gone);
        }
        button = working > 0 ? QString() : canBake > 0 ? QString("Make Driveable")
            : changed + gone > 0 ? QString("Update") : QString();
        return;
    }
    const QUuid id = ids.first();
    switch (baker->state(id)) {
        case CollisionBaker::State::Driveable: {
            line = "Vehicles can drive on this";
            // a shape simplified from a model too detailed: how closely it follows the model, at the entity's size
            const float within = baker->simplifiedWithin(id);
            if (within > 0.0f) {
                line += QString(" (simplified, within %1 mm at this size)").arg(qMax(1, qRound(within * 1000.0f)));
            }
            break;
        }
        case CollisionBaker::State::Changed:
            line = "The model changed: vehicles still drive on the old shape";
            button = "Update";
            break;
        case CollisionBaker::State::Gone:
            // the world's server keeps the file it fetched until it next starts, so vehicles drive on for now
            line = lastProblem.isEmpty()
                ? QString("Its collision file is private or gone: vehicles will stop driving on this when the world restarts")
                : lastProblem.endsWith('.') ? lastProblem : lastProblem + ".";
            button = "Update";
            break;
        case CollisionBaker::State::Working:
            if (baker->working() != id) {
                line = "Waiting to be made driveable…";
            } else if (baker->percent() > 0) {
                line = QString("Making driveable… %1%").arg(baker->percent());
            } else {
                line = "Making driveable…";
            }
            break;
        case CollisionBaker::State::NotYet: {
            QString why = baker->refusal(id);
            if (!why.isEmpty()) {
                // nothing a press would mend: the reason, no button
                line = why.startsWith("Sign in") ? why : "Vehicles can't drive on this yet. " + why + ".";
            } else if (!lastProblem.isEmpty()) {
                line = lastProblem.endsWith('.') ? lastProblem : lastProblem + ".";
                button = "Make Driveable";
            } else {
                line = "Vehicles can't drive on this yet";
                button = "Make Driveable";
            }
            break;
        }
        default:
            break;
    }
}

void DriveableEditor::refresh() {
    auto baker = DependencyManager::get<CollisionBaker>();
    for (const QUuid& id : _ids) {
        baker->look(id);
    }
    if (!_ids.isEmpty() && isVisible() && !_lookTimer->isActive()) {
        _lookTimer->start();
    }
    QString line, button;
    words(_ids, _ids.size() == 1 ? _problems.value(_ids.first()) : QString(), line, button);
    _line->setText(line);
    _button->setText(button);
    _button->setVisible(!button.isEmpty());
}

void DriveableEditor::press() {
    // the builder's own action: the one place this editor starts a bake
    auto baker = DependencyManager::get<CollisionBaker>();
    for (const QUuid& id : _ids) {
        const CollisionBaker::State state = baker->state(id);
        if ((state == CollisionBaker::State::NotYet || state == CollisionBaker::State::Changed
                || state == CollisionBaker::State::Gone) && baker->refusal(id).isEmpty()) {
            _problems.remove(id);
            baker->bake(id);
        }
    }
    refresh();
}
