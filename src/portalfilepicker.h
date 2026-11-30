#pragma once

#include "filepicker.h"

#include <QDBusObjectPath>
#include <QVariantMap>

// Opens native system file and folder dialogs via org.freedesktop.portal.FileChooser.
// Pattern follows Omacut (MIT, David Heinemeier Hansson).
class PortalFilePicker : public FilePicker {
    Q_OBJECT

public:
    explicit PortalFilePicker(QObject *parent = nullptr);

    void pickImportFiles(const QString &title) override;
    void pickFolder(const QString &title) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    void openRequest(const QString &title, bool directory, bool multiple);
    void disconnectRequest();

    QString m_requestPath;
    bool m_expectingDirectory = false;
    int m_counter = 0;
};
