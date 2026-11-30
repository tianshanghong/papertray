#pragma once

#include <QObject>
#include <QStringList>

// Abstract file picker so production uses xdg-desktop-portal and tests can fake it.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    ~FilePicker() override = default;

    virtual void pickImportFiles(const QString &title) = 0;
    virtual void pickFolder(const QString &title) = 0;
    virtual void pickSaveFile(const QString &title, const QString &suggestedName) = 0;

signals:
    void filesPicked(const QStringList &paths);
    void folderPicked(const QString &path);
    void saveFilePicked(const QString &path);
    void cancelled();
    void failed(const QString &error);
};
