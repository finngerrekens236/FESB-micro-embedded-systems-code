#pragma once
// Component model and energy boundary (Milestone 2, Task 1).
// Single place for all load/driver parameters. Pure C++ (no Arduino.h),
// so it can be compiled and tested on the host.
#include <stdint.h>

// Output mask bits (same order as the outputs: V1, V2, V3, pump)
constexpr uint8_t OUT_V1   = 1 << 0;
constexpr uint8_t OUT_V2   = 1 << 1;
constexpr uint8_t OUT_V3   = 1 << 2;
constexpr uint8_t OUT_PUMP = 1 << 3;

enum Profile : uint8_t {
  PROFILE_A,  // relays, ESP active always
  PROFILE_B,  // MOSFETs, ESP active always
  PROFILE_C,  // relays, ESP standby between cycles
  PROFILE_D   // MOSFETs, ESP standby between cycles
};

// All parameters in integers. Initial values: PDF Task 1, table 4.1 (provisional).
struct LoadParams {
  uint32_t pumpI_mA[3];   // pump current per fluid 1..3, at Vs
  uint32_t valveI_mA;     // valve coil current, each valve, at Vs
  uint32_t relayP_mW;     // relay module coil per active channel (5 V side)
  uint32_t rdsOn_mOhm;    // MOSFET R_DS(on) at VGS = 3.3 V (profiles B, D)
  uint32_t espAct_mW;     // ESP32 board active, at 5 V board input
  uint32_t espStby_mW;    // ESP32 board low-power standby (profiles C, D)
  uint32_t eta5V_pm;      // 5 V converter efficiency active, per mille
  uint32_t eta5VStby_pm;  // 5 V converter efficiency standby, per mille
  uint32_t vs_mV;         // supply voltage
};

extern const LoadParams LOAD_DEFAULTS;

// Instantaneous power, split by boundary. All in microwatt (exact integers
// for I^2*R and eta; Task 2 integrates uW * ms = nJ, or divides by 1000 for mW).
struct PowerBreakdown {
  uint32_t side12_uW;   // pump + valves + MOSFET conduction losses
  uint32_t side5_uW;    // ESP32 + relay coils (at converter output)
  uint32_t load_uW;     // P_load   = side12 + side5
  uint32_t supply_uW;   // P_supply = side12 + side5 / eta
};

struct LoadModel {
  LoadParams p = LOAD_DEFAULTS;
  Profile profile = PROFILE_A;

  // mask: OUT_* bits. inCycle: false = between cycles (standby rules apply).
  PowerBreakdown power(uint8_t mask, bool inCycle) const;

  // Serial "set <name> <value>": returns false on unknown name or bad value
  bool set(const char* name, long value);
};

const char* profileName(Profile p);
