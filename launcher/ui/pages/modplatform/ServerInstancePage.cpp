// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Wicked Launcher - Minecraft Launcher
 *  Copyright (C) 2026 Wicked Launcher Contributors
 */

#include "ServerInstancePage.h"

#include <QButtonGroup>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QRadioButton>
#include <QRegularExpression>
#include <QVBoxLayout>

#include "Application.h"
#include "Filter.h"
#include "meta/Index.h"
#include "minecraft/server/ServerInstanceCreationTask.h"
#include "ui/dialogs/NewInstanceDialog.h"
#include "ui/widgets/VersionSelectWidget.h"

namespace {
QString describeKind(ServerManager::Kind kind)
{
    switch (kind) {
        case ServerManager::Kind::Vanilla:
            return ServerInstancePage::tr("Official Mojang server. No plugins or mods.");
        case ServerManager::Kind::Paper:
            return ServerInstancePage::tr("High-performance server with plugin support. A good default for most servers.");
        case ServerManager::Kind::Purpur:
            return ServerInstancePage::tr("Paper-based server with extra gameplay settings and plugin support.");
        case ServerManager::Kind::Fabric:
            return ServerInstancePage::tr("Modded server using the Fabric loader. Put Fabric mods into the server's mods folder.");
        default:
            break;
    }
    return {};
}
}  // namespace

ServerInstancePage::ServerInstancePage(NewInstanceDialog* dialog, QWidget* parent) : QWidget(parent), m_dialog(dialog)
{
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);

    auto* versionGroup = new QGroupBox(tr("Minecraft version"), this);
    auto* versionLayout = new QVBoxLayout(versionGroup);
    m_versionList = new VersionSelectWidget(versionGroup);
    m_versionList->setEmptyString(tr("No Minecraft versions are available."));
    versionLayout->addWidget(m_versionList);
    auto* refreshRow = new QHBoxLayout;
    refreshRow->addStretch(1);
    auto* refreshButton = new QPushButton(tr("Refresh"), versionGroup);
    refreshRow->addWidget(refreshButton);
    versionLayout->addLayout(refreshRow);
    layout->addWidget(versionGroup, 1);

    auto* kindBox = new QGroupBox(tr("Server type"), this);
    auto* kindLayout = new QVBoxLayout(kindBox);
    auto* kindRow = new QHBoxLayout;
    m_kindGroup = new QButtonGroup(this);
    const struct {
        ServerManager::Kind kind;
        QString label;
    } kinds[] = {
        { ServerManager::Kind::Vanilla, tr("Vanilla") },
        { ServerManager::Kind::Paper, tr("Paper") },
        { ServerManager::Kind::Purpur, tr("Purpur") },
        { ServerManager::Kind::Fabric, tr("Fabric") },
    };
    for (const auto& entry : kinds) {
        auto* button = new QRadioButton(entry.label, kindBox);
        m_kindGroup->addButton(button, static_cast<int>(entry.kind));
        kindRow->addWidget(button);
    }
    kindRow->addStretch(1);
    m_kindGroup->button(static_cast<int>(ServerManager::Kind::Paper))->setChecked(true);
    kindLayout->addLayout(kindRow);

    m_descriptionLabel = new QLabel(kindBox);
    m_descriptionLabel->setWordWrap(true);
    kindLayout->addWidget(m_descriptionLabel);

    auto* importHint = new QLabel(tr("Forge and NeoForge servers need their official installer. Create one there, then use "
                                     "\"Import Server\" on the server page of any server instance."),
                                  kindBox);
    importHint->setWordWrap(true);
    kindLayout->addWidget(importHint);
    layout->addWidget(kindBox);

    // Paper and Purpur only publish builds for releases.
    m_versionList->setFilter(BaseVersionList::TypeRole, Filters::regexp(QRegularExpression(QStringLiteral("release"))));

    connect(m_versionList, &VersionSelectWidget::selectedVersionChanged, this, &ServerInstancePage::setSelectedVersion);
    connect(refreshButton, &QPushButton::clicked, this, [this] { m_versionList->loadList(true); });
    connect(m_kindGroup, &QButtonGroup::idToggled, this, [this](int, bool checked) {
        if (checked) {
            updateDescription();
            suggestCurrent();
        }
    });

    updateDescription();
}

void ServerInstancePage::openedImpl()
{
    if (!m_initialized) {
        auto vlist = APPLICATION->metadataIndex()->get(QStringLiteral("net.minecraft"));
        m_versionList->initialize(vlist.get());
        m_initialized = true;
    }
    suggestCurrent();
}

ServerManager::Kind ServerInstancePage::selectedKind() const
{
    const int id = m_kindGroup->checkedId();
    return id < 0 ? ServerManager::Kind::Paper : static_cast<ServerManager::Kind>(id);
}

void ServerInstancePage::setSelectedVersion(BaseVersion::Ptr version)
{
    m_selectedVersion = std::move(version);
    suggestCurrent();
}

void ServerInstancePage::updateDescription()
{
    m_descriptionLabel->setText(describeKind(selectedKind()));
}

void ServerInstancePage::suggestCurrent()
{
    if (!isOpened) {
        return;
    }
    if (!m_selectedVersion) {
        m_dialog->setSuggestedPack();
        return;
    }

    const auto version = m_selectedVersion->descriptor();
    const auto kind = selectedKind();
    m_dialog->setSuggestedPack(tr("%1 %2 Server").arg(ServerManager::kindName(kind), version), new ServerInstanceCreationTask(kind, version));
    m_dialog->setSuggestedIcon(QStringLiteral("server"));
}
