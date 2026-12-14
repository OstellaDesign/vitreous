#ifndef VITREOUS_TABS_TEST_H
#define VITREOUS_TABS_TEST_H

#include <QString>

class QApplication;

// In-process workspace integration check. The caller supplies an existing
// baseline PDF and model fixture and must impose an outer process timeout:
// production document teardown deliberately drains render workers to safety.
int verifyVitreousTabs(QApplication& app, QString pdfFixture, QString modelFixture);

#endif
