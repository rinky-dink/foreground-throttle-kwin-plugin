#include "main.h"

#include <KConfigGroup>
#include <KSharedConfig>
#include <effect/effecthandler.h>
#include <QDir>
#include <QFile>
#include <QDebug>

#include <unistd.h>
#include <fcntl.h>
#include <cstdarg>
#include <ctime>
#include <cstring>
#include <cerrno>
#include <syslog.h>

// ---------------------------------------------------------------------------
// Logging helper
// ---------------------------------------------------------------------------

static void logMessage(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsyslog(LOG_DEBUG, fmt, ap);
    va_end(ap);
}

// .so load/unload markers – tells us whether KWin actually dlopen()s us.
__attribute__((constructor)) static void pluginLoaded()
{
    // Use write() syscall directly – avoids any libc/AppArmor issues.
    const char *m = "foreground_throttle: .so loaded\n";
    write(2, m, strlen(m));
}

__attribute__((destructor)) static void pluginUnloaded()
{
    const char *m = "foreground_throttle: .so unloaded\n";
    write(2, m, strlen(m));
}

// ---------------------------------------------------------------------------
// File-local helpers (no KWin dependency)
// ---------------------------------------------------------------------------

static QMap<int, int> buildParentMap()
{
    QMap<int, int> map;
    QDir procDir(QStringLiteral("/proc"));
    const auto entries = procDir.entryList(QDir::Dirs | QDir::NoDotAndDotDot);

    logMessage("  buildParentMap: entryList returned %d items", entries.size());
    if (entries.isEmpty()) {
        logMessage("  buildParentMap: /proc is empty or inaccessible!");
        return map;
    }

    // Log first 5 entries for debugging
    for (int i = 0; i < qMin(5, entries.size()); ++i)
        logMessage("  buildParentMap: entry[%d]=\"%s\"", i, qPrintable(entries.at(i)));

    for (const auto &entry : entries) {
        bool ok = false;
        const int pid = entry.toInt(&ok);
        if (!ok)
            continue;

        QString statusPath = QStringLiteral("/proc/%1/status").arg(pid);
        QFile f(statusPath);
        if (!f.open(QIODevice::ReadOnly)) {
            logMessage("  buildParentMap: open(%s) FAILED errno=%d", qPrintable(statusPath), errno);
            continue;
        }

        // Log first line for debugging
        const QByteArray firstLine = f.readLine();
        logMessage("  buildParentMap: pid=%d firstLine=\"%s\"", pid, firstLine.trimmed().constData());

        if (firstLine.startsWith("PPid:")) {
            bool ppidOk = false;
            const int ppid = firstLine.mid(5).trimmed().toInt(&ppidOk);
            if (ppidOk) map[pid] = ppid;
        } else {
            // Continue scanning for PPid:
            while (!f.atEnd()) {
                const QByteArray line = f.readLine();
                if (line.startsWith("PPid:")) {
                    bool ppidOk = false;
                    const int ppid = line.mid(5).trimmed().toInt(&ppidOk);
                    if (ppidOk) map[pid] = ppid;
                    break;
                }
            }
        }
    }
    logMessage("  buildParentMap: %d entries in map", map.size());
    return map;
}

static QString readComm(int pid)
{
    QFile f(QStringLiteral("/proc/%1/comm").arg(pid));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}

