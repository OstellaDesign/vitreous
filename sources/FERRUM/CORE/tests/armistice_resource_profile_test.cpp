#include <QCoreApplication>
#include <QCryptographicHash>
#include <QFile>
#include <QResource>
#include <cstdio>
#include <initializer_list>

int main(int argc, char** argv)
{
    QCoreApplication application(argc, argv);
    Q_INIT_RESOURCE(armistice_core);
    const bool hasCorpus = QFile::exists(QStringLiteral(":/armistice/Translexicon.tablet"));
    if (hasCorpus != bool(ARMISTICE_EXPECT_EMBEDDED_CORPUS)) {
        std::fputs("FAIL: compiled CORE corpus resource does not match the selected profile\n", stderr);
        return 1;
    }
    QFile sample(QStringLiteral(":/armistice/translexicon_sample.txt"));
    if (sample.exists() != bool(ARMISTICE_EXPECT_PUBLIC_SAMPLE)) {
        std::fputs("FAIL: compiled public sample does not match the selected profile\n", stderr);
        return 1;
    }
    if (ARMISTICE_EXPECT_PUBLIC_SAMPLE) {
        if (!sample.open(QIODevice::ReadOnly) ||
            QCryptographicHash::hash(sample.readAll(), QCryptographicHash::Sha256).toHex()
                != QByteArray(ARMISTICE_EXPECT_SAMPLE_SHA256).toLower()) {
            std::fputs("FAIL: compiled public sample differs from its reviewed bytes\n", stderr);
            return 1;
        }
    }
    for (const char* alias : {":/armistice/fonts/Inter_400Regular.ttf",
                              ":/armistice/fonts/Inter_500Medium.ttf",
                              ":/armistice/fonts/Inter_600SemiBold.ttf",
                              ":/armistice/fonts/Inter_700Bold.ttf",
                              ":/armistice/fonts/Inter_800ExtraBold.ttf",
                              ":/armistice/fonts/Inter_900Black.ttf",
                              ":/armistice/cursors/cosmo_busy.ani"}) {
        QFile resource(QString::fromLatin1(alias));
        if (!resource.open(QIODevice::ReadOnly) || resource.size() <= 0) {
            std::fprintf(stderr, "FAIL: original UI resource missing or empty: %s\n", alias);
            return 1;
        }
    }
    std::puts("PASS: compiled corpus profile and original UI resources");
    return 0;
}
