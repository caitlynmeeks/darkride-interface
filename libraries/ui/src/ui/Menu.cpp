//
//  Created by Stephen Birarda on 8/12/13.
//  Copyright 2013 High Fidelity, Inc.
//
//  Distributed under the Apache License, Version 2.0.
//  See the accompanying file LICENSE or http://www.apache.org/licenses/LICENSE-2.0.html
//

#include "Menu.h"

#include <QtCore/QThread>
#include <QtCore/QDebug>
#include <QShortcut>   // QtWidgets in Qt 5, QtGui in Qt 6

#include <SavedNames.h>
#include <SettingHandle.h>
#include <SettingKey.h>
#include <shared/QtHelpers.h>

#include "../VrMenu.h"
#include "../OffscreenUi.h"

#include "Logging.h"
using namespace ui;

static QList<QString> groups;

// The menus' own record of the ticks they saved, under "private/" (which no script writes): a start loads only the
// ticks the record names. The first start after an update has no record yet and loads every tick once, as before.
static const QString SAVED_TICKS_KEY { "private/menuTicksSaved" };
static Setting::SavedNames ticksToLoad;     // read at the start of a load
static QStringList ticksSaved;              // the names one save wrote, in order

Menu::Menu() {}

void Menu::toggleAdvancedMenus() {
    setGroupingIsVisible("Advanced", !getGroupingIsVisible("Advanced"));
}

void Menu::toggleDeveloperMenus() {
    setGroupingIsVisible("Developer", !getGroupingIsVisible("Developer"));
}

void Menu::loadSettings() {
    ticksToLoad = Setting::SavedNames::read(Settings().value(SAVED_TICKS_KEY));
    if (ticksToLoad.state() == Setting::SavedNames::State::Malformed) {
        qCWarning(uiLogging) << "The record of the menus' saved ticks can't be read: no tick is loaded this start; "
                                "the menus keep their defaults, and the next save writes a new record";
    }
    // every name the menus saved is the app's from here on, whether its item is in the menus at this start or not
    for (const QString& name : ticksToLoad.names()) {
        Setting::protectAppKey(name);
    }
    scanMenuBar(&Menu::loadAction);
}

void Menu::saveSettings() {
    scanMenuBar(&Menu::saveAction);
}

void Menu::loadAction(Settings& settings, QAction& action) {
    QString prefix;
    for (QString group : groups) {
        prefix += group;
        prefix += "/";
    }
    // a tick is the person's own choice, kept by the app: the name it is kept under is the app's from here on
    Setting::protectAppKey(prefix + action.text());
    if (!ticksToLoad.loads(prefix + action.text())) {
        return;     // not a tick the menus saved: the item keeps its default
    }
    if (action.isChecked() != settings.value(prefix + action.text(), action.isChecked()).toBool()) {
        action.trigger();
    }
}

void Menu::saveAction(Settings& settings, QAction& action) {
    QString prefix;
    for (QString group : groups) {
        prefix += group;
        prefix += "/";
    }
    Setting::protectAppKey(prefix + action.text());
    settings.setValue(prefix + action.text(), action.isChecked());
    ticksSaved.append(prefix + action.text());
}

void Menu::scanMenuBar(settingsAction modifySetting) {
    Settings settings;
    const bool saving = modifySetting == &Menu::saveAction;
    if (saving) {
        ticksSaved.clear();
    }
    const QList<QMenu*> menus = findChildren<QMenu*>();
    for (QMenu* menu : menus) {
        scanMenu(*menu, modifySetting, settings);
    }
    if (saving) {
        // with the ticks, in the same pass: exactly the names this save wrote (an item under two menus has two)
        settings.setValue(SAVED_TICKS_KEY, Setting::SavedNames::stored(ticksSaved));
        ticksSaved.clear();
    }
}

void Menu::scanMenu(QMenu& menu, settingsAction modifySetting, Settings& settings) {
    groups.push_back(menu.title());

//    settings.beginGroup(menu.title());
    const QList<QAction*> actions = menu.actions();
    for (QAction* action : actions) {
        if (action->menu()) {
            scanMenu(*action->menu(), modifySetting, settings);
        } else if (action->isCheckable() && !action->property(TICK_NOT_SAVED).toBool()) {
            modifySetting(settings, *action);
        }
    }
//    settings.endGroup();

    groups.pop_back();
}

