// SPDX-License-Identifier: GPL-3.0-only
/*
 *  Wicked Launcher - Minecraft Launcher
 *  Copyright (C) 2026 Wicked Launcher Contributors
 */

#include "ServerInstallTask.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QTemporaryDir>

#include <utility>

#include "BuildConfig.h"
#include "FileSystem.h"

namespace {
const QString s_manifestUrl = QStringLiteral("https://piston-meta.mojang.com/mc/game/version_manifest_v2.json");

// PaperMC retired its v2 downloads API; Fill (v3) is the replacement.
const QString s_paperProjectUrl = QStringLiteral("https://fill.papermc.io/v3/projects/paper");

QString paperBuildsUrl(const QString& version)
{
    return QStringLiteral("https://fill.papermc.io/v3/projects/paper/versions/%1/builds").arg(version);
}

const QString s_purpurProjectUrl = QStringLiteral("https://api.purpurmc.org/v2/purpur");

QString purpurLatestUrl(const QString& version)
{
    return QStringLiteral("https://api.purpurmc.org/v2/purpur/%1/latest").arg(version);
}

QString purpurDownloadUrl(const QString& version, const QString& build)
{
    return QStringLiteral("https://api.purpurmc.org/v2/purpur/%1/%2/download").arg(version, build);
}

//! Paper release channels from most to least stable.
int paperChannelRank(const QString& channel)
{
    const auto upper = channel.toUpper();
    if (upper == QStringLiteral("RECOMMENDED")) {
        return 0;
    }
    if (upper == QStringLiteral("STABLE") || upper == QStringLiteral("DEFAULT")) {
        return 1;
    }
    if (upper == QStringLiteral("BETA")) {
        return 2;
    }
    if (upper == QStringLiteral("ALPHA") || upper == QStringLiteral("EXPERIMENTAL")) {
        return 3;
    }
    return 4;
}

void prepareRequest(QNetworkRequest& request, int timeout)
{
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(timeout);
    // PaperMC asks API clients to identify themselves.
    request.setHeader(QNetworkRequest::UserAgentHeader, BuildConfig.USER_AGENT);
}

QString fabricLoadersUrl(const QString& version)
{
    return QStringLiteral("https://meta.fabricmc.net/v2/versions/loader/%1").arg(version);
}

QString fabricServerJarUrl(const QString& version, const QString& loader, const QString& installer)
{
    return QStringLiteral("https://meta.fabricmc.net/v2/versions/loader/%1/%2/%3/server/jar").arg(version, loader, installer);
}

const QString s_fabricInstallerUrl = QStringLiteral("https://meta.fabricmc.net/v2/versions/installer");

QJsonObject parseObject(const QByteArray& data)
{
    const auto document = QJsonDocument::fromJson(data);
    return document.isObject() ? document.object() : QJsonObject{};
}
}  // namespace

ServerInstallTask::ServerInstallTask(QNetworkAccessManager* network, QString directory, ServerManager::Kind kind, QString minecraftVersion)
    : Task(), m_network(network), m_directory(std::move(directory)), m_kind(kind), m_version(std::move(minecraftVersion))
{
    setAbortable(true);
    setStatus(tr("Preparing the server folder"));
}

ServerInstallTask::~ServerInstallTask()
{
    cancelReply();
    delete m_file;
}

void ServerInstallTask::cancelReply()
{
    auto* reply = std::exchange(m_reply, nullptr);
    if (reply != nullptr) {
        // abort() can emit finished synchronously.
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
    }
}

