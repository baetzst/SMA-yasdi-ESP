// SPDX-License-Identifier: LGPL-2.1-or-later
// Versionsvergleich fuer "1.2.3" und "1.2.3-beta4" (ein "v" davor ist erlaubt).
// Ohne Arduino-Abhaengigkeiten, damit auf dem PC testbar.
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

struct Version {
  int major = 0, minor = 0, patch = 0;
  int beta = -1;  // -1 = Release ohne Zusatz
  bool valid = false;
};

static inline Version parseVersion(const char *s) {
  Version v;
  if (*s == 'v' || *s == 'V') s++;
  char *end;
  v.major = strtol(s, &end, 10);
  if (end == s || *end != '.') return v;
  s = end + 1;
  v.minor = strtol(s, &end, 10);
  if (end == s || *end != '.') return v;
  s = end + 1;
  v.patch = strtol(s, &end, 10);
  if (end == s) return v;
  v.valid = true;
  if (*end == '-') {
    // jeder Zusatz (beta3, rc1 ...) zaehlt als Vorabversion, eine Zahl darin gibt die Reihenfolge
    const char *t = end + 1;
    while (*t && (*t < '0' || *t > '9')) t++;
    v.beta = *t ? atoi(t) : 0;
  }
  return v;
}

// > 0: a ist neuer als b, 0: gleich, < 0: a ist aelter
static inline int compareVersion(const Version &a, const Version &b) {
  if (a.major != b.major) return a.major < b.major ? -1 : 1;
  if (a.minor != b.minor) return a.minor < b.minor ? -1 : 1;
  if (a.patch != b.patch) return a.patch < b.patch ? -1 : 1;
  if (a.beta == b.beta) return 0;
  if (a.beta < 0) return 1;  // Release ist neuer als jede Vorabversion derselben Nummer
  if (b.beta < 0) return -1;
  return a.beta < b.beta ? -1 : 1;
}
