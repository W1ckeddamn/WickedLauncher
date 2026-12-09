// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Wicked Launcher - Minecraft Launcher
 *  Copyright (C) 2026 Wicked Launcher Contributors
 */

#pragma once

#include <QString>

#include "InstanceTask.h"
#include "ServerManager.h"

/**
 * Creates a dedicated server instance and downloads its server into <instance>/server.
 *
 * The server settings are written to wicked-server.json with a folder relative to the instance,
 * so the instance keeps working after it is moved out of the staging folder.
 */
class ServerInstanceCreationTask final : public InstanceTask {
    Q_OBJECT

   public:
    ServerInstanceCreationTask(ServerManager::Kind kind, QString minecraftVersion);

   protected:
    void executeTask() override;

   private:
    ServerManager::Kind m_kind;
    QString m_minecraftVersion;
};