void Menu::addDisabledActionAndSeparator(MenuWrapper* destinationMenu, const QString& actionName,
                                            int menuItemLocation, const QString& grouping) {
    QAction* actionBefore = NULL;
    QAction* separator;
    QAction* separatorText;

    if (menuItemLocation >= 0 && destinationMenu->actions().size() > menuItemLocation) {
        actionBefore = destinationMenu->actions()[menuItemLocation];
    }
    if (actionBefore) {
        separator = new QAction("",destinationMenu);
        destinationMenu->insertAction(actionBefore, separator);
        separator->setSeparator(true);

        separatorText = new QAction(actionName,destinationMenu);
        separatorText->setEnabled(false);
        destinationMenu->insertAction(actionBefore, separatorText);

    } else {
        separator = destinationMenu->addSeparator();
        separatorText = destinationMenu->addAction(actionName);
        separatorText->setEnabled(false);
    }

    if (isValidGrouping(grouping)) {
        _groupingActions[grouping] << separator;
        _groupingActions[grouping] << separatorText;
        bool isVisible = getGroupingIsVisible(grouping);
        separator->setVisible(isVisible);
        separatorText->setVisible(isVisible);
    }
}

QAction* Menu::addActionToQMenuAndActionHash(MenuWrapper* destinationMenu,
                                             const QString& actionName,
                                             const QKeySequence& shortcut,
                                             const QObject* receiver,
                                             const char* member,
                                             QAction::MenuRole role,
                                             int menuItemLocation,
                                             const QString& grouping) {
    QAction* action = NULL;
    QAction* actionBefore = NULL;

    if (menuItemLocation >= 0 && destinationMenu->actions().size() > menuItemLocation) {
        actionBefore = destinationMenu->actions()[menuItemLocation];
    }

    if (!actionBefore) {
        if (receiver && member) {
            action = destinationMenu->addAction(actionName, receiver, member, shortcut);
        } else {
            action = destinationMenu->addAction(actionName);
            action->setShortcut(shortcut);
            action->setShortcutVisibleInContextMenu(true);
        }
    } else {
        action = new QAction(actionName, destinationMenu);
        action->setShortcut(shortcut);
        action->setShortcutVisibleInContextMenu(true);
        destinationMenu->insertAction(actionBefore, action);

        if (receiver && member) {
            connect(action, SIGNAL(triggered()), receiver, member);
        }
    }
    action->setMenuRole(role);

    _actionHash.insert(actionName, action);

    if (isValidGrouping(grouping)) {
        _groupingActions[grouping] << action;
        action->setVisible(getGroupingIsVisible(grouping));
    }

    return action;
}

QAction* Menu::addActionToQMenuAndActionHash(MenuWrapper* destinationMenu,
                                             QAction* action,
                                             const QString& actionName,
                                             const QKeySequence& shortcut,
                                             QAction::MenuRole role,
                                             int menuItemLocation,
                                             const QString& grouping) {
    QAction* actionBefore = NULL;

    if (menuItemLocation >= 0 && destinationMenu->actions().size() > menuItemLocation) {
        actionBefore = destinationMenu->actions()[menuItemLocation];
    }

    if (!actionName.isEmpty()) {
        action->setText(actionName);
    }

    if (shortcut != 0) {
        action->setShortcut(shortcut);
        action->setShortcutVisibleInContextMenu(true);
    }

    if (role != QAction::NoRole) {
        action->setMenuRole(role);
    }

    if (!actionBefore) {
        destinationMenu->addAction(action);
    } else {
        destinationMenu->insertAction(actionBefore, action);
    }

    _actionHash.insert(action->text(), action);

    if (isValidGrouping(grouping)) {
        _groupingActions[grouping] << action;
        action->setVisible(getGroupingIsVisible(grouping));
    }

    return action;
}

