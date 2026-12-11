# Milestone 2 – Opdracht-eisen (Nederlands)

Bron: `docs/Milestone2_Virtual_Energy_and_Fault_Monitoring_v1.pdf` (source of truth). Bij twijfel wint de PDF.
Dit document wordt taak voor taak aangevuld. Status: **Task 1 uitgewerkt**, overige taken volgen.

---

## 0. Overzicht Milestone 2

Je bouwt verder op de Milestone 1 controller, nog steeds in Wokwi (de onderdelen zijn onderweg). Verplicht deel ≈ 30 uur, 90 punten; research tasks (optioneel) max 10 punten.

| Task | Onderwerp | Uren | Checkpoint | Punten |
|---|---|---|---|---|
| 0 | M1 timing vastleggen + meetbare tests (Logic Analyzer, VCD) | 3 | C1 (week 1) | 10 |
| 1 | Component model + energy boundary | 3 | C1 | 25 (samen met Task 2) |
| 2 | EnergyMonitor (energie-integratie, host tests) | 6 | C1 | ↑ |
| 3 | Fault handling, ERROR state, watchdog | 6 | C2 (week 2) | 20 |
| 4 | Virtuele batterij + dagprofiel | 2 | C3 (week 3) | 10 (samen met Task 5) |
| 5 | Vergelijking profielen A–D | 2 | C3 | ↑ |
| 6 | Eindverificatie T1–T12 | 1 | C3 | 5 |
| 7 | Hardware-readiness package (schema, drivers, meetplan) | 5 | C2 | 15 |

Prioriteit als de tijd op raakt (van boven naar beneden schrappen): 1) veilig gedrag, 2) energiemodel, 3) analyse, 4) research.

### Architectuur-regels die voor álle taken gelden (PDF §2)

- De M1 non-blocking state machine blijft.
- **Observers** (energy model, battery model) mogen **nooit** outputs veranderen.
- Alleen de **controller** en de **fault manager** sturen outputs; de fault manager mag alleen de safe state forceren.
- Eén functie `applyOutputs()` schrijft de GPIO's, controleert de interlocks zelfstandig opnieuw en **meldt elke wijziging aan de observers**.
- **Clock injection:** modules roepen zelf nooit `millis()` aan; ze krijgen `nowMs` als argument (zodat je ze op de PC kunt testen met gesimuleerde tijd).

---

## 1. Task 1 – Component model en energy boundary (≈ 3 h, Checkpoint 1)

### 1.1 Wat is de bedoeling (in één alinea)

Je maakt een **rekenmodel** van wat elk onderdeel verbruikt als het aan staat. Nog niets meten, nog niets integreren over tijd (dat is Task 2): alleen vastleggen *welk onderdeel hoeveel vermogen trekt*, *aan welke kant van de voeding* (12 V of 5 V) en *met welke driver* (relay of MOSFET). Alle getallen staan op **één plek** (een configuration table), zodat je ze later vervangt door gemeten waarden zonder de controller-code aan te raken. Daarnaast moet je de parameters **tijdens runtime via Serial** kunnen bekijken en aanpassen.

### 1.2 Eisen

**E1.1 – Basic energy model.** Elk onderdeel trekt een constant vermogen zolang het aan staat: `P = U · I`. Geen inrush current, geen spanningsafhankelijkheid (dat is het Extended model, research R1/R2). Alle referenties (T1–T12, Appendix A) gebruiken het Basic model.

**E1.2 – Parametertabel** (begin­waarden, allemaal voorlopig):

