#include "LoadModel.h"
#include <string.h>

// ---- Configuration table (the only place for model numbers) ----
// Source: Milestone 2 PDF, Task 1, table 4.1. See docs/TASK1_ASSUMPTIONS.md.
const LoadParams LOAD_DEFAULTS = {
  {1000, 1000, 1000},  // pumpI_mA per fluid   (1.00 A @ 12 V = 12 W)
  300,                 // valveI_mA            (0.30 A @ 12 V = 3.6 W)
  350,                 // relayP_mW per channel (5 V, 70 mA)
  50,                  // rdsOn_mOhm           (0.05 Ohm placeholder)
  500,                 // espAct_mW            (Wi-Fi off)
  50,                  // espStby_mW           (target)
  850,                 // eta5V_pm             (0.85)
  700,                 // eta5VStby_pm         (0.70 placeholder)
  12000,               // vs_mV                (12.0 V)
};

const char* profileName(Profile p) {
  static const char* names[] = {"A (relays, ESP active)", "B (MOSFETs, ESP active)",
                                "C (relays, ESP standby)", "D (MOSFETs, ESP standby)"};
  return p <= PROFILE_D ? names[p] : "?";
}

// P = U * I: mV * mA = uW
static uint32_t viToUw(uint32_t mV, uint32_t mA) { return (uint32_t)((uint64_t)mV * mA); }

// P = I^2 * R: mA^2 * mOhm = 1e-9 W = nW -> /1000 = uW
static uint32_t i2rToUw(uint32_t mA, uint32_t mOhm) { return (uint32_t)((uint64_t)mA * mA * mOhm / 1000); }

PowerBreakdown LoadModel::power(uint8_t mask, bool inCycle) const {
  const bool mosfet  = (profile == PROFILE_B || profile == PROFILE_D);
  const bool lowStby = (profile == PROFILE_C || profile == PROFILE_D);

  uint32_t s12 = 0, s5 = 0;
  uint8_t channelsOn = 0;

  // Valves (and the active fluid for the pump current)
  int fluid = -1;
  for (int i = 0; i < 3; i++) {
    if (mask & (1 << i)) {
      if (fluid < 0) fluid = i;
      channelsOn++;
      s12 += viToUw(p.vs_mV, p.valveI_mA);
      if (mosfet) s12 += i2rToUw(p.valveI_mA, p.rdsOn_mOhm);
    }
  }
  // Pump: current of the fluid whose valve is open (interlock guarantees one)
  if (mask & OUT_PUMP) {
    uint32_t iPump = p.pumpI_mA[fluid < 0 ? 0 : fluid];
    channelsOn++;
    s12 += viToUw(p.vs_mV, iPump);
    if (mosfet) s12 += i2rToUw(iPump, p.rdsOn_mOhm);
  }

  // 5 V side: relay coils per active channel, ESP32 at board input
  if (!mosfet) s5 += channelsOn * p.relayP_mW * 1000;
  s5 += ((lowStby && !inCycle) ? p.espStby_mW : p.espAct_mW) * 1000;

  uint32_t eta = inCycle ? p.eta5V_pm : p.eta5VStby_pm;
  PowerBreakdown r;
  r.side12_uW = s12;
  r.side5_uW  = s5;
  r.load_uW   = s12 + s5;
  r.supply_uW = s12 + (uint32_t)(((uint64_t)s5 * 1000 + eta / 2) / eta);  // rounded
  return r;
}

bool LoadModel::set(const char* n, long v) {
  if (v <= 0) return false;
  uint32_t u = (uint32_t)v;
  if (!strcmp(n, "pump.I"))      { p.pumpI_mA[0] = p.pumpI_mA[1] = p.pumpI_mA[2] = u; }
  else if (!strcmp(n, "pump1.I")) p.pumpI_mA[0] = u;
  else if (!strcmp(n, "pump2.I")) p.pumpI_mA[1] = u;
  else if (!strcmp(n, "pump3.I")) p.pumpI_mA[2] = u;
  else if (!strcmp(n, "valve.I")) p.valveI_mA = u;
  else if (!strcmp(n, "relay.P")) p.relayP_mW = u;
  else if (!strcmp(n, "rds"))     p.rdsOn_mOhm = u;
  else if (!strcmp(n, "esp.act")) p.espAct_mW = u;
  else if (!strcmp(n, "esp.stby")) p.espStby_mW = u;
  else if (!strcmp(n, "eta") || !strcmp(n, "eta.stby")) {
    if (u > 1000) return false;  // per mille, max 1.000
    (n[3] ? p.eta5VStby_pm : p.eta5V_pm) = u;
  }
  else if (!strcmp(n, "vs"))      p.vs_mV = u;
  else return false;
  return true;
}