void ServerInstallTask::executeTask()
{
    if (m_network == nullptr) {
        fail(tr("No network access is available."));
        return;
    }
    if (m_version.trimmed().isEmpty()) {
        fail(tr("No Minecraft version was selected."));
        return;
    }
    if (!FS::ensureFolderPathExists(m_directory)) {
        fail(tr("Could not create the server folder:\n%1").arg(m_directory));
        return;
    }
    if (!QDir(m_directory).isEmpty(QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot)) {
        fail(tr("Choose an empty folder for a new server. Use Import Server for an existing server."));
        return;
    }
    m_stagingDirectory = std::make_unique<QTemporaryDir>(QDir(m_directory).filePath(QStringLiteral(".wicked-install-XXXXXX")));
    if (!m_stagingDirectory->isValid()) {
        fail(tr("Could not create a temporary download folder."));
        return;
    }

    m_jarName = QStringLiteral("server.jar");

    switch (m_kind) {
        case ServerManager::Kind::Vanilla:
            setStatus(tr("Looking up Minecraft %1").arg(m_version));
            enqueueJson(QUrl(s_manifestUrl), [this](const QByteArray& data) { resolveVanilla(data); });
            break;
        case ServerManager::Kind::Fabric:
            setStatus(tr("Looking up Fabric for Minecraft %1").arg(m_version));
            enqueueJson(QUrl(s_manifestUrl), [this](const QByteArray& data) { resolveFabric(data); });
            break;
        case ServerManager::Kind::Paper:
            setStatus(tr("Looking up Paper builds for Minecraft %1").arg(m_version));
            enqueueJson(QUrl(s_paperProjectUrl), [this](const QByteArray& data) { resolvePaperVersions(data); });
            break;
        case ServerManager::Kind::Purpur:
            setStatus(tr("Looking up Purpur builds for Minecraft %1").arg(m_version));
            m_jarName = QStringLiteral("purpur.jar");
            enqueueJson(QUrl(s_purpurProjectUrl), [this](const QByteArray& data) { resolvePurpurVersions(data); });
            break;
        case ServerManager::Kind::Forge:
        case ServerManager::Kind::NeoForge:
            fail(
                tr("Forge and NeoForge servers have to be created with their official installer. "
                   "Create the server elsewhere and use \"Import Server\"."));
            return;
        case ServerManager::Kind::Quilt:
        case ServerManager::Kind::Unknown:
            fail(tr("This server type cannot be created automatically. Create it elsewhere and use \"Import Server\"."));
            return;
    }

    startNext();
}

bool ServerInstallTask::abort()
{
    if (m_aborted) {
        return true;
    }
    m_aborted = true;
    cancelReply();
    if (m_file != nullptr) {
        m_file->cancelWriting();
        delete m_file;
        m_file = nullptr;
    }
    m_steps.clear();
    m_stagingDirectory.reset();
    emitAborted();
    return true;
}

void ServerInstallTask::enqueueJson(const QUrl& url, JsonHandler handler)
{
    m_steps.enqueue({ url, QString(), std::move(handler) });
}

void ServerInstallTask::enqueueDownload(const QUrl& url,
                                        const QString& fileName,
                                        QCryptographicHash::Algorithm hashAlgorithm,
                                        const QString& expectedHash)
{
    if (fileName.isEmpty() || fileName == QStringLiteral(".") || fileName == QStringLiteral("..") || fileName.contains(QLatin1Char('/')) ||
        fileName.contains(QLatin1Char('\\')) || fileName.contains(QLatin1Char(':'))) {
        fail(tr("The server provider returned an invalid file name."));
        return;
    }
    m_steps.enqueue({ url, fileName, nullptr, hashAlgorithm, expectedHash.trimmed().toLower().toLatin1() });
}

void ServerInstallTask::startNext()
{
    if (m_aborted) {
        return;
    }
    if (m_steps.isEmpty()) {
        if (publishDownloads()) {
            m_stagingDirectory.reset();
            emitSucceeded();
        }
        return;
    }

    const auto step = m_steps.dequeue();
    if (step.target.isEmpty()) {
        m_handler = step.handler;
        startJson(step.url);
    } else {
        m_handler = nullptr;
        startDownload(step);
    }
}

void ServerInstallTask::startJson(const QUrl& url)
{
    QNetworkRequest request(url);
    prepareRequest(request, 60000);

    m_json.clear();
    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        if (m_reply != nullptr) {
            m_json.append(m_reply->readAll());
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, &ServerInstallTask::finishJson);
}

