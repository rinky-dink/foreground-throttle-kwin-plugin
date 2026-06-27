#ifndef FOREGROUND_THROTTLE_KCM_H
#define FOREGROUND_THROTTLE_KCM_H

#include <KCModule>

class QSpinBox;
class QCheckBox;

class ForegroundThrottleConfig : public KCModule
{
    Q_OBJECT

public:
    explicit ForegroundThrottleConfig(QObject *parent, const KPluginMetaData &data);

public Q_SLOTS:
    void save() override;
    void defaults() override;

private:
    QSpinBox *m_cpuPercent;
    QSpinBox *m_throttleDelay;
    QCheckBox *m_scaleToAllCores;
};

#endif
