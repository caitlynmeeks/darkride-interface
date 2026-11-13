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
#include "../Editor.h"

DriveableEditor::DriveableEditor(const PropertySpec& spec, QWidget* parent) : PropertyEditor(spec, parent) {
    auto layout = new QHBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    _line = new QLabel(this);
    _line->setObjectName("EditorInspectorNote");
    _line->setWordWrap(true);
    layout->addWidget(_line, 1);
    _button = new QPushButton(this);
    _button->setAttribute(Qt::WA_LayoutUsesWidgetRect);   // laid out by its real size under a skin too (ScriptEditor.cpp)
    _button->setObjectName("EditorInspectorButton");
    layout->addWidget(_button, 0, Qt::AlignTop);
    _button->setToolTip(collisionrules::whatMakingDoes());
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
    // the sentences themselves are in CollisionRules.h
    auto baker = DependencyManager::get<CollisionBaker>();
    line.clear();
    button.clear();
    if (ids.isEmpty()) {
        return;
    }
    if (ids.size() > 1) {
        collisionrules::Several several;
        for (const QUuid& id : ids) {
            const CollisionBaker::State state = baker->state(id);
            // the button needs only one Model that can be made again: once one is known, the others driven on
            // already are not asked (a finished world selected whole is mostly these)
            const bool ask = state == CollisionBaker::State::NotYet
                || (state == CollisionBaker::State::Driveable && several.again == 0);
            several.count(state, ask && !baker->refusal(id).isEmpty());
        }
        collisionrules::words(several, line, button);
        return;
    }
    const QUuid id = ids.first();
    collisionrules::One one;
    one.state = baker->state(id);
    one.lastProblem = lastProblem;
    one.underWay = baker->working() == id;
    one.percent = baker->percent();
    if (one.state == CollisionBaker::State::NotYet) {
        one.refusal = baker->refusal(id);
    } else if (one.state == CollisionBaker::State::Driveable) {
        one.refusal = baker->refusal(id);   // Make Again is offered only where a bake could run
        one.simplifiedWithin = baker->simplifiedWithin(id);
        one.where = baker->where(id);
        auto editor = DependencyManager::get<Editor>();
        one.modelIsPrivate = editor->isPrivateFileOfMine(baker->modelAddress(id))
            || editor->isPrivateFileOfMine(baker->collisionModelAddress(id));
        one.fromCollisionModel = baker->fromCollisionModel(id);
    } else if (one.state == CollisionBaker::State::Changed) {
        one.collisionModelWaits = baker->collisionModelWaits(id);
    }
    collisionrules::words(one, line, button);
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
    _button->setToolTip(button == collisionrules::makeAgainButton() ? collisionrules::whatMakingAgainDoes()
                                                                    : collisionrules::whatMakingDoes());
    _button->setVisible(!button.isEmpty());
}

void DriveableEditor::press() {
    // the builder's own action: the one place this editor starts a bake
    auto baker = DependencyManager::get<CollisionBaker>();
    const QList<QUuid> wanting = baker->wanting(_ids);
    for (const QUuid& id : wanting) {
        _problems.remove(id);
    }
    if (!wanting.isEmpty()) {
        DependencyManager::get<Editor>()->startDriveableBakes(wanting);
    }
    refresh();
}
