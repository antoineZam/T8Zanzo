#pragma once

// The version in one place: the log and the .asi's version resource (Zanzo.rc) both take it from here.
#define ZZ_NAME "Zanzo"
#define ZZ_VERSION_MAJOR 0
#define ZZ_VERSION_MINOR 1
#define ZZ_VERSION_PATCH 0
#define ZZ_STAGE \
    "J4 (in progress): a delayed echo of a fighter that evades an attack by stepping aside (evade = 0: on every step)"

#define ZZ_STRINGIFY_(x) #x
#define ZZ_STRINGIFY(x) ZZ_STRINGIFY_(x)
#define ZZ_VERSION ZZ_STRINGIFY(ZZ_VERSION_MAJOR) "." ZZ_STRINGIFY(ZZ_VERSION_MINOR) "." ZZ_STRINGIFY(ZZ_VERSION_PATCH)
