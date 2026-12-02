#pragma once

#include <QList>
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>

struct ScannerDevice {
    QString id;
    QString name;
    QString type;
    QString displayLabel;
};

struct ScannerOptions {
    bool hasFlatbed = true;
    QString flatbedOption = QStringLiteral("Flatbed");
    bool hasAdf = false;
    QString adfOption = QStringLiteral("ADF");
    bool hasHardwareDuplex = false;
    QString adfDuplexOption;
    bool supportsColor = true;
    QString colorOption = QStringLiteral("Color");
    bool supportsGray = true;
    QString grayOption = QStringLiteral("Gray");
    QList<int> resolutions = {150, 300, 600};
    int defaultResolution = 300;
    bool supportsGeometry = false;
    double maxWidthMm = 215.9;
    double maxHeightMm = 297.0;
};

// Drives SANE's scanimage CLI asynchronously for device discovery and scanning.
class Scanner : public QObject {
    Q_OBJECT

public:
    explicit Scanner(QObject *parent = nullptr);
    ~Scanner() override;

    bool isBusy() const;

    void discoverDevices(bool includeCameras = false);
    void probeDeviceOptions(const QString &deviceId);
    void scanPages(const QString &deviceId, const QString &sourceOption, bool isAdf,
                   const QString &modeOption, int dpi, const QString &pageSize,
                   const ScannerOptions &opts, const QString &outputDir);
    void cancel();

    static QList<ScannerDevice> parseDeviceList(const QString &output, bool includeCameras = false);
    static ScannerOptions parseDeviceOptions(const QString &output);
    static bool geometryForPageSize(const QString &pageSize, const ScannerOptions &opts,
                                    double *widthMmOut, double *heightMmOut);
    static bool isEmptyFeederExit(int exitCode, const QString &stderrText);

signals:
    void devicesDiscovered(const QList<ScannerDevice> &devices);
    void discoveryFailed(const QString &error);
    void optionsProbed(const QString &deviceId, const ScannerOptions &options);
    void probeFailed(const QString &deviceId, const QString &error);
    void scanProgress(const QString &message);
    void pageScanned(const QString &filePath);
    void scanCompleted(const QStringList &imagePaths);
    void scanFailed(const QString &error);
    void scanCancelled();

private:
    QProcess *m_discoverProc = nullptr;
    QProcess *m_probeProc = nullptr;
    QProcess *m_scanProc = nullptr;
    bool m_cancelRequested = false;
    QString m_scanOutputDir;
    QString m_scanBatchPrefix;
    QString m_scanSingleFile;
    QString m_stdoutBuffer;
    bool m_scanUseAdf = false;
    int m_scannedCount = 0;
};