QAction* Menu::addCheckableActionToQMenuAndActionHash(MenuWrapper* destinationMenu,
                                                      const QString& actionName,
                                                      const QKeySequence& shortcut,
                                                      const bool checked,
                                                      const QObject* receiver,
                                                      const char* member,
                                                      int menuItemLocation,
                                                      const QString& grouping) {

    QAction* action = addActionToQMenuAndActionHash(destinationMenu, actionName, shortcut, receiver, member,
                                                        QAction::NoRole, menuItemLocation);
    action->setCheckable(true);
    action->setChecked(checked);

    if (isValidGrouping(grouping)) {
        _groupingActions[grouping] << action;
        action->setVisible(getGroupingIsVisible(grouping));
    }

    return action;
}

QAction* Menu::addCheckableActionToQMenuAndActionHash(MenuWrapper* destinationMenu,
                                                    const QString& actionName,
                                                    const std::function<void(bool)>& handler,
                                                    const QKeySequence& shortcut,
                                                    const bool checked,
                                                    int menuItemLocation,
                                                    const QString& grouping) { 
    auto action = addCheckableActionToQMenuAndActionHash(destinationMenu, actionName, shortcut, checked, nullptr, nullptr, menuItemLocation, grouping);
    connect(action, &QAction::triggered, handler);
    return action;
}

void Menu::removeAction(MenuWrapper* menu, const QString& actionName) {
    auto action = _actionHash.value(actionName);
    menu->removeAction(action);
    _actionHash.remove(actionName);
    for (auto& grouping : _groupingActions) {
        grouping.remove(action);
    }
}

void Menu::setIsOptionChecked(const QString& menuOption, bool isChecked) {
    if (thread() != QThread::currentThread()) {
        BLOCKING_INVOKE_METHOD(this, "setIsOptionChecked",
                    Q_ARG(const QString&, menuOption),
                    Q_ARG(bool, isChecked));
        return;
    }
    QAction* menu = _actionHash.value(menuOption);
    if (menu && menu->isCheckable()) {
        auto wasChecked = menu->isChecked();
        if (wasChecked != isChecked) {
            menu->trigger();
        }
    }
}

bool Menu::isOptionChecked(const QString& menuOption) const {
    const QAction* menu = _actionHash.value(menuOption);
    if (menu) {
        return menu->isChecked();
    }
    return false;
}

void Menu::triggerOption(const QString& menuOption) {
    QAction* action = _actionHash.value(menuOption);
    if (action) {
        action->trigger();
    } else {
        qCDebug(uiLogging) << "NULL Action for menuOption '" << menuOption << "'";
    }
}

QAction* Menu::getActionForOption(const QString& menuOption) {
    return _actionHash.value(menuOption);
}

QAction* Menu::getActionFromName(const QString& menuName, MenuWrapper* menu) {
    QList<QAction*> menuActions;
    if (menu) {
        menuActions = menu->actions();
    } else {
        menuActions = actions();
    }

    for (QAction* menuAction : qAsConst(menuActions)) {
        if (menuName == menuAction->text()) {
            return menuAction;
        }
    }
    return NULL;
}

MenuWrapper* Menu::getSubMenuFromName(const QString& menuName, MenuWrapper* menu) {
    QAction* action = getActionFromName(menuName, menu);
    if (action) {
        return _backMap[action->menu()];
    }
    return NULL;
}

MenuWrapper* Menu::getMenuParent(const QString& menuName, QString& finalMenuPart) {
    QStringList menuTree = menuName.split(">");
    MenuWrapper* parent = NULL;
    MenuWrapper* menu = NULL;
    for (const QString& menuTreePart : qAsConst(menuTree)) {
        parent = menu;
        finalMenuPart = menuTreePart.trimmed();
        menu = getSubMenuFromName(finalMenuPart, parent);
        if (!menu) {
            break;
        }
    }
    return parent;
}

MenuWrapper* Menu::getMenu(const QString& menuName) {
    QStringList menuTree = menuName.split(">");
    MenuWrapper* parent = NULL;
    MenuWrapper* menu = NULL;
    int item = 0;
    for (const QString& menuTreePart : qAsConst(menuTree)) {
        menu = getSubMenuFromName(menuTreePart.trimmed(), parent);
        if (!menu) {
            break;
        }
        parent = menu;
        item++;
    }
    return menu;
}

