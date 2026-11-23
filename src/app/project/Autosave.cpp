#include "Autosave.h"

#include "AppSession.h"
#include "media/Paths.h"

#include "destiny/model/ProjectSerializer.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QStandardPaths>
#include <QTimer>
#include <QUuid>

#include <algorithm>

namespace destiny::ui {

namespace {

constexpr const char* kAutosaveSuffix = ".destiny";

QString metaPath(const QString& folder, const QString& key)
{
    return QDir(folder).filePath(key + QStringLiteral(".json"));
}

QString lockPath(const QString& folder, const QString& key)
{
    return QDir(folder).filePath(key + QStringLiteral(".lock"));
}

} // namespace

AutosaveController::AutosaveController(AppSession& session, QString folder, QObject* parent)
    : QObject(parent), m_session(session), m_folder(std::move(folder)),
      m_key(QStringLiteral("session-") + QUuid::createUuid().toString(QUuid::WithoutBraces))
{
    QDir().mkpath(m_folder);
    m_lock = std::make_unique<QLockFile>(lockPath(m_folder, m_key));
    m_lock->setStaleLockTime(0); // only a dead process' lock is stale
    m_lock->tryLock(0);
    m_timer = new QTimer(this);
    connect(m_timer, &QTimer::timeout, this, [this] { autosaveNow(); });
    connect(&session, &AppSession::historyChanged, this, &AutosaveController::onHistoryChanged);
    connect(&session, &AppSession::projectReplaced, this, [this] {
        // A new or opened project: the old autosave no longer applies.
        discard();
        m_dirty = m_session.isModified();
    });
}

AutosaveController::~AutosaveController()
{
    discard();
    if (m_lock) {
        m_lock->unlock();
    }
}

void AutosaveController::setIntervalMinutes(int minutes)
{
    m_minutes = std::max(0, minutes);
    if (m_minutes == 0) {
        m_timer->stop();
    } else {
        m_timer->start(m_minutes * 60 * 1000);
    }
}

QString AutosaveController::autosaveFile() const
{
    return QDir(m_folder).filePath(m_key + QString::fromLatin1(kAutosaveSuffix));
}

void AutosaveController::onHistoryChanged()
{
    if (m_session.isModified()) {
        m_dirty = true;
    } else {
        // Saved (or undone back to the saved state): nothing to recover.
        m_dirty = false;
        discard();
    }
}

bool AutosaveController::autosaveNow()
{
    if (!m_dirty || !m_session.isModified()) {
        return true;
    }
    const std::string err = model::saveProjectFile(m_session.project(), toFsPath(autosaveFile()));
    if (!err.empty()) {
        emit m_session.statusMessage(tr("自動保存できませんでした：%1").arg(fromUtf8(err)), 8000);
        return false;
    }
    QJsonObject meta;
    meta[QStringLiteral("projectPath")] = m_session.projectPath();
    meta[QStringLiteral("name")] = m_session.projectName();
    meta[QStringLiteral("savedAt")] = QDateTime::currentDateTime().toString(Qt::ISODate);
    QFile f(metaPath(m_folder, m_key));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate) || f.write(QJsonDocument(meta).toJson()) < 0) {
        emit m_session.statusMessage(tr("自動保存の情報を書けませんでした"), 8000);
        return false;
    }
    m_dirty = false;
    emit m_session.statusMessage(tr("自動保存しました（%1）").arg(QTime::currentTime().toString(QStringLiteral("HH:mm"))), 3000);
    return true;
}

void AutosaveController::discard()
{
    QFile::remove(autosaveFile());
    QFile::remove(metaPath(m_folder, m_key));
}

std::vector<RecoveryEntry> AutosaveController::findRecoverable(const QString& folder)
{
    std::vector<RecoveryEntry> out;
    const QDir dir(folder);
    for (const QFileInfo& info : dir.entryInfoList({QStringLiteral("*.json")}, QDir::Files)) {
        const QString key = info.completeBaseName();
        RecoveryEntry e;
        e.metaFile = info.absoluteFilePath();
        e.autosaveFile = dir.filePath(key + QString::fromLatin1(kAutosaveSuffix));
        e.lockFile = lockPath(folder, key);
        if (!QFileInfo::exists(e.autosaveFile)) {
            continue;
        }
        // Skip sessions that are still running (their lock is held).
        QLockFile lock(e.lockFile);
        lock.setStaleLockTime(0);
        if (QFileInfo::exists(e.lockFile) && !lock.tryLock(0)) {
            if (lock.error() == QLockFile::LockFailedError) {
                continue;
            }
        }
        lock.unlock();
        QFile f(e.metaFile);
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject meta = QJsonDocument::fromJson(f.readAll()).object();
            e.originalPath = meta.value(QStringLiteral("projectPath")).toString();
            e.name = meta.value(QStringLiteral("name")).toString();
            e.savedAt = QDateTime::fromString(meta.value(QStringLiteral("savedAt")).toString(), Qt::ISODate);
        }
        if (e.name.isEmpty()) {
            e.name = tr("無題");
        }
        out.push_back(std::move(e));
    }
    std::sort(out.begin(), out.end(), [](const RecoveryEntry& a, const RecoveryEntry& b) { return a.savedAt > b.savedAt; });
    return out;
}

void AutosaveController::removeEntry(const RecoveryEntry& e)
{
    QFile::remove(e.autosaveFile);
    QFile::remove(e.metaFile);
    QFile::remove(e.lockFile);
}

QString AutosaveController::defaultFolder()
{
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("autosave"));
}

} // namespace destiny::ui
