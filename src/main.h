#ifndef FOREGROUND_THROTTLE_H
#define FOREGROUND_THROTTLE_H

#include <effect/effect.h>

#include <QTimer>
#include <QSet>

class ForegroundThrottleEffect : public KWin::Effect
{
    Q_OBJECT

public:
    ForegroundThrottleEffect();
    ~ForegroundThrottleEffect() override;

    void reconfigure(ReconfigureFlags flags) override;
    static bool supported();

private:
    void handleWindowActivated(KWin::EffectWindow *window);
    void applyThrottle();

    // Cgroup helpers
    QString cgroupPath(const QString &groupName) const;
    void ensureCgroupExists(const QString &name);
    void deleteCgroup(const QString &name);
    void writeCpuLimit(const QString &name);
    void writeCpuLimitRaw(const QString &name, int quota);
    void movePids(const QList<int> &pids, const QString &cgroupDir);

    int m_activeGameGroup = -1;
    int m_activePid = -1;
    int m_cpuPercent = 70;
    int m_throttleDelay = 60;
    bool m_enabled = true;
    bool m_scaleToAllCores = false;
    mutable QString m_cgroupBase;

    QTimer *m_delayTimer;
    int m_pendingGroup = -1;
    QSet<QString> m_createdGroups;
};

#endif