QAction* Menu::getMenuAction(const QString& menuName) {
    QStringList menuTree = menuName.split(">");
    MenuWrapper* parent = NULL;
    QAction* action = NULL;
    for (const QString& menuTreePart : qAsConst(menuTree)) {
        action = getActionFromName(menuTreePart.trimmed(), parent);
        if (!action) {
            break;
        }
        parent = _backMap[action->menu()];
    }
    return action;
}

int Menu::findPositionOfMenuItem(MenuWrapper* menu, const QString& searchMenuItem) {
    int position = 0;
    foreach(QAction* action, menu->actions()) {
        if (action->text() == searchMenuItem) {
            return position;
        }
        position++;
    }
    return UNSPECIFIED_POSITION; // not found
}

int Menu::positionBeforeSeparatorIfNeeded(MenuWrapper* menu, int requestedPosition) {
    QList<QAction*> menuActions = menu->actions();
    if (requestedPosition > 1 && requestedPosition < menuActions.size()) {
        QAction* beforeRequested = menuActions[requestedPosition - 1];
        if (beforeRequested->isSeparator()) {
            requestedPosition--;
        }
    }
    return requestedPosition;
}

bool Menu::_isSomeSubmenuShown = false;

MenuWrapper* Menu::addMenu(const QString& menuName, const QString& grouping) {
    QStringList menuTree = menuName.split(">");
    MenuWrapper* addTo = NULL;
    MenuWrapper* menu = NULL;
    for (const QString& menuTreePart : qAsConst(menuTree)) {
        menu = getSubMenuFromName(menuTreePart.trimmed(), addTo);
        if (!menu) {
            if (!addTo) {
                menu = new MenuWrapper(*this, QMenuBar::addMenu(menuTreePart.trimmed()));
            } else {
                menu = addTo->addMenu(menuTreePart.trimmed());
            }
        }
        addTo = menu;
    }

    if (isValidGrouping(grouping)) {
        auto action = getMenuAction(menuName);
        if (action) {
            _groupingActions[grouping] << action;
            action->setVisible(getGroupingIsVisible(grouping));
        }
    }

    QMenuBar::repaint();

    // hook our show/hide for popup menus, so we can keep track of whether or not one
    // of our submenus is currently showing.
    if (menu && menu->_realMenu) {
        connect(menu->_realMenu, &QMenu::aboutToShow, []() { _isSomeSubmenuShown = true; });
        connect(menu->_realMenu, &QMenu::aboutToHide, []() { _isSomeSubmenuShown = false; });
    }

    return menu;
}

void Menu::removeMenu(const QString& menuName) {
    QAction* action = getMenuAction(menuName);

    // only proceed if the menu actually exists
    if (action) {
        QString finalMenuPart;
        MenuWrapper* parent = getMenuParent(menuName, finalMenuPart);
        if (parent) {
            parent->removeAction(action);
        } else {
            QMenuBar::removeAction(action);
            auto offscreenUi = DependencyManager::get<OffscreenUi>();
            if (offscreenUi) {
                offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
                    vrMenu->removeAction(action);
                });
            }
        }

        QMenuBar::repaint();
    }
}

bool Menu::menuExists(const QString& menuName) {
    QAction* action = getMenuAction(menuName);

    // only proceed if the menu actually exists
    if (action) {
        return true;
    }
    return false;
}

bool Menu::isMenuEnabled(const QString& menuName) {
    QAction* action = getMenuAction(menuName);

    // only proceed if the menu actually exists
    if (action) {
        return action->isEnabled();
    }
    return false;
}

void Menu::setMenuEnabled(const QString& menuName, bool isEnabled) {
    QAction* action = getMenuAction(menuName);

    // only proceed if the menu actually exists
    if (action) {
        action->setEnabled(isEnabled);
    }
}

void Menu::addSeparator(const QString& menuName, const QString& separatorName, const QString& grouping) {
    MenuWrapper* menuObj = getMenu(menuName);
    if (menuObj) {
        addDisabledActionAndSeparator(menuObj, separatorName);
    }
}

