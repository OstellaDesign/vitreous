#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <cstdio>

int main(int argc, char** argv)
{
    QCoreApplication app(argc, argv);
    Q_INIT_RESOURCE(oracle_assets);
    Q_INIT_RESOURCE(simulacra_assets);
    if (argc != 2) return 2;
    QFile fixture(QString::fromLocal8Bit(argv[1]));
    if (!fixture.open(QIODevice::ReadOnly)) return 3;
    QJsonParseError error;
    const QJsonDocument document = QJsonDocument::fromJson(fixture.readAll(), &error);
    if (error.error != QJsonParseError::NoError || !document.isArray() || document.array().isEmpty()) return 4;
    QSet<QString> aliases;
    for (const QJsonValue& value : document.array()) {
        const QJsonObject row = value.toObject();
        const QString alias = row.value(QStringLiteral("alias")).toString();
        if (aliases.contains(alias) || !alias.startsWith(QStringLiteral(":/"))) return 5;
        aliases.insert(alias);
        QFile resource(alias);
        if (!resource.open(QIODevice::ReadOnly)) return 6;
        const QByteArray digest = QCryptographicHash::hash(resource.readAll(), QCryptographicHash::Sha256).toHex();
        if (digest != row.value(QStringLiteral("sha256")).toString().toLatin1()) {
            std::fputs("FAIL: external web resource alias/bytes differ from the original\n", stderr);
            return 7;
        }
    }
    std::printf("PASS: %lld original web resource aliases and hashes preserved\n", static_cast<long long>(aliases.size()));
    return 0;
}