void ServerInstallTask::startDownload(const Step& step)
{
    const auto& target = step.target;
    const auto path = m_stagingDirectory->filePath(target);
    m_file = new QSaveFile(path);
    if (!m_file->open(QIODevice::WriteOnly)) {
        delete m_file;
        m_file = nullptr;
        fail(tr("Could not write %1").arg(path));
        return;
    }

    setStatus(tr("Downloading %1").arg(target));
    setDetails(path);

    m_downloadName = target;
    m_expectedHash = step.expectedHash;
    m_hash = m_expectedHash.isEmpty() ? nullptr : std::make_unique<QCryptographicHash>(step.hashAlgorithm);

    QNetworkRequest request(step.url);
    prepareRequest(request, 120000);

    m_reply = m_network->get(request);
    connect(m_reply, &QNetworkReply::readyRead, this, [this] {
        if (m_reply != nullptr && m_file != nullptr) {
            const auto chunk = m_reply->readAll();
            m_file->write(chunk);
            if (m_hash) {
                m_hash->addData(chunk);
            }
        }
    });
    connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
        if (total > 0) {
            setProgress(received, total);
        }
    });
    connect(m_reply, &QNetworkReply::finished, this, &ServerInstallTask::finishDownload);
}

void ServerInstallTask::finishJson()
{
    auto* reply = m_reply;
    m_reply = nullptr;
    if (reply == nullptr) {
        return;
    }
    const auto error = reply->error();
    const auto errorString = reply->errorString();
    const auto data = m_json + reply->readAll();
    reply->deleteLater();

    if (m_aborted) {
        return;
    }
    if (error != QNetworkReply::NoError) {
        fail(tr("The download failed: %1").arg(errorString));
        return;
    }

    if (m_handler) {
        auto handler = std::move(m_handler);
        m_handler = nullptr;
        handler(data);
    }
    if (!m_aborted) {
        startNext();
    }
}

void ServerInstallTask::finishDownload()
{
    auto* reply = m_reply;
    m_reply = nullptr;
    if (reply == nullptr) {
        return;
    }
    const auto error = reply->error();
    const auto errorString = reply->errorString();
    reply->deleteLater();

    if (m_aborted) {
        return;
    }
    if (error != QNetworkReply::NoError) {
        if (m_file != nullptr) {
            m_file->cancelWriting();
            delete m_file;
            m_file = nullptr;
        }
        fail(tr("The download failed: %1").arg(errorString));
        return;
    }

    if (m_file != nullptr) {
        const auto rest = reply->readAll();
        m_file->write(rest);
        if (m_hash) {
            m_hash->addData(rest);
            const auto actual = m_hash->result().toHex();
            m_hash.reset();
            if (actual != m_expectedHash) {
                m_file->cancelWriting();
                delete m_file;
                m_file = nullptr;
                fail(tr("The downloaded %1 is damaged (checksum mismatch). Try again.").arg(m_downloadName));
                return;
            }
        }
        if (!m_file->commit()) {
            const auto fileError = m_file->errorString();
            delete m_file;
            m_file = nullptr;
            fail(tr("The downloaded file could not be saved: %1").arg(fileError));
            return;
        }
        delete m_file;
        m_file = nullptr;
    }
    startNext();
}

void ServerInstallTask::fail(const QString& reason)
{
    if (m_aborted) {
        return;
    }
    m_aborted = true;
    m_steps.clear();
    cancelReply();
    if (m_file != nullptr) {
        m_file->cancelWriting();
        delete m_file;
        m_file = nullptr;
    }
    m_stagingDirectory.reset();
    emitFailed(reason);
}

bool ServerInstallTask::publishDownloads()
{
    // Downloads stay private until every request has completed. Never replace existing files.
    const QDir staging(m_stagingDirectory->path());
    const QDir destination(m_directory);
    const auto files = staging.entryList(QDir::Files);
    for (const auto& name : files) {
        const QFileInfo existing(destination.filePath(name));
        if (existing.exists() || existing.isSymLink()) {
            fail(tr("Could not install %1. Existing files will not be replaced.").arg(existing.filePath()));
            return false;
        }
    }
    QStringList published;
    for (const auto& name : files) {
        if (!QFile::rename(staging.filePath(name), destination.filePath(name))) {
            for (const auto& previous : published) {
                QFile::rename(destination.filePath(previous), staging.filePath(previous));
            }
            fail(tr("Could not install %1. Existing files will not be replaced.").arg(destination.filePath(name)));
            return false;
        }
        published.append(name);
    }
    return true;
}