void Menu::removeSeparator(const QString& menuName, const QString& separatorName) {
    MenuWrapper* menu = getMenu(menuName);
    bool separatorRemoved = false;
    if (menu) {
        int textAt = findPositionOfMenuItem(menu, separatorName);
        QList<QAction*> menuActions = menu->actions();
        if (textAt > 0 && textAt < menuActions.size()) {
            QAction* separatorLine = menuActions[textAt - 1];
            if (separatorLine) {
                if (separatorLine->isSeparator()) {
                    QAction* separatorText = menuActions[textAt];
                    menu->removeAction(separatorText);
                    menu->removeAction(separatorLine);
                    separatorRemoved = true;
                }
            }
        }
    }
    if (separatorRemoved) {
        QMenuBar::repaint();
    }
}

void Menu::removeMenuItem(const QString& menu, const QString& menuitem) {
    MenuWrapper* menuObj = getMenu(menu);
    if (menuObj) {
        removeAction(menuObj, menuitem);
        QMenuBar::repaint();
    }
}

bool Menu::menuItemExists(const QString& menu, const QString& menuitem) {
    QAction* menuItemAction = _actionHash.value(menuitem);
    if (menuItemAction) {
        return (getMenu(menu) != NULL);
    }
    return false;
}

bool Menu::getGroupingIsVisible(const QString& grouping) {
    if (grouping.isEmpty() || grouping.isNull()) {
        return true;
    }
    if (_groupingVisible.contains(grouping)) {
        return _groupingVisible[grouping];
    }
    return false;
}

void Menu::setGroupingIsVisible(const QString& grouping, bool isVisible) {
    // NOTE: Default grouping always visible
    if (grouping.isEmpty() || grouping.isNull()) {
        return;
    }
    _groupingVisible[grouping] = isVisible;

    for (auto action: _groupingActions[grouping]) {
        action->setVisible(isVisible);
    }

    QMenuBar::repaint();
}

MenuWrapper::MenuWrapper(ui::Menu& rootMenu, QMenu* menu) : _rootMenu(rootMenu), _realMenu(menu) {
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->addMenu(menu);
        });
    }
    _rootMenu._backMap[menu] = this;
}

QList<QAction*> MenuWrapper::actions() {
    return _realMenu->actions();
}

MenuWrapper* MenuWrapper::addMenu(const QString& menuName) {
    return new MenuWrapper(_rootMenu, _realMenu->addMenu(menuName));
}

void MenuWrapper::setEnabled(bool enabled) {
    _realMenu->setEnabled(enabled);
}

bool MenuWrapper::isVisible() {
    return _realMenu->menuAction()->isVisible();
}

void MenuWrapper::setVisible(bool visible) {
    _realMenu->menuAction()->setVisible(visible);
}

QAction* MenuWrapper::addSeparator() {
    QAction* action = _realMenu->addSeparator();
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->addSeparator(_realMenu);
        });
    }
    return action;
}

void MenuWrapper::addAction(QAction* action) {
    _realMenu->addAction(action);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->addAction(_realMenu, action);
        });
    }
}

QAction* MenuWrapper::addAction(const QString& menuName) {
    QAction* action = _realMenu->addAction(menuName);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->addAction(_realMenu, action);
        });
    }
    return action;
}

QAction* MenuWrapper::addAction(const QString& menuName, const QObject* receiver, const char* member, const QKeySequence& shortcut) {
    QAction* action = _realMenu->addAction(menuName, receiver, member, shortcut);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->addAction(_realMenu, action);
        });
    }
    return action;
}

void MenuWrapper::removeAction(QAction* action) {
    _realMenu->removeAction(action);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->removeAction(action);
        });
    }
}

void MenuWrapper::insertAction(QAction* before, QAction* action) {
    _realMenu->insertAction(before, action);
    auto offscreenUi = DependencyManager::get<OffscreenUi>();
    if (offscreenUi) {
        offscreenUi->addMenuInitializer([=](VrMenu* vrMenu) {
            vrMenu->insertAction(before, action);
        });
    }
}
