# Task 1 – Component model: assumptions and conclusion

Code: `src/LoadModel.h` / `src/LoadModel.cpp` (`LOAD_DEFAULTS` is the only place for these numbers).
Source of all initial values: Milestone 2 PDF, §4.1 table. All values are provisional.

## 1. Assumption table

| Parameter | Symbol | Code name / unit | Value | Source | How it will be measured |
|---|---|---|---|---|---|
| Pump current, fluid 1 | I_pump,1 | `pump1.I` mA | 1000 mA (12 W @ 12 V) | PDF §4.1 (placeholder, same for all fluids) | INA219/INA226 high-side shunt in the pump branch, steady state during FLUID_1 with the real fluid and nozzle; average over ≥ 5 s after start-up |
| Pump current, fluid 2 | I_pump,2 | `pump2.I` mA | 1000 mA | PDF §4.1 | Same, during FLUID_2 (different viscosity / back-pressure) |
| Pump current, fluid 3 | I_pump,3 | `pump3.I` mA | 1000 mA | PDF §4.1 | Same, during FLUID_3 |
| Valve coil current (each) | I_valve | `valve.I` mA | 300 mA (3.6 W) | PDF §4.1, to be checked against valve datasheet | INA219 in one valve branch, coil warm (after ≥ 1 min ON, coil resistance rises with temperature) |
| Relay coil, per channel | P_relay | `relay.P` mW | 350 mW (5 V, 70 mA) | PDF §4.1, module datasheet | Current on the module's 5 V input with 0, 1 and 2 channels ON; difference = per-channel coil + LED |
| MOSFET R_DS(on) @ V_GS = 3.3 V | R_DS(on) | `rds` mΩ | 50 mΩ | PDF §4.1 placeholder | Datasheet of the chosen logic-level MOSFET (spec at V_GS ≤ 3.3 V); check: voltage drop V_DS at pump current |
| ESP32 board, active (Wi-Fi off) | P_esp,act | `esp.act` mW | 500 mW | PDF §4.1 | Shunt (INA219) on the board's 5 V input, IDLE with outputs OFF |
| ESP32 board, low-power standby | P_esp,stby | `esp.stby` mW | 50 mW | PDF §4.1 (target, not a datasheet value) | Same shunt in light/deep-sleep (Stage 3); needs a low-current range (INA226 or µCurrent) |
| 5 V converter efficiency, active | η5V | `eta` ‰ | 850 ‰ | PDF §4.1 | P_out / P_in: measure input (12 V side) and output (5 V side) power at real load |
| 5 V converter efficiency, standby | η5V,stby | `eta.stby` ‰ | 700 ‰ (placeholder) | PDF §4.1 | Same at standby load (≈ 10 mA); light-load efficiency differs most |
| Supply voltage | Vs | `vs` mV | 12000 mV | PDF §4.1 | Multimeter / INA219 bus voltage at the supply terminals, loaded and unloaded |

### Model rules (as implemented)

- **Basic model**: constant power while ON, P = Vs · I for pump and valves. No inrush, no voltage dependence.
- **12 V side**: pump, valves, MOSFET conduction loss I²·R_DS(on) per conducting channel (profiles B, D).
- **5 V side**: ESP32 (boundary = 5 V board input, includes on-board regulator) and relay coils per channel that is ON (profiles A, C).
- **P_load** = 12 V side + 5 V side. **P_supply** = 12 V side + 5 V side / η, with η = η5V in a cycle and η5V,stby between cycles (all profiles, as in the PDF Task 4 formula).
- **In cycle** = controller state ≠ IDLE (RUNNING and ERROR keep the ESP32 active). Profiles C/D use P_esp,stby only in IDLE.
- Pump current is taken from the fluid whose valve is open (the interlock guarantees exactly one).
- Internal unit is µW (integers): I²·R of a valve (4.5 mW) and the division by η are then exact or rounded to 1 µW.

## 2. T3 – Instantaneous power (profile A, 12.0 V, P_load)

| State | Expected | Model |
|---|---|---|
| Spraying (pump + 1 valve) | 16.80 W | 16 800.000 mW |
| Valve only | 4.45 W | 4 450.000 mW |
| All off | 0.50 W | 500.000 mW |

Checked on the host (`test/host/test_loadmodel.cpp`, all PASS) and printed at boot / with `t3` in the Serial monitor (scenario `test/09_task1_params.yaml`, log in `docs/logs/task1_serial.txt`).

## 3. Conclusion (template PDF §12.1)

**Goal.** Find the parameter with the largest uncertainty and its effect on E_load of the standard wash (30 / 20 / 40 s, 500 ms switch delay, profile A).

**Evidence.** Appendix A energy split (E_load = 1 519.18 J). Effect of a ±20 % error in each parameter alone (E ∝ parameter in the Basic model):

| Parameter | Energy share [J] | ±20 % → ΔE_load [J] | ΔE_load [%] | Uncertainty of the initial value |
|---|---|---|---|---|
| I_pump (all fluids) | 1 080.00 | ±216.0 | **±14.2 %** | High: placeholder, depends on viscosity and nozzle back-pressure per fluid |
| I_valve | 329.40 | ±65.9 | ±4.3 % | Medium: datasheet value, coil warms up |
| P_relay | 63.53 | ±12.7 | ±0.8 % | Low: module datasheet |
| P_esp,act | 46.25 | ±9.3 | ±0.6 % | Medium, but small share |
| Vs | 1 409.40 | ±281.9 | ±18.6 % | Low: trivially measured to < 1 % |

**Result vs expected.** Matches the hint in the requirements: pump ≈ 71 % of E_load, ±20 % → ±216 J ≈ ±14 %. Supply side: ±216 J of E_supply = 1 538.55 J → ±14.0 % (pump is on the 12 V side, no η).

**Assumptions.** Basic model; error applies to all three fluids at once. If only one fluid is off by 20 %, e.g. fluid 3 (40 s, 480 J): ±96 J = ±6.3 %. Vs has the largest *sensitivity* but not the largest *uncertainty*: it is measured directly, and in reality the current also changes with Vs (research R2).

**Answer.** The **pump current per fluid** (I_pump,i) has the largest uncertainty: it is a placeholder and depends on viscosity and nozzle back-pressure. A ±20 % error changes E_load of the standard cycle by **±216 J (±14.2 %)**: 1 519.18 J → 1 303.18 … 1 735.18 J (0.3620 … 0.4820 Wh). It will be measured with an INA219/INA226 high-side shunt in the pump branch, per fluid, as steady-state average during each FLUID phase (start-up current excluded, that is R1); the three values are then entered with `set pump1.I` … `set pump3.I` and later in `LOAD_DEFAULTS` (Task 7 measurement plan).