| Parameter | Symbool | Beginwaarde | Wordt later vervangen door |
|---|---|---|---|
| Pompstroom per vloeistof i | I_pump,i | 1,00 A @ 12 V (12 W), voor alle drie gelijk | Meting per vloeistof (viscositeit, nozzle back-pressure) |
| Klepspoel stroom (per klep) | I_valve | 0,30 A @ 12 V (3,6 W) | Datasheet / meting |
| Relay coil per kanaal | P_relay | 0,35 W (5 V, 70 mA) | Datasheet module / meting |
| MOSFET R_DS(on) @ V_GS = 3,3 V (profiel B, D) | R_DS(on) | 0,05 Ω (placeholder) | Datasheet gekozen MOSFET |
| ESP32 board actief (Wi-Fi uit) | P_esp,act | 0,50 W | Meting op het echte board |
| ESP32 low-power standby (profiel C, D) | P_esp,stby | 0,05 W (doel, geen datasheetwaarde) | Meting (Stage 3) |
| 5 V converter efficiëntie actief | η5V | 0,85 | Datasheet bij werkelijke belasting |
| 5 V converter efficiëntie standby | η5V,stby | 0,70 (placeholder) | Datasheet bij lichte belasting |
| Voedingsspanning | Vs | 12,0 V | Meting |

- Let op: de pompstroom is **per vloeistof** een aparte parameter (3 waarden), ook al zijn ze nu gelijk.
- **De controller-code mag geen van deze getallen bevatten.** Ze staan in één configuratie-structuur (bijv. `LoadModel` in een eigen header).

**E1.3 – Model boundary: twee energieën, strikt gescheiden.**

- `E_load = Σ E_i` → energie verbruikt **in** de componenten.
- `E_supply = E_12V + E_5V / η5V` → energie uit de **voeding**.
  - 12 V kant (direct gevoed): pomp, kleppen, en MOSFET-geleidingsverliezen (profiel B/D).
  - 5 V kant (via converter): ESP32 en relay coils.
  - Tussen cycli (standby) gebruik je η5V,stby i.p.v. η5V.
- De ESP32-grens is de **5 V ingang van het board**: de 0,5 W bevat de on-board regulator al.
- Tests T1–T12 en Appendix A controleren `E_load`; de batterij (Task 4) en de vergelijking (Task 5) gebruiken `E_supply`.

**E1.4 – Driver profiles**, runtime selecteerbaar:

| Profiel | Drivers | Standby elektronica |
|---|---|---|
| A – Baseline | Relays (coilverbruik 0,35 W per actief kanaal, 5 V kant) | P_esp,act altijd |
| B – MOSFET | MOSFETs (I²·R_DS(on) verlies, 12 V kant, géén relay coils) | P_esp,act altijd |
| C – Low-power standby | Relays | P_esp,stby tussen cycli |
| D – Combined | MOSFETs | P_esp,stby tussen cycli |

**E1.5 – Serial commando's**, bijvoorbeeld:
- `profile C` – profiel kiezen
- `set pump.I 950` – parameter wijzigen (eenheid mA)
- `show params` – alle parameters + actief profiel tonen

**E1.6 – Regel bij parameterwijziging:** hetzelfde als bij een output-wijziging: eerst het verstreken interval integreren met de **oude** waarde, daarna de nieuwe waarde toepassen. (Dit wordt pas echt relevant als de EnergyMonitor van Task 2 er is; test T10 controleert het.)

### 1.3 Test bij Task 1: T3 – Instantaneous power (profiel A, 12,0 V)

| Toestand | Wat staat aan | Verwacht vermogen |
|---|---|---|
| Spraying | pomp 12 W + 1 klep 3,6 W + 2 relay coils 0,7 W + ESP32 0,5 W | **16,80 W** |
| Valve only | klep 3,6 W + 1 relay coil 0,35 W + ESP32 0,5 W | **4,45 W** |
| All off | ESP32 0,5 W | **0,50 W** |

Dit is `E_load`-vermogen (zonder η5V).

### 1.4 Deliverables (Checkpoint 1)

