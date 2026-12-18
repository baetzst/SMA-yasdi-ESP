// SPDX-License-Identifier: LGPL-2.1-or-later
// Host-Test: g++ -Iinclude test/test_version.cpp -o /tmp/t && /tmp/t
#include <cassert>
#include <cstdio>
#include "version.h"

static int cmp(const char *a, const char *b) { return compareVersion(parseVersion(a), parseVersion(b)); }

int main() {
  assert(parseVersion("v0.3.0-beta2").valid && parseVersion("0.3.0-beta2").beta == 2);
  assert(!parseVersion("abc").valid && !parseVersion("1.2").valid);
  assert(cmp("0.3.0-beta2", "0.3.0-beta1") > 0);
  assert(cmp("0.3.0-beta1", "0.2.0-beta9") > 0);
  assert(cmp("0.3.0", "0.3.0-beta9") > 0);      // Release schlaegt Beta
  assert(cmp("0.3.0-beta1", "0.3.0") < 0);
  assert(cmp("1.0.0", "0.9.9") > 0);
  assert(cmp("v0.3.0", "0.3.0") == 0);
  assert(cmp("0.10.0", "0.9.0") > 0);           // numerisch, nicht als Text
  puts("OK");
}
