// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Wicked Launcher - Minecraft Launcher
 *  Copyright (C) 2026 Wicked Launcher Contributors
 */

#pragma once

#include <QWidget>

#include "BaseVersion.h"
#include "minecraft/server/ServerManager.h"
#include "ui/pages/BasePage.h"

class NewInstanceDialog;
class QButtonGroup;
class QLabel;
class VersionSelectWidget;

/**
 * "Server" page of the new instance dialog.
 *
 * Picks a Minecraft release and a server type (Vanilla, Paper, Purpur or Fabric); the server itself
 * is downloaded while the instance is created.
 */
class ServerInstancePage final : public QWidget, public BasePage {
    Q_OBJECT

   public:
    explicit ServerInstancePage(NewInstanceDialog* dialog, QWidget* parent = nullptr);

    QString displayName() const override { return tr("Server"); }
    QIcon icon() const override { return QIcon::fromTheme(QStringLiteral("server")); }
    QString id() const override { return QStringLiteral("server"); }
    bool shouldDisplay() const override { return true; }

    void openedImpl() override;

   private:
    ServerManager::Kind selectedKind() const;
    void setSelectedVersion(BaseVersion::Ptr version);
    void updateDescription();
    void suggestCurrent();

    NewInstanceDialog* m_dialog = nullptr;
    VersionSelectWidget* m_versionList = nullptr;
    QButtonGroup* m_kindGroup = nullptr;
    QLabel* m_descriptionLabel = nullptr;
    BaseVersion::Ptr m_selectedVersion;
    bool m_initialized = false;
};
