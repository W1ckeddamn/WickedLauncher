// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Wicked Launcher - Minecraft Launcher
 *  Copyright (C) 2026 Wicked Launcher Contributors
 */

#include "ServerInstanceCreationTask.h"

#include <memory>
#include <utility>

#include "Application.h"
#include "FileSystem.h"
#include "ServerInstallTask.h"
#include "minecraft/MinecraftInstance.h"
#include "minecraft/PackProfile.h"
#include "settings/INISettingsObject.h"

ServerInstanceCreationTask::ServerInstanceCreationTask(ServerManager::Kind kind, QString minecraftVersion)
    : m_kind(kind), m_minecraftVersion(std::move(minecraftVersion))
{}

void ServerInstanceCreationTask::executeTask()
{
    setStatus(tr("Creating a %1 %2 server").arg(ServerManager::kindName(m_kind), m_minecraftVersion));

    ServerManager::Config config;
    {
        auto instance = std::make_unique<MinecraftInstance>(
            m_globalSettings, std::make_unique<INISettingsObject>(FS::PathCombine(m_stagingPath, "instance.cfg")), m_stagingPath);
        const SettingsObject::Lock lock(instance->settings());

        auto* components = instance->getPackProfile();
        components->buildingFromScratch();
        components->setComponentVersion("net.minecraft", m_minecraftVersion, true);

        instance->setName(name());
        const bool defaultIcon = m_instIcon.isEmpty() || m_instIcon == QStringLiteral("default");
        instance->setIconKey(defaultIcon ? QStringLiteral("server") : m_instIcon);
        instance->setServerOnly(true);

        components->saveNow();

        // Java and memory come from the instance (and so from the global settings).
        config = ServerManager::defaultConfig(instance.get());
    }
    config.kind = m_kind;
    config.minecraftVersion = m_minecraftVersion;

    auto install = makeShared<ServerInstallTask>(APPLICATION->network(), config.directory, m_kind, m_minecraftVersion);
    // m_gameFilesTask keeps the install task alive, so a raw pointer is safe here.
    auto* installTask = install.get();
    connect(installTask, &Task::finished, this, [this, installTask, config]() mutable {
        if (!isRunning()) {
            return;
        }
        if (installTask->wasSuccessful()) {
            config.jar = installTask->jarName();
            config.argsFile = installTask->argsFile();
            QString error;
            if (!ServerManager::saveConfig(FS::PathCombine(m_stagingPath, QStringLiteral("wicked-server.json")), config, &error)) {
                emitFailed(error);
                return;
            }
            emitSucceeded();
        } else if (installTask->getState() == Task::State::AbortedByUser) {
            emitAborted();
        } else {
            emitFailed(installTask->failReason());
        }
    });
    propagateFromOther(install.get());

    setAbortable(true);
    m_gameFilesTask = install;
    install->start();
}
