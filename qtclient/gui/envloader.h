#ifndef ENVLOADER_H
#define ENVLOADER_H

#include "qvdconnectionparameters.h"

class EnvLoader {
   public:
    // Loads parameters from environment variables using QVDConnectionParameters metadata
    static void loadEnv(QVDConnectionParameters* params);
};

#endif  // ENVLOADER_H
