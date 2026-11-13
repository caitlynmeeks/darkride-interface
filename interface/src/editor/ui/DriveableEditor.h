//
//  DriveableEditor.h
//  interface/src/editor/ui
//
//  The Inspector's line under a Model's Collision Shape while the shape is the exact one and the model is not dynamic:
//  whether vehicles can drive on it (its collision file is recorded, CollisionBaker.h), and at most one button, Make
//  Driveable. The press is the builder's own action, the only thing that starts a bake from here.
//
//  Copyright 2026 Darkride.
//
//  Distributed under the MIT License.
//  See the accompanying file LICENSE-MIT or https://opensource.org/licenses/MIT
//

#ifndef hifi_DriveableEditor_h
#define hifi_DriveableEditor_h

#include <QtCore/QHash>
#include <QtCore/QList>
#include <QtCore/QUuid>

#include "PropertyEditors.h"

class QLabel;
class QPushButton;
class QTimer;

class DriveableEditor : public PropertyEditor {
    Q_OBJECT
public:
    DriveableEditor(const PropertySpec& spec, QWidget* parent = nullptr);
    // the line says it all: the editor takes the whole width, with no label beside it
    QWidget* createLabel(QWidget* parent) override;
    void setValue(const QVariant& value, bool mixed) override;
    QVariant currentValue() const override { return _value; }
    bool isMixed() const override { return _mixed; }
    // the entities shown, which the button makes driveable
    void setEntities(const QList<QUuid>& ids);

    // the line and the button's words ("" = no button) for these entities now; lastProblem: why the last bake of the
    // one entity shown failed, or ""
    static void words(const QList<QUuid>& ids, const QString& lastProblem, QString& line, QString& button);

private:
    void refresh();
    void press();

    QLabel* _line { nullptr };
    QPushButton* _button { nullptr };
    QTimer* _lookTimer { nullptr };   // while shown: the file's header and the model may arrive later
    QVariant _value;
    bool _mixed { false };
    QList<QUuid> _ids;
    QHash<QUuid, QString> _problems;   // why an entity's last bake failed, until its next one
};

#endif // hifi_DriveableEditor_h
