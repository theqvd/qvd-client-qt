#pragma once
#include <QString>

#include "qvdconnectionparameters.h"

// Returns true if handled as a qvdclient:// URI
int handleQvdClientUriIfPresent(int argc, char *argv[], QVDConnectionParameters *params);