1. **Configuration table in de code** – de enige plek voor alle parameters.
2. **Assumption table** (document): per parameter waarde, bron, en *hoe* je hem gaat meten.
3. **Serial log** met `profile`, `set` en `show params`, plus het resultaat van T3.
4. **Conclusie** (max ½ pagina, template PDF §12.1: Goal / Evidence / Result vs expected / Assumptions / Answer) op de vraag:
   *Welke parameter heeft de grootste onzekerheid? Hoeveel verandert E_load van de standaardcyclus bij ±20 % fout daarin, en hoe ga je hem meten?*
   - Hint: de pomp levert 1 080 J van de 1 519 J (≈ 71 %) in Appendix A. ±20 % pompstroom → ±216 J → ≈ ±14 % E_load. Pompstroom per vloeistof is ook de meest onzekere (viscositeit, back-pressure) → meten met INA219/INA226 in de pomptak (Task 7, meetplan).

---

### 1.5 Vergelijking met de huidige code (`src/main.cpp`, commit `dd081c5`)

**Wat je al hebt en wat bruikbaar is voor Task 1/2:**

| Aanwezig | Relevantie |
|---|---|
| `setOutputs()` is de enige plek die GPIO's schrijft en checkt de interlocks (max 1 klep, pomp niet zonder klep) | Bijna de `applyOutputs()` uit §2. Er mist alleen het **melden aan observers** (output-mask + `nowMs` naar de EnergyMonitor). Dat is precies het haakje waar het energiemodel aan komt. |
| Non-blocking `millis()` state machine met fasen | Blijft zoals het is. |
| Timings als `constexpr` bovenin | Goede gewoonte, maar dit zijn controller-timings, geen componentparameters. |

**Wat voor Task 1 nog volledig ontbreekt:**

- [ ] Configuratie-structuur met alle parameters uit E1.2 (incl. pompstroom per vloeistof).
- [ ] Profielen A–D en de logica welk onderdeel bij welk profiel meetelt (relay coils vs. MOSFET-verlies, P_esp,act vs. P_esp,stby).
- [ ] Functie die uit de output-mask (+ huidige fluid, + profiel, + standby/actief) het vermogen berekent, gesplitst in 12 V- en 5 V-kant.
- [ ] Serial command parser: `profile`, `set <param> <waarde>`, `show params`.
- [ ] T3 log.
- [ ] Assumption table en conclusie (document).

Eerlijk gezegd: van Task 1 zelf zit er nog niets in de code. Wat je wél al veel hebt is fault handling met de FLOW-input; dat hoort bij **Task 3** (zie hieronder).

### 1.6 Aandachtspunten voor latere taken (al gezien in de code)

Niet voor nu, maar goed om te weten omdat ze botsen met de nieuwe PDF:

1. **Pinout verandert in M2** (PDF §6.1): FLOW → **GPIO 32**, tank-low DIP switch → **GPIO 13 / 14 / 4**, ACK → **GPIO 23**. Jouw code gebruikt nu FLOW = 13, RESET = 4, DIGITAL ERROR = 23. Dat moet om in Task 3.
2. **`SWITCH_DELAY` = 3000 ms** en t1/t2/t3 = 10/8/15 s. De referenties (T4, Appendix A) rekenen met **500 ms** en **30/20/40 s**. Voor de tests moet dit dus naar 500 ms en de standaard wash.
3. **Tijddefinitie** (Task 0): t_i loopt van **pomp AAN tot pomp UIT**. Jouw code start de fluid timer pas bij flow detected, en wacht bij pomp UIT op "flow stopped" vóór de klep sluit. Daardoor klopt de tijdlijn niet meer met Appendix A (92,5 s). Dat moet in Task 0 / Task 3 opnieuw bekeken worden.
4. **STOP** moet eindigen met cycle result `ABORTED_STOP` (relevant voor het energierapport, Task 2).
5. Fault codes in M2 zijn genummerd (F01, F02, F04, F05, F06, F08); jouw foutmeldingen zijn nu vrije tekst.

---

## 2. Task 2 – Energy integration module

_Volgt._

## 3. Task 0, 3, 4, 5, 6, 7

_Volgen, taak voor taak._
