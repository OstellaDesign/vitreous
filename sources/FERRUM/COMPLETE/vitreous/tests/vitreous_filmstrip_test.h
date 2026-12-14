#ifndef VITREOUS_FILMSTRIP_TEST_H
#define VITREOUS_FILMSTRIP_TEST_H

class QString;

// Called by the hidden in-process probe; creates no desktop input.
bool verifyFilmstrip(QString* error, const QString& heicFixture);

#endif
