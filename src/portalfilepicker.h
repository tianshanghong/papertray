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
    void pickSaveFile(const QString &title, const QString &suggestedName) override;

private slots:
    void onPortalResponse(uint response, const QVariantMap &results);

private:
    enum class RequestKind { OpenFiles, OpenFolder, SaveFile };

    void sendPortalRequest(RequestKind kind, const QString &method, const QString &title,
                           QVariantMap options);
    void disconnectRequest();

    QString m_requestPath;
    RequestKind m_requestKind = RequestKind::OpenFiles;
    int m_counter = 0;
};
