// Host test (L1) for LoadModel: g++ -std=c++17 -Isrc test/host/test_loadmodel.cpp src/LoadModel.cpp
#include "LoadModel.h"
#include <cstdio>
static int fails = 0;
static void check(const char* what, unsigned got, unsigned exp) {
  bool ok = got == exp; fails += !ok;
  printf("%-45s got %9u uW  exp %9u uW  %s\n", what, got, exp, ok ? "PASS" : "FAIL");
}
int main() {
  LoadModel m;  // profile A, defaults
  check("T3 A spraying load", m.power(OUT_PUMP | OUT_V1, true).load_uW, 16800000);
  check("T3 A valve only load", m.power(OUT_V1, true).load_uW, 4450000);
  check("T3 A all off load", m.power(0, true).load_uW, 500000);
  check("A spraying supply (15600 + 1200/0.85)", m.power(OUT_PUMP | OUT_V1, true).supply_uW, 17011765);
  check("A idle supply (500/0.70)", m.power(0, false).supply_uW, 714286);
  m.profile = PROFILE_B;
  check("B spraying load (+50 + 4.5 mW MOSFET)", m.power(OUT_PUMP | OUT_V2, true).load_uW, 15600000 + 50000 + 4500 + 500000);
  m.profile = PROFILE_C;
  check("C idle load (ESP standby)", m.power(0, false).load_uW, 50000);
  check("C in-cycle all off load", m.power(0, true).load_uW, 500000);
  m.profile = PROFILE_D;
  check("D idle supply (50/0.70)", m.power(0, false).supply_uW, 71429);
  m.profile = PROFILE_A;
  m.set("pump3.I", 950);
  check("pump3.I 950 -> fluid 3 pump", m.power(OUT_PUMP | OUT_V3, true).load_uW, 11400000 + 3600000 + 700000 + 500000);
  check("pump3.I 950 -> fluid 1 unchanged", m.power(OUT_PUMP | OUT_V1, true).load_uW, 16800000);
  check("set eta 1001 rejected", m.set("eta", 1001), 0);
  check("set unknown rejected", m.set("foo", 1), 0);
  printf("%s (%d failed)\n", fails ? "FAIL" : "ALL PASS", fails);
  return fails != 0;
}