static QByteArray readCmdline(int pid)
{
    QFile f(QStringLiteral("/proc/%1/cmdline").arg(pid));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

static QByteArray readEnviron(int pid)
{
    QFile f(QStringLiteral("/proc/%1/environ").arg(pid));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return f.readAll();
}

// Check whether |pid| looks like a game process or is a game launcher.
// Returns true if at least one indicator is found.
//
// Indicators (in priority order):
//   1. GAMEMODERUNEXEC=1  in environ (set by gamemoderun before exec)
//   2. "gamemoderun"      in cmdline (the wrapper itself)
//   3. "libMangoHud"      in /proc/pid/maps (MangoHud overlay)
//   4. "libgamemodeauto"  in /proc/pid/maps (GameMode auto)
//   5. "SteamLaunch"      in cmdline (reaper / Steam Linux Runtime)
static bool isGameProcess(int pid)
{
    // --- environ-based checks ---
    const QByteArray env = readEnviron(pid);
    if (env.contains("GAMEMODERUNEXEC=1")) {
        logMessage("  isGameProcess(%d): GAMEMODERUNEXEC=1 in environ", pid);
        return true;
    }

    // --- cmdline-based checks ---
    const QByteArray cmd = readCmdline(pid);
    if (cmd.contains("gamemoderun")) {
        logMessage("  isGameProcess(%d): 'gamemoderun' in cmdline", pid);
        return true;
    }
    if (cmd.contains("SteamLaunch")) {
        logMessage("  isGameProcess(%d): 'SteamLaunch' in cmdline", pid);
        return true;
    }

    // --- maps-based checks (game libraries) ---
    QFile mapsFile(QStringLiteral("/proc/%1/maps").arg(pid));
    if (mapsFile.open(QIODevice::ReadOnly)) {
        const QByteArray maps = mapsFile.readAll();
        if (maps.contains("libMangoHud")) {
            logMessage("  isGameProcess(%d): libMangoHud in maps", pid);
            return true;
        }
        if (maps.contains("libgamemodeauto")) {
            logMessage("  isGameProcess(%d): libgamemodeauto in maps", pid);
            return true;
        }
    }

    return false;
}

// Walk the parent chain of |pid|, find the furthest (top‑most) process
// that matches isGameProcess().  Returns its PID, or -1 if none found.
static int findGameRoot(int pid, const QMap<int, int> &parentMap)
{
    int current = pid;
    int rootPid = -1;
    int depth = 0;

    logMessage("  findGameRoot: start pid=%d parentMap.size=%d contains=%d",
               pid, parentMap.size(), parentMap.contains(pid));

    if (current > 0 && isGameProcess(current)) {
        rootPid = current;
        logMessage("  findGameRoot: pid %d is itself a game process", current);
    }

    logMessage("  findGameRoot: entering while: current=%d > 1=%d contains=%d depth=%d",
               current, current > 1, parentMap.contains(current), depth);

    while (current > 1 && parentMap.contains(current) && depth < 1024) {
        current = parentMap.value(current, -1);
        ++depth;
        if (current <= 1) {
            logMessage("  findGameRoot: parent chain terminated at depth=%d pid=%d", depth, current);
            break;
        }
        QString comm = readComm(current);
        logMessage("  findGameRoot: depth=%d pid=%d comm=%s", depth, current, qPrintable(comm));
        if (isGameProcess(current)) {
            rootPid = current;
            logMessage("  findGameRoot: ancestor pid=%d is a game indicator", current);
        }
    }

    logMessage("  findGameRoot: returns rootPid=%d (depth=%d)", rootPid, depth);
    return rootPid;
}

// Return every PID in |parentMap| whose ancestor chain includes
// |gameRootPid| (excluding |gameRootPid| itself).
static QList<int> findPidsForRoot(int gameRootPid, const QMap<int, int> &parentMap)
{
    QList<int> result;
    result.append(gameRootPid); // include the root process itself
    for (auto it = parentMap.constBegin(); it != parentMap.constEnd(); ++it) {
        const int pid = it.key();
        if (pid == gameRootPid)
            continue;

        int current = pid;
        while (current > 1 && parentMap.contains(current)) {
            if (current == gameRootPid) {
                result.append(pid);
                break;
            }
            current = parentMap.value(current, -1);
        }
    }
    return result;
}

// ---------------------------------------------------------------------------
// Effect implementation
// ---------------------------------------------------------------------------

ForegroundThrottleEffect::ForegroundThrottleEffect()
{
    openlog("foreground_throttle", LOG_PID | LOG_NDELAY, LOG_USER);
    logMessage("=== Effect loaded (constructor) ===");

    m_delayTimer = new QTimer(this);
    m_delayTimer->setSingleShot(true);
    connect(m_delayTimer, &QTimer::timeout, this, &ForegroundThrottleEffect::applyThrottle);

    reconfigure(ReconfigureAll);

    connect(KWin::effects, &KWin::EffectsHandler::windowActivated,
            this, &ForegroundThrottleEffect::handleWindowActivated);

    if (auto *win = KWin::effects->activeWindow())
        handleWindowActivated(win);
}

ForegroundThrottleEffect::~ForegroundThrottleEffect()
{
    logMessage("=== Effect destroying, cleaning up %d cgroups ===", m_createdGroups.size());
    for (const auto &name : m_createdGroups) {
        if (name == QLatin1String("bg-free"))
            continue;
        const QString path = cgroupPath(name);

        // Move any remaining processes to bg-free
        QFile procs(path + QStringLiteral("cgroup.procs"));
        if (procs.open(QIODevice::ReadOnly)) {
            const QByteArray data = procs.readAll();
            procs.close();
            QFile freeProcs(cgroupPath(QStringLiteral("bg-free")) + QStringLiteral("cgroup.procs"));
            if (freeProcs.open(QIODevice::WriteOnly)) {
                for (const auto &line : data.split('\n')) {
                    if (!line.trimmed().isEmpty())
                        freeProcs.write(line.trimmed() + "\n");
                }
            }
        }

        QDir dir(path);
        if (dir.exists() && dir.rmdir(path))
            logMessage("  cleaned up %s", qPrintable(name));
        else
            logMessage("  failed to remove %s (errno=%d)", qPrintable(name), errno);
    }
}

bool ForegroundThrottleEffect::supported()
{
    const char *m = "foreground_throttle: supported() called\n";
    write(2, m, strlen(m));
    return true;
}

void ForegroundThrottleEffect::reconfigure(ReconfigureFlags)
{
    auto config = KSharedConfig::openConfig(QStringLiteral("foregroundthrottlerc"));
    auto group = config->group(QStringLiteral("General"));

    m_cpuPercent = qBound(1, group.readEntry("CpuPercent", 70), 100);
    m_throttleDelay = qBound(0, group.readEntry("ThrottleDelay", 60), 3600);
    m_enabled = group.readEntry("Enabled", true);

    m_scaleToAllCores = group.readEntry("ScaleToAllCores", false);

    logMessage("reconfigure: cpuPercent=%d throttleDelay=%d enabled=%d scaleAll=%d",
               m_cpuPercent, m_throttleDelay, m_enabled, m_scaleToAllCores);

    // Apply new percentage to all existing bg-* cgroups
    QDir dir(cgroupPath(QString()));
    const auto entries = dir.entryList({QStringLiteral("bg-*")}, QDir::Dirs);
    for (const auto &entry : entries) {
        if (entry != QLatin1String("bg-free")) {
            writeCpuLimit(entry);
            logMessage("  reconfigure: applied cpu.max=%d to %s", m_cpuPercent, qPrintable(entry));
        }
    }

    // Cancel any pending delay and re-apply limit immediately
    if (m_delayTimer->isActive()) {
        m_delayTimer->stop();
        if (m_pendingGroup > 0) {
            writeCpuLimit(QStringLiteral("bg-%1").arg(m_pendingGroup));
            logMessage("  reconfigure: cancelled delay, immediate limit to bg-%d", m_pendingGroup);
        }
        m_pendingGroup = -1;
    }
}

void ForegroundThrottleEffect::handleWindowActivated(KWin::EffectWindow *window)
{
    logMessage("handleWindowActivated: title=\"%s\" pid=%d",
               window ? qPrintable(window->caption()) : "(null)",
               window ? window->pid() : -1);

    if (!m_enabled) {
        logMessage("  disabled, skipping");
        return;
    }

    const auto parentMap = buildParentMap();

    const int newPid = window ? window->pid() : -1;
    int newGameGroup = -1;
    if (newPid > 0)
        newGameGroup = findGameRoot(newPid, parentMap);

    logMessage("  newPid=%d newGameGroup=%d activeGameGroup=%d",
               newPid, newGameGroup, m_activeGameGroup);

    if (newGameGroup > 0) {
        // Cancel any pending throttle for this game (user came back)
        if (m_pendingGroup == newGameGroup) {
            m_delayTimer->stop();
            m_pendingGroup = -1;
            logMessage("  cancelled pending throttle for bg-%d (re-activated)", newGameGroup);
        }

        // Activated window belongs to a game.
        if (newGameGroup != m_activeGameGroup) {
            // Limit the previously active game.
            if (m_activeGameGroup > 0) {
                if (parentMap.contains(m_activeGameGroup)) {
                    const auto oldPids = findPidsForRoot(m_activeGameGroup, parentMap);
                    const QString oldGroup = QStringLiteral("bg-%1").arg(m_activeGameGroup);
                    ensureCgroupExists(oldGroup);
                    movePids(oldPids, cgroupPath(oldGroup));
                    logMessage("  moved %d pids to %s (limited)", oldPids.size(), qPrintable(oldGroup));
                } else {
                    // Game root process vanished – clean up its cgroup.
                    deleteCgroup(QStringLiteral("bg-%1").arg(m_activeGameGroup));
                    logMessage("  cleaned up vanished cgroup bg-%d", m_activeGameGroup);
                }
            }

            // Move the newly active game to the unlimited cgroup.
            const auto newPids = findPidsForRoot(newGameGroup, parentMap);
            ensureCgroupExists(QStringLiteral("bg-free"));
            movePids(newPids, cgroupPath(QStringLiteral("bg-free")));
            logMessage("  moved %d pids to bg-free (unlimited)", newPids.size());

            // Make sure the per‑game (limited) cgroup exists
            ensureCgroupExists(QStringLiteral("bg-%1").arg(newGameGroup));
            writeCpuLimit(QStringLiteral("bg-%1").arg(newGameGroup));
            logMessage("  created/updated bg-%d with cpu.max=%d",
                       newGameGroup, m_cpuPercent);

            m_activeGameGroup = newGameGroup;
            m_activePid = newPid;
        } else {
            logMessage("  same game group, no action");
        }
    } else {
        // Activated window is *not* a game.
        if (m_activeGameGroup > 0) {
            if (parentMap.contains(m_activeGameGroup)) {
                const auto pids = findPidsForRoot(m_activeGameGroup, parentMap);
                const QString group = QStringLiteral("bg-%1").arg(m_activeGameGroup);
                ensureCgroupExists(group);

                if (m_throttleDelay > 0) {
                    // Set unlimited temporarily, apply limit after delay
                    writeCpuLimitRaw(group, -1); // -1 = "max" (unlimited)
                    movePids(pids, cgroupPath(group));
                    m_pendingGroup = m_activeGameGroup;
                    m_delayTimer->start(m_throttleDelay * 1000);
                    logMessage("  moved %d pids to %s (delay=%ds before throttle)",
                               pids.size(), qPrintable(group), m_throttleDelay);
                } else {
                    // Immediate limit (existing behavior)
                    movePids(pids, cgroupPath(group));
                    logMessage("  moved %d pids to %s (game went background)", pids.size(), qPrintable(group));
                }
            } else {
                deleteCgroup(QStringLiteral("bg-%1").arg(m_activeGameGroup));
                logMessage("  cleaned up vanished cgroup bg-%d", m_activeGameGroup);
            }
            m_activeGameGroup = -1;
            m_activePid = -1;
        } else {
            logMessage("  non-game window, no active game to limit");
        }
    }
}

// ---------------------------------------------------------------------------
// Cgroup helpers
// ---------------------------------------------------------------------------

QString ForegroundThrottleEffect::cgroupPath(const QString &groupName) const
{
    if (m_cgroupBase.isEmpty()) {
        const uid_t uid = getuid();
        m_cgroupBase = QStringLiteral("/sys/fs/cgroup/user.slice/user-%1.slice/user@%1.service/app.slice/").arg(uid);
    }
    return m_cgroupBase + groupName + QLatin1Char('/');
}

void ForegroundThrottleEffect::ensureCgroupExists(const QString &name)
{
    QDir().mkpath(cgroupPath(name));
    if (name != QLatin1String("bg-free"))
        m_createdGroups.insert(name);
}

void ForegroundThrottleEffect::deleteCgroup(const QString &name)
{
    const QString path = cgroupPath(name);
    QDir dir(path);
    if (dir.exists()) {
        dir.rmdir(path); // cgroup v2 – rmdir = delete
        m_createdGroups.remove(name);
    }
}

void ForegroundThrottleEffect::writeCpuLimit(const QString &name)
{
    if (name == QLatin1String("bg-free"))
        return; // bg-free is always unlimited; we only write "max" once via ensureCgroupExists

    const int period = 100000;
    int quota = m_cpuPercent * period / 100;
    if (m_scaleToAllCores)
        quota *= sysconf(_SC_NPROCESSORS_CONF);

    QFile f(cgroupPath(name) + QStringLiteral("cpu.max"));
    if (f.open(QIODevice::WriteOnly))
        f.write(QByteArray::number(quota) + " " + QByteArray::number(period) + "\n");
}

void ForegroundThrottleEffect::writeCpuLimitRaw(const QString &name, int quota)
{
    if (name == QLatin1String("bg-free"))
        return;

    const int period = 100000;
    QFile f(cgroupPath(name) + QStringLiteral("cpu.max"));
    if (f.open(QIODevice::WriteOnly)) {
        if (quota < 0)
            f.write("max " + QByteArray::number(period) + "\n");
        else
            f.write(QByteArray::number(quota) + " " + QByteArray::number(period) + "\n");
    }
}

void ForegroundThrottleEffect::applyThrottle()
{
    if (m_pendingGroup > 0) {
        writeCpuLimit(QStringLiteral("bg-%1").arg(m_pendingGroup));
        logMessage("  throttle delay elapsed, applied cpu.max=%d to bg-%d",
                   m_cpuPercent, m_pendingGroup);
        m_pendingGroup = -1;
    }
}

void ForegroundThrottleEffect::movePids(const QList<int> &pids, const QString &cgroupDir)
{
    if (pids.isEmpty())
        return;

    QFile f(cgroupDir + QStringLiteral("cgroup.procs"));
    if (!f.open(QIODevice::WriteOnly))
        return;

    for (int pid : pids) {
        f.write(QByteArray::number(pid) + QByteArrayLiteral("\n"));
        f.flush(); // each write() is an atomic move operation
    }
}

KWIN_EFFECT_FACTORY_SUPPORTED(ForegroundThrottleEffect,
                              "foreground_throttle.json",
                              return ForegroundThrottleEffect::supported();)

#include "main.moc"