void ServerInstallTask::resolveVanilla(const QByteArray& data)
{
    const auto object = parseObject(data);
    for (const auto& value : object.value(QStringLiteral("versions")).toArray()) {
        const auto version = value.toObject();
        if (version.value(QStringLiteral("id")).toString() != m_version) {
            continue;
        }
        const auto url = version.value(QStringLiteral("url")).toString();
        if (url.isEmpty()) {
            break;
        }
        enqueueJson(QUrl(url), [this](const QByteArray& versionData) {
            const auto downloads = parseObject(versionData).value(QStringLiteral("downloads")).toObject();
            const auto server = downloads.value(QStringLiteral("server")).toObject();
            const auto serverUrl = server.value(QStringLiteral("url")).toString();
            if (serverUrl.isEmpty()) {
                fail(tr("Minecraft %1 has no downloadable server jar.").arg(m_version));
                return;
            }
            enqueueDownload(QUrl(serverUrl), QStringLiteral("server.jar"), QCryptographicHash::Sha1,
                            server.value(QStringLiteral("sha1")).toString());
        });
        return;
    }
    fail(tr("Minecraft %1 was not found in Mojang's version list.").arg(m_version));
}

void ServerInstallTask::resolveFabric(const QByteArray& data)
{
    const auto object = parseObject(data);
    QString versionUrl;
    for (const auto& value : object.value(QStringLiteral("versions")).toArray()) {
        const auto version = value.toObject();
        if (version.value(QStringLiteral("id")).toString() == m_version) {
            versionUrl = version.value(QStringLiteral("url")).toString();
            break;
        }
    }
    if (versionUrl.isEmpty()) {
        fail(tr("Minecraft %1 was not found in Mojang's version list.").arg(m_version));
        return;
    }

    enqueueJson(QUrl(versionUrl), [this](const QByteArray& versionData) {
        const auto downloads = parseObject(versionData).value(QStringLiteral("downloads")).toObject();
        const auto server = downloads.value(QStringLiteral("server")).toObject();
        m_vanillaServerUrl = server.value(QStringLiteral("url")).toString();
        m_vanillaServerSha1 = server.value(QStringLiteral("sha1")).toString();
        if (m_vanillaServerUrl.isEmpty()) {
            fail(tr("Minecraft %1 has no downloadable server jar.").arg(m_version));
            return;
        }

        enqueueJson(QUrl(fabricLoadersUrl(m_version)), [this](const QByteArray& loaderData) {
            const auto loaders = QJsonDocument::fromJson(loaderData).array();
            QString loaderVersion;
            for (const auto& value : loaders) {
                const auto loader = value.toObject().value(QStringLiteral("loader")).toObject();
                const auto candidate = loader.value(QStringLiteral("version")).toString();
                if (candidate.isEmpty()) {
                    continue;
                }
                loaderVersion = candidate;
                if (loader.value(QStringLiteral("stable")).toBool()) {
                    break;
                }
            }
            if (loaderVersion.isEmpty()) {
                fail(tr("Fabric has no loader for Minecraft %1.").arg(m_version));
                return;
            }

            enqueueJson(QUrl(s_fabricInstallerUrl), [this, loaderVersion](const QByteArray& installerData) {
                QString installerVersion;
                for (const auto& value : QJsonDocument::fromJson(installerData).array()) {
                    const auto installer = value.toObject();
                    const auto candidate = installer.value(QStringLiteral("version")).toString();
                    if (candidate.isEmpty()) {
                        continue;
                    }
                    installerVersion = candidate;
                    if (installer.value(QStringLiteral("stable")).toBool()) {
                        break;
                    }
                }
                if (installerVersion.isEmpty()) {
                    fail(tr("Fabric returned no installer version."));
                    return;
                }

                m_jarName = QStringLiteral("fabric-server-launch.jar");
                enqueueDownload(QUrl(m_vanillaServerUrl), QStringLiteral("server.jar"), QCryptographicHash::Sha1, m_vanillaServerSha1);
                enqueueDownload(QUrl(fabricServerJarUrl(m_version, loaderVersion, installerVersion)),
                                QStringLiteral("fabric-server-launch.jar"));
            });
        });
    });
}

