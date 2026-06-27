#include "kcm.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KPluginFactory>
#include <KSharedConfig>

#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include "kwineffects_interface.h"

K_PLUGIN_CLASS(ForegroundThrottleConfig)

ForegroundThrottleConfig::ForegroundThrottleConfig(QObject *parent, const KPluginMetaData &data)
    : KCModule(parent, data)
{
    KLocalizedString::setApplicationDomain("foreground_throttle");

    auto *layout = new QVBoxLayout(widget());

    auto *form = new QFormLayout();
    m_cpuPercent = new QSpinBox(widget());
    m_cpuPercent->setRange(1, 100);
    m_cpuPercent->setSuffix(i18n("%"));
    m_cpuPercent->setSingleStep(5);
    form->addRow(i18n("CPU limit for background game:"), m_cpuPercent);

    m_throttleDelay = new QSpinBox(widget());
    m_throttleDelay->setRange(0, 3600);
    m_throttleDelay->setSuffix(i18n(" s"));
    m_throttleDelay->setSingleStep(1);
    m_throttleDelay->setSpecialValueText(i18n("Instant"));
    form->addRow(i18n("Delay before throttle:"), m_throttleDelay);

    auto *scaleRow = new QWidget(widget());
    auto *scaleLayout = new QHBoxLayout(scaleRow);
    scaleLayout->setContentsMargins(0, 0, 0, 0);
    m_scaleToAllCores = new QCheckBox(i18n("Scale limit to all CPU cores"), scaleRow);
    scaleLayout->addWidget(m_scaleToAllCores);
    auto *infoBtn = new QToolButton(scaleRow);
    infoBtn->setText(i18n("?"));
    infoBtn->setToolTip(
        i18n("When disabled (default): the limit applies to one CPU core.\n"
             "Example: 50% = half of one core.\n\n"
             "When enabled: the limit is multiplied by the number of CPU cores.\n"
             "Example: 50% on a 16-core system = 8 cores total.\n"
             "Useful for modern games that spread across all cores."));
    scaleLayout->addWidget(infoBtn);
    scaleLayout->addStretch();
    form->addRow(QString(), scaleRow);

    layout->addLayout(form);
    layout->addStretch();

    auto config = KSharedConfig::openConfig(QStringLiteral("foregroundthrottlerc"));
    auto group = config->group(QStringLiteral("General"));
    m_cpuPercent->setValue(group.readEntry("CpuPercent", 70));
    m_throttleDelay->setValue(group.readEntry("ThrottleDelay", 60));
    m_scaleToAllCores->setChecked(group.readEntry("ScaleToAllCores", false));

    connect(m_cpuPercent, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this]() { setNeedsSave(true); });
    connect(m_throttleDelay, QOverload<int>::of(&QSpinBox::valueChanged),
            this, [this]() { setNeedsSave(true); });
    connect(m_scaleToAllCores, &QCheckBox::toggled,
            this, [this]() { setNeedsSave(true); });
}

void ForegroundThrottleConfig::save()
{
    auto config = KSharedConfig::openConfig(QStringLiteral("foregroundthrottlerc"));
    auto group = config->group(QStringLiteral("General"));
    group.writeEntry("CpuPercent", m_cpuPercent->value());
    group.writeEntry("ThrottleDelay", m_throttleDelay->value());
    group.writeEntry("ScaleToAllCores", m_scaleToAllCores->isChecked());
    config->sync();

    KCModule::save();

    OrgKdeKwinEffectsInterface interface(QStringLiteral("org.kde.KWin"),
                                         QStringLiteral("/Effects"),
                                         QDBusConnection::sessionBus());
    interface.reconfigureEffect(QStringLiteral("foreground_throttle"));
}

void ForegroundThrottleConfig::defaults()
{
    m_cpuPercent->setValue(70);
    m_throttleDelay->setValue(60);
    m_scaleToAllCores->setChecked(false);
    setNeedsSave(true);
    KCModule::defaults();
}

#include "kcm.moc"
#include "moc_kcm.cpp"
