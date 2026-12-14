#pragma once

#include <QString>

// Test-only production-executable probe. Uses explicit directories inside one
// temporary root; never invokes the canonical Logger::init(identity) overload.
bool verifyPortableLogging(QString* error);
