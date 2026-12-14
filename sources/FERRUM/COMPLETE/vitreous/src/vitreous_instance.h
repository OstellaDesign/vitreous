#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <memory>

// Call once, after setting the application's identity and before opening files.
// Keep this object alive for the entire primary workspace lifetime. Connect
// openRequested before calling startOrForward; the caller opens the initial
// paths itself only when Result::Primary is returned. An empty forwarded list
// requests activation of the existing workspace without opening another tab.
class VitreousInstance final : public QObject {
    Q_OBJECT
public:
    enum class Result { Primary, Forwarded, Failed };
    Q_ENUM(Result)

    explicit VitreousInstance(QString endpointSuffix = {}, QObject* parent = nullptr);
    ~VitreousInstance() override;

    Result startOrForward(QStringList paths);
    // Call on the owning thread before workspace teardown/aboutToQuit.
    // Stop ACKing requests immediately; retain ownership until destruction.
    void stop();
    QString errorString() const;

signals:
    void openRequested(QStringList paths);

private:
    class Private;
    std::unique_ptr<Private> d;
};
