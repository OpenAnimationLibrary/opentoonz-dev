// Standalone: c++ -std=c++11 inkdraworder_test.cpp -o ink_test && ./ink_test
#include "../toonzlib/inkdraworder.h"
#include <cstdio>

struct EarlierStyles {
  bool contains(int ink) const { return ink == 7; }
};

int main() {
  const EarlierStyles above;
  for (int tone = 0; tone < 255; ++tone) {
    if (canDrawInk(tone, tone, 7, true, true, above) ||
        !canDrawInk(tone, tone, 9, true, true, above) ||
        !canDrawInk(tone, tone, 7, false, false, above) ||
        canDrawInk(tone, tone, 7, true, false, above) != (tone != 0) ||
        !canDrawInk(tone, tone + 1, 7, true, true, above)) {
      std::fprintf(stderr, "Draw order mismatch at tone %d\n", tone);
      return 1;
    }
  }
  return 0;
}