void ServerInstallTask::resolvePaperVersions(const QByteArray& data)
{
    // {"versions": {"1.21": ["1.21.11", "1.21.10", ...], ...}}
    const auto groups = parseObject(data).value(QStringLiteral("versions")).toObject();
    for (auto it = groups.begin(); it != groups.end(); ++it) {
        for (const auto& value : it.value().toArray()) {
            if (value.toString() == m_version) {
                enqueueJson(QUrl(paperBuildsUrl(m_version)), [this](const QByteArray& builds) { resolvePaperBuilds(builds); });
                return;
            }
        }
    }
    fail(tr("Paper does not have builds for Minecraft %1 yet. Choose another version or server type.").arg(m_version));
}

void ServerInstallTask::resolvePaperBuilds(const QByteArray& data)
{
    const auto builds = QJsonDocument::fromJson(data).array();
    QJsonObject best;
    int bestRank = 0;
    qint64 bestId = -1;
    for (const auto& value : builds) {
        const auto build = value.toObject();
        const auto download = build.value(QStringLiteral("downloads")).toObject().value(QStringLiteral("server:default")).toObject();
        if (download.value(QStringLiteral("url")).toString().isEmpty()) {
            continue;
        }
        const int rank = paperChannelRank(build.value(QStringLiteral("channel")).toString());
        const auto id = build.value(QStringLiteral("id")).toVariant().toLongLong();
        if (bestId < 0 || rank < bestRank || (rank == bestRank && id > bestId)) {
            best = build;
            bestRank = rank;
            bestId = id;
        }
    }
    if (bestId < 0) {
        fail(tr("Paper has no builds for Minecraft %1.").arg(m_version));
        return;
    }

    const auto download = best.value(QStringLiteral("downloads")).toObject().value(QStringLiteral("server:default")).toObject();
    const auto name = download.value(QStringLiteral("name")).toString(QStringLiteral("paper-%1-%2.jar").arg(m_version).arg(bestId));
    const auto sha256 = download.value(QStringLiteral("checksums")).toObject().value(QStringLiteral("sha256")).toString();
    const auto channel = best.value(QStringLiteral("channel")).toString();
    setStatus(tr("Downloading Paper %1 build %2 (%3)").arg(m_version).arg(bestId).arg(channel.toLower()));
    m_jarName = name;
    enqueueDownload(QUrl(download.value(QStringLiteral("url")).toString()), name, QCryptographicHash::Sha256, sha256);
}

void ServerInstallTask::resolvePurpurVersions(const QByteArray& data)
{
    const auto object = parseObject(data);
    for (const auto& value : object.value(QStringLiteral("versions")).toArray()) {
        if (value.toString() == m_version) {
            enqueueJson(QUrl(purpurLatestUrl(m_version)), [this](const QByteArray& build) { resolvePurpurBuild(build); });
            return;
        }
    }
    const auto current = object.value(QStringLiteral("metadata")).toObject().value(QStringLiteral("current")).toString();
    if (current.isEmpty()) {
        fail(tr("Purpur does not have builds for Minecraft %1 yet. Choose another version or server type.").arg(m_version));
    } else {
        fail(tr("Purpur does not have builds for Minecraft %1 yet. The newest version Purpur supports is %2.").arg(m_version, current));
    }
}

void ServerInstallTask::resolvePurpurBuild(const QByteArray& data)
{
    const auto build = parseObject(data);
    const auto number = build.value(QStringLiteral("build")).toVariant().toString();
    if (number.isEmpty()) {
        fail(tr("Purpur returned no build for Minecraft %1.").arg(m_version));
        return;
    }
    setStatus(tr("Downloading Purpur %1 build %2").arg(m_version, number));
    enqueueDownload(QUrl(purpurDownloadUrl(m_version, number)), QStringLiteral("purpur.jar"), QCryptographicHash::Md5,
                    build.value(QStringLiteral("md5")).toString());
}
