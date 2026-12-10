#include <Arduino.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include "decoder.h"

// Port of the decoding logic of baetzst/Buderus-Logamatic-for-iobroker (MIT),
// based on flyingflo/logamatic. All tables live in flash (PROGMEM).

enum Type : uint8_t {
  T_U8, T_HEX, T_TEMP, T_RAUM, T_AUSSEN, T_SOLT, T_COLL, T_HOURS, T_UINT,
  T_SLOT, T_HKMODE, T_KESSEL, T_BRENNER, T_HKS1, T_HKS2, T_WWS1, T_WWS2, T_SOLST, T_SBW1, T_SBW2, T_SBW3,
  // settable parameters (configuration frames)
  T_ONOFF, T_WTAG, T_HSYS, T_ABSENK, T_KFOLGE, T_FOLGE, T_SOLMODE, T_SOLVERB, T_HEKT, T_ABGAS, T_PCT10
};
enum : uint8_t { FL_DIAG = 1, FL_PCT = 2, FL_TOTAL = 4 };

struct FieldDef {
  uint8_t idx;     // first byte (most significant byte for multi-byte values)
  uint8_t type;
  uint8_t nb;      // number of bytes
  uint8_t flags;
  char name[40];
};

struct MonDef {
  uint8_t oid;
  uint8_t isConf;
  uint8_t datalen;
  uint8_t nf;
  const FieldDef* fields;
  char name[17];
};

#define FD(i, t, n, f, s) { i, t, n, f, s }

static const FieldDef F_HK[] PROGMEM = {
  FD(0, T_HKS1, 1, 0, "Betriebswerte_1"),
  FD(1, T_HKS2, 1, 0, "Betriebswerte_2"),
  FD(2, T_TEMP, 1, 0, "Vorlaufsolltemperatur"),
  FD(3, T_TEMP, 1, 0, "Vorlaufisttemperatur"),
  FD(4, T_RAUM, 1, 0, "Raumsolltemperatur"),
  FD(5, T_RAUM, 1, 0, "Raumisttemperatur"),
  FD(8, T_U8, 1, 0, "Pumpe"),
  FD(9, T_U8, 1, FL_PCT, "Stellglied"),
};
static const FieldDef F_KESSEL[] PROGMEM = {
  FD(0, T_TEMP, 1, 0, "Kesselvorlauf-Solltemperatur"),
  FD(1, T_TEMP, 1, 0, "Kesselvorlauf-Isttemperatur"),
  FD(7, T_KESSEL, 1, 0, "Kesselstatus"),
  FD(8, T_U8, 1, 0, "Brenner_Ansteuerung"),
  FD(34, T_BRENNER, 1, 0, "Brennerstatus"),
};
static const FieldDef F_KESSELH[] PROGMEM = {
  FD(6, T_TEMP, 1, 0, "Kesselvorlauf-Solltemperatur"),
  FD(7, T_TEMP, 1, 0, "Kesselvorlauf-Isttemperatur"),
  FD(14, T_HEX, 1, 0, "HD-Mode_der_UBA"),
  FD(20, T_TEMP, 1, 0, "Kesselruecklauf-Isttemperatur"),
};
static const FieldDef F_CONF[] PROGMEM = {
  FD(0, T_AUSSEN, 1, 0, "Aussentemperatur"),
  FD(6, T_SLOT, 1, FL_DIAG, "Modul_in_Slot_1"),
  FD(7, T_SLOT, 1, FL_DIAG, "Modul_in_Slot_2"),
  FD(8, T_SLOT, 1, FL_DIAG, "Modul_in_Slot_3"),
  FD(9, T_SLOT, 1, FL_DIAG, "Modul_in_Slot_4"),
  FD(10, T_SLOT, 1, FL_DIAG, "Modul_in_Slot_A"),
  FD(18, T_TEMP, 1, 0, "Anlagenvorlaufsolltemperatur"),
  FD(19, T_TEMP, 1, 0, "Anlagenvorlaufisttemperatur"),
  FD(23, T_TEMP, 1, 0, "Regelgeraetevorlaufisttemperatur"),
};
static const FieldDef F_SOLAR[] PROGMEM = {
  FD(0, T_SBW1, 1, 0, "Betriebswerte_1"),
  FD(1, T_SBW2, 1, 0, "Betriebswerte_2"),
  FD(2, T_SBW3, 1, 0, "Betriebswerte_3"),
  FD(3, T_COLL, 2, 0, "Kollektortemperatur"),
  FD(5, T_U8, 1, FL_PCT, "Modulation_Pumpe"),
  FD(6, T_SOLT, 1, 0, "T1_Temp_unten"),
  FD(7, T_SOLST, 1, 0, "T1_Betriebsstatus"),
  FD(8, T_SOLT, 1, 0, "T2_Temp_unten"),
  FD(9, T_SOLST, 1, 0, "T2_Betriebsstatus"),
  FD(10, T_TEMP, 1, 0, "Temperatur_Speichermitte"),
  FD(11, T_TEMP, 1, 0, "Anlagenruecklauftemperatur"),
  FD(24, T_HOURS, 3, FL_TOTAL, "Betriebsstunden"),
};
static const FieldDef F_WMZ[] PROGMEM = {
  FD(6, T_UINT, 2, 0, "W_today"),
  FD(8, T_UINT, 2, 0, "W_yesterday"),
  FD(30, T_UINT, 4, FL_TOTAL, "W_overall"),
};
static const FieldDef F_WW[] PROGMEM = {
  FD(0, T_WWS1, 1, 0, "Betriebswerte_1"),
  FD(1, T_WWS2, 1, 0, "Betriebswerte_2"),
  FD(2, T_TEMP, 1, 0, "Warmwasser_Solltemperatur"),
  FD(3, T_TEMP, 1, 0, "Warmwasser_Isttemperatur"),
};
// ---- settable parameters (configuration frames, "Einstellbare Parameter Logamatic 4000", 05/2009) ----
// Index = block offset (multiples of 7) + byte number - 1. Frames are only sent by the controller on request.
static const FieldDef F_CHK[] PROGMEM = {      // heating circuit
  FD(1, T_AUSSEN, 1, FL_DIAG, "T_Sommer"),
  FD(2, T_RAUM, 1, FL_DIAG, "T_Nacht"),
  FD(3, T_RAUM, 1, FL_DIAG, "T_Tag"),
  FD(4, T_HKMODE, 1, FL_DIAG, "Modus"),
  FD(18, T_TEMP, 1, FL_DIAG, "Auslegungstemperatur"),
  FD(57, T_HSYS, 1, FL_DIAG, "Heizsystem"),
  FD(63, T_ABSENK, 1, FL_DIAG, "Absenkart_Ferien"),
  FD(64, T_AUSSEN, 1, FL_DIAG, "Aussenhalttemperatur_Ferien"),
};
static const FieldDef F_CWW[] PROGMEM = {      // hot water
  FD(1, T_ONOFF, 1, FL_DIAG, "Desinfektion"),
  FD(2, T_TEMP, 1, FL_DIAG, "Desinfektionstemperatur"),
  FD(3, T_WTAG, 1, FL_DIAG, "Desinfektionstag"),
  FD(4, T_U8, 1, FL_DIAG, "Desinfektionsstunde"),
  FD(10, T_TEMP, 1, FL_DIAG, "T_s"),
  FD(14, T_HKMODE, 1, FL_DIAG, "Modus"),
  FD(19, T_U8, 1, FL_DIAG, "Zirkulationspumpenlaeufe_pro_Std"),
  FD(22, T_HKMODE, 1, FL_DIAG, "Betriebsart_Zirkulationspumpe"),
  FD(44, T_U8, 1, FL_DIAG, "Uhrzeit_taegliche_Aufheizung"),
};
static const FieldDef F_CSTR[] PROGMEM = {     // strategy floor-standing (FM447)
  FD(2, T_KFOLGE, 1, FL_DIAG, "Manuelle_Kesselfolge"),
  FD(3, T_KFOLGE, 1, FL_DIAG, "Strategiefolge_1"),
  FD(4, T_KFOLGE, 1, FL_DIAG, "Strategiefolge_2"),
  FD(5, T_KFOLGE, 1, FL_DIAG, "Strategiefolge_3"),
  FD(22, T_U8, 1, FL_DIAG, "Anzahl_zu_sperrender_Kessel"),
  FD(23, T_AUSSEN, 1, FL_DIAG, "Lastbegrenzung_Aussentemperaturwert_1"),
  FD(24, T_AUSSEN, 1, FL_DIAG, "Lastbegrenzung_Aussentemperaturwert_2"),
  FD(30, T_AUSSEN, 1, FL_DIAG, "Strategie_Aussentemperaturgrenze_1"),
  FD(31, T_AUSSEN, 1, FL_DIAG, "Strategie_Aussentemperaturgrenze_2"),
};
static const FieldDef F_CKES[] PROGMEM = {     // boiler floor-standing
  FD(12, T_ABGAS, 1, FL_DIAG, "Grenze_Abgastemperatur"),
  FD(66, T_AUSSEN, 1, FL_DIAG, "Lastbegrenzung_2x1_stufiger_Brenner"),
  FD(73, T_U8, 1, FL_DIAG, "Nachtabsenkung_Kesselkennlinie"),
  FD(74, T_HKMODE, 1, FL_DIAG, "Betriebsart_Kesselkennlinie"),
  FD(77, T_HEKT, 2, FL_DIAG, "Maximale_Brennerleistung_Gas"),
  FD(79, T_HEKT, 2, FL_DIAG, "Minimale_Brennerleistung_Gas"),
  FD(81, T_HEKT, 2, FL_DIAG, "Maximale_Brennerleistung_Oel"),
  FD(84, T_HEKT, 2, FL_DIAG, "Minimale_Brennerleistung_Oel"),
  FD(87, T_U8, 1, FL_DIAG | FL_PCT, "Korrekturpunkt_x_Linearisierung"),
  FD(88, T_U8, 1, FL_DIAG | FL_PCT, "Korrekturpunkt_y_Linearisierung"),
};
static const FieldDef F_CSOL[] PROGMEM = {     // solar (FM443)
  FD(4, T_SOLMODE, 1, FL_DIAG, "Betriebsart"),
  FD(5, T_SOLVERB, 1, FL_DIAG, "Verbraucher_Umschaltung"),
  FD(7, T_TEMP, 1, FL_DIAG, "Maximaltemperatur_Speicher_1"),
  FD(8, T_TEMP, 1, FL_DIAG, "Minimaltemperatur_Speicher_1"),
  FD(18, T_TEMP, 1, FL_DIAG, "Maximaltemperatur_Speicher_2"),
  FD(28, T_PCT10, 1, FL_DIAG, "Glykolanteil"),
};
static const FieldDef F_CUBA[] PROGMEM = {     // strategy wall-hung (UBA, FM456/457)
  FD(3, T_FOLGE, 1, FL_DIAG, "Folgeumkehr"),
  FD(7, T_U8, 1, FL_DIAG, "Anhebung_Sollwert_hydraulische_Weiche"),
};
static const FieldDef F_C458[] PROGMEM = {     // strategy FM458
  FD(5, T_U8, 1, FL_DIAG, "Anzahl_freigegebener_Kessel_extern"),
  FD(7, T_AUSSEN, 1, FL_DIAG, "Schwelle_minimale_Kesselanzahl"),
  FD(8, T_AUSSEN, 1, FL_DIAG, "Schwelle_Freigabe_aller_Kessel"),
  FD(9, T_U8, 1, FL_DIAG, "Max_Kessel_bei_warmer_Aussentemp"),
  FD(12, T_U8, 1, FL_DIAG, "Kesselfolge_A"),
  FD(14, T_U8, 1, FL_DIAG, "Kesselfolge_B"),
  FD(15, T_U8, 1, FL_DIAG, "Kesselfolge_C"),
  FD(16, T_U8, 1, FL_DIAG, "Kesselfolge_D"),
  FD(17, T_AUSSEN, 1, FL_DIAG, "Umschaltschwelle_A"),
  FD(18, T_AUSSEN, 1, FL_DIAG, "Umschaltschwelle_B"),
  FD(19, T_AUSSEN, 1, FL_DIAG, "Umschaltschwelle_C"),
};
static const FieldDef F_CSCH[] PROGMEM = {     // switching clock channel (party / holidays only)
  FD(2, T_U8, 1, FL_DIAG, "Heizzeitverlaengerung"),
  FD(3, T_U8, 1, FL_DIAG, "Ferientage"),
};

#define NF(a) (sizeof(a) / sizeof(a[0]))
#define MD(oid, conf, len, arr, nm) { oid, conf, len, (uint8_t)NF(arr), arr, nm }

static const MonDef MONS[] PROGMEM = {
  MD(0x80, 0, 18, F_HK, "Heizkreis_1"), MD(0x81, 0, 18, F_HK, "Heizkreis_2"),
  MD(0x82, 0, 18, F_HK, "Heizkreis_3"), MD(0x83, 0, 18, F_HK, "Heizkreis_4"),
  MD(0x84, 0, 12, F_WW, "Warmwasser"),
  MD(0x88, 0, 42, F_KESSEL, "Kessel"),
  MD(0x89, 0, 24, F_CONF, "Konfiguration"),
  MD(0x8A, 0, 18, F_HK, "Heizkreis_5"), MD(0x8B, 0, 18, F_HK, "Heizkreis_6"),
  MD(0x8C, 0, 18, F_HK, "Heizkreis_7"), MD(0x8D, 0, 18, F_HK, "Heizkreis_8"),
  MD(0x8E, 0, 18, F_HK, "Heizkreis_9"),
  MD(0x92, 0, 60, F_KESSELH, "Kessel_1"), MD(0x93, 0, 60, F_KESSELH, "Kessel_2"),
  MD(0x94, 0, 60, F_KESSELH, "Kessel_3"), MD(0x95, 0, 60, F_KESSELH, "Kessel_4"),
  MD(0x96, 0, 60, F_KESSELH, "Kessel_5"), MD(0x97, 0, 60, F_KESSELH, "Kessel_6"),
  MD(0x98, 0, 60, F_KESSELH, "Kessel_7"), MD(0x99, 0, 60, F_KESSELH, "Kessel_8"),
  MD(0x9B, 0, 36, F_WMZ, "Waermemenge"),
  MD(0x9E, 0, 54, F_SOLAR, "Solar"),
  // configuration frames (only seen when somebody requests them)
  MD(0x07, 1, 69, F_CHK, "Heizkreis_1"), MD(0x08, 1, 69, F_CHK, "Heizkreis_2"),
  MD(0x09, 1, 69, F_CHK, "Heizkreis_3"), MD(0x0A, 1, 69, F_CHK, "Heizkreis_4"),
  MD(0x16, 1, 69, F_CHK, "Heizkreis_5"), MD(0x18, 1, 69, F_CHK, "Heizkreis_6"),
  MD(0x1A, 1, 69, F_CHK, "Heizkreis_7"), MD(0x1C, 1, 69, F_CHK, "Heizkreis_8"),
  MD(0x0C, 1, 48, F_CWW, "Warmwasser"),
  MD(0x10, 1, 90, F_CKES, "Kessel"),
  MD(0x20, 1, 34, F_CSTR, "Strategie"),
  MD(0x0E, 1, 13, F_CUBA, "Strategie_UBA"),
  MD(0x26, 1, 20, F_C458, "Strategie_FM458"),
  MD(0x24, 1, 34, F_CSOL, "Solar"),
  MD(0x11, 1, 6, F_CSCH, "Schaltuhr_1"), MD(0x12, 1, 6, F_CSCH, "Schaltuhr_2"),
  MD(0x13, 1, 6, F_CSCH, "Schaltuhr_3"), MD(0x14, 1, 6, F_CSCH, "Schaltuhr_4"),
  MD(0x15, 1, 6, F_CSCH, "Schaltuhr_5"), MD(0x17, 1, 6, F_CSCH, "Schaltuhr_6"),
  MD(0x19, 1, 6, F_CSCH, "Schaltuhr_7"), MD(0x1B, 1, 6, F_CSCH, "Schaltuhr_8"),
  MD(0x1D, 1, 6, F_CSCH, "Schaltuhr_9"), MD(0x1F, 1, 6, F_CSCH, "Schaltuhr_10"),
};
#define NMON (sizeof(MONS) / sizeof(MONS[0]))

// ---- flag names (NUL separated, bit 0 first) --------------------------------
static const char S_HK1[] PROGMEM =
  "Ausschaltoptimierung\0Einschaltoptimierung\0Automatik\0Warmwasservorrang\0"
  "Estrichtrocknung\0Ferien\0Frostschutz\0Manuell";
static const char S_HK2[] PROGMEM =
  "Sommer\0Tag\0keine Kommunikation mit FB\0FB fehlerhaft\0Fehler Vorlauff\xC3\xBChler\0"
  "maximaler Vorlauf\0externer St\xC3\xB6reingang\0Party";
static const char S_WW1[] PROGMEM =
  "Automatik\0Desinfektion\0Nachladung\0Ferien\0Fehler Desinfektion\0Fehler F\xC3\xBChler\0"
  "Fehler WW bleibt kalt\0Fehler Anode";
static const char S_WW2[] PROGMEM =
  "Laden\0Manuell\0Nachladen\0Ausschaltoptimierung\0Einschaltoptimierung\0Tag\0Warm\0Vorrang";
static const char S_SB1[] PROGMEM =
  "Fehler Einstellung Hysterese\0Speicher 2 auf max. Temperatur\0"
  "Speicher 1 auf max. Temperatur\0Kollektor auf max. Temperatur";
static const char S_SB2[] PROGMEM =
  "Fehler F\xC3\xBChler Anlagenr\xC3\xBC""cklauf Bypass defekt\0"
  "Fehler F\xC3\xBChler Speichermitte Bypass defekt\0"
  "Fehler Volumenstromz\xC3\xA4hler WZ defekt\0"
  "Fehler F\xC3\xBChler R\xC3\xBC""cklauf WZ defekt\0"
  "Fehler F\xC3\xBChler Vorlauf WZ defekt\0"
  "Fehler F\xC3\xBChler Speicher-unten 2 defekt\0"
  "Fehler F\xC3\xBChler Speicher-unten 1 defekt\0"
  "Fehler F\xC3\xBChler Kollektor defekt";
static const char S_SB3[] PROGMEM =
  "Umschaltventil Speicher 2 zu\0Umschaltventil Speicher 2 auf/Speicherladepumpe2\0"
  "Umschaltventil Bypass zu\0Umschaltventil Bypass auf\0Sekund\xC3\xA4rpumpe Speicher 2 Betrieb";

static const char S_KES[] PROGMEM =
  "Abgastest\0Betriebsstunden 1. Stufe\0Kesselschutz\0Unter Betrieb\0Leistung frei\0"
  "Leistung hoch\0Betriebsstunden 2. Stufe\0Frei";
static const char S_BRE[] PROGMEM =
  "Abgastest\0Brenner runter / aus\0Brenner Auto\0Brenner 1. Stufe\0Brenner 2. Stufe\0"
  "Handschalter Modul in Stellung \xE2\x80\x9E""0\xE2\x80\x9C\0"
  "Handschalter Modul in Stellung \xE2\x80\x9E""HAND\xE2\x80\x9C\0"
  "Handschalter Modul in Stellung \xE2\x80\x9E""AUT\xE2\x80\x9C";

struct SlotName { uint8_t code; char name[7]; };
static const SlotName SLOTS[] PROGMEM = {
  {1, "frei"}, {2, "ZM432"}, {3, "FM442"}, {4, "FM441"}, {5, "FM447"}, {6, "ZM432"},
  {7, "FM445"}, {8, "FM451"}, {9, "FM454"}, {10, "ZM424"}, {11, "UBA"}, {12, "FM452"},
  {13, "FM448"}, {14, "ZM433"}, {15, "FM446"}, {16, "FM443"}, {17, "FM455"}, {21, "FM444"},
};

// Enum names: NUL separated blobs, value n = n-th string
static const char S_ONOFF[] PROGMEM = "AUS\0EIN";
static const char S_WTAG[] PROGMEM = "Montag\0Dienstag\0Mittwoch\0Donnerstag\0Freitag\0Samstag\0Sonntag\0t\xC3\xA4glich";
static const char S_HSYS[] PROGMEM = "kein Heizsystem\0Heizk\xC3\xB6rper\0Konvektor\0Fu\xC3\x9F" "boden\0Fu\xC3\x9F" "punkt\0konstant\0Raumregler\0EIB";
static const char S_ABSENK[] PROGMEM = "Abschalt\0Reduziert\0Raumhalt\0Au\xC3\x9F" "enhalt";
static const char S_FOLGE[] PROGMEM = "Automatisch\0Folge";
static const char S_SOLMODE[] PROGMEM = "Aus\0Automatik\0Ein";
static const char S_SOLVERB[] PROGMEM = "Automatisch\0nur Speicher 1\0nur Speicher 2";
static const char S_KFOLGE[] PROGMEM = "1-2-3\0" "2-1-3\0" "3-2-1\0" "1-3-2\0" "2-3-1\0" "3-1-2";

static void pickName(char* out, size_t cap, const char* blob, uint8_t count, uint8_t v, uint8_t base = 0) {
  if (v < base || v - base >= count) { snprintf(out, cap, "Val_%u", (unsigned)v); return; }
  for (uint8_t i = base; i < v; i++) blob += strlen_P(blob) + 1;
  strncpy_P(out, blob, cap - 1);
  out[cap - 1] = '\0';
}

static void flags(char* out, size_t cap, const char* blob, uint8_t nbits, uint8_t v) {
  out[0] = '\0';
  size_t n = 0;
  for (uint8_t i = 0; i < nbits; i++) {
    size_t l = strlen_P(blob);
    if (v & (1u << i)) {
      if (n && n + 2 < cap) { out[n++] = ','; out[n++] = ' '; }
      size_t c = (n + l < cap) ? l : (cap - 1 - n);
      memcpy_P(out + n, blob, c);
      n += c;
      out[n] = '\0';
    }
    blob += l + 1;
  }
  if (!n) strlcpy(out, "none", cap);
}

// Decodes one field. Returns false for "no value" (sentinel / unknown).
static bool decodeField(const FieldDef& f, const uint8_t* mem, char* out, size_t cap, uint32_t& raw) {
  raw = 0;
  for (uint8_t i = 0; i < f.nb; i++) raw = (raw << 8) | mem[f.idx + i];
  uint8_t b = (uint8_t)raw;
  switch (f.type) {
    case T_U8: case T_TEMP: snprintf(out, cap, "%u", (unsigned)b); return true;
    case T_HEX: snprintf(out, cap, "0x%02x", b); return true;
    case T_RAUM:
      if (b == 110) return false;           // 55 degrees = not available
      snprintf(out, cap, "%.1f", b / 2.0); return true;
    case T_AUSSEN: snprintf(out, cap, "%d", (int)(int8_t)b); return true;
    case T_SOLT:
      if (b == 110) return false;
      snprintf(out, cap, "%u", (unsigned)b); return true;
    case T_COLL: snprintf(out, cap, "%.1f", (int16_t)(uint16_t)raw / 10.0); return true;
    case T_HOURS: snprintf(out, cap, "%.2f", raw / 60.0); return true;
    case T_UINT: snprintf(out, cap, "%lu", (unsigned long)raw); return true;
    case T_SLOT:
      for (uint8_t i = 0; i < sizeof(SLOTS) / sizeof(SLOTS[0]); i++) {
        if (pgm_read_byte(&SLOTS[i].code) == b) { strncpy_P(out, SLOTS[i].name, cap - 1); out[cap - 1] = '\0'; return true; }
      }
      return false;
    case T_HKMODE:
      strlcpy(out, b == 0 ? "AUS" : b == 1 ? "EIN" : b == 2 ? "AUT" : "ERR", cap); return true;
    case T_KESSEL: flags(out, cap, S_KES, 8, b); return true;
    case T_BRENNER: flags(out, cap, S_BRE, 8, b); return true;
    case T_HKS1: flags(out, cap, S_HK1, 8, b); return true;
    case T_HKS2: flags(out, cap, S_HK2, 8, b); return true;
    case T_WWS1: flags(out, cap, S_WW1, 8, b); return true;
    case T_WWS2: flags(out, cap, S_WW2, 8, b); return true;
    case T_SBW1: flags(out, cap, S_SB1, 4, b); return true;
    case T_SBW2: flags(out, cap, S_SB2, 8, b); return true;
    case T_SBW3: flags(out, cap, S_SB3, 5, b); return true;
    case T_ONOFF: pickName(out, cap, S_ONOFF, 2, b); return true;
    case T_WTAG: pickName(out, cap, S_WTAG, 8, b); return true;
    case T_HSYS: pickName(out, cap, S_HSYS, 8, b); return true;
    case T_ABSENK: pickName(out, cap, S_ABSENK, 4, b); return true;
    case T_FOLGE: pickName(out, cap, S_FOLGE, 2, b); return true;
    case T_SOLMODE: pickName(out, cap, S_SOLMODE, 3, b); return true;
    case T_SOLVERB: pickName(out, cap, S_SOLVERB, 3, b); return true;
    case T_KFOLGE: pickName(out, cap, S_KFOLGE, 6, b, 1); return true;   // 1..6
    case T_HEKT: snprintf(out, cap, "%u", (unsigned)(((raw >> 8) & 0xFF) * 100 + (raw & 0xFF))); return true;  // kW
    case T_ABGAS: snprintf(out, cap, "%u", (unsigned)b * 5); return true;     // 5 degree steps
    case T_PCT10: snprintf(out, cap, "%u", (unsigned)b * 10); return true;    // 10 % steps
    case T_SOLST:
      if (b == 0) return false;
      switch (b) {
        case 1: strlcpy(out, "Stillstand", cap); break;
        case 2: strlcpy(out, "Low Flow", cap); break;
        case 3: strlcpy(out, "High Flow", cap); break;
        case 4: strlcpy(out, "HAND ein", cap); break;
        case 5: strlcpy(out, "Umschalt-Check", cap); break;
        default: snprintf(out, cap, "Val_%u", (unsigned)b);
      }
      return true;
  }
  return false;
}

// ---- runtime state ------------------------------------------------------------
struct Mon {
  uint8_t datalen, nf;
  const FieldDef* fields;
  char name[17];
  uint8_t* mem;
  uint8_t* known;   // bitmap of received bytes
  uint32_t* last;   // last published raw value per field
  uint8_t* sent;    // 1 = published since the last (re)announce
};

static DecoderConfig C;
static Mon* mons[NMON];
static char haStatus[64] = "";

static bool pub(const char* t, const char* p, bool r) { return C.publish && C.publish(t, p, r); }

static void jesc(char* dst, size_t cap, const char* s) {
  size_t n = 0;
  for (; *s && n + 1 < cap; s++) if (*s != '"' && *s != '\\' && (uint8_t)*s >= 0x20) dst[n++] = *s;
  dst[n] = '\0';
}

// Publishes <ha>/<comp>/logamatic_<chip>/<obj>/config  (uid = unique id suffix)
static bool discovery(const char* comp, const char* obj, const char* uid, const char* name,
                      const char* stateTopic, const char* extra) {
  // static: this runs inside loop() with its small stack
  static char json[800], host[40], nm[64], st[170], av[130], t[200];
  jesc(host, sizeof(host), C.hostname);
  jesc(nm, sizeof(nm), name);
  jesc(st, sizeof(st), stateTopic);
  jesc(av, sizeof(av), C.availTopic);
  int n = snprintf(json, sizeof(json),
    "{\"name\":\"%s\",\"uniq_id\":\"logamatic_%06x_%s\",\"stat_t\":\"%s\","
    "\"avty_t\":\"%s\",\"pl_avail\":\"Online, HELLO\",\"pl_not_avail\":\"Offline\","
    "\"dev\":{\"ids\":[\"logamatic_%06x\"],\"name\":\"%s\",\"mf\":\"Buderus\","
    "\"mdl\":\"Logamatic 4000 CAN gateway\",\"sw\":\"%s\",\"cu\":\"http://%s.local/\"}%s}",
    nm, (unsigned)C.chipId, uid, st, av, (unsigned)C.chipId, host, C.version, host, extra ? extra : "");
  if (n <= 0 || n >= (int)sizeof(json)) return true;   // too long: skip, do not retry forever
  snprintf(t, sizeof(t), "%s/%s/logamatic_%06x/%s/config", C.haPrefix, comp, (unsigned)C.chipId, obj);
  return pub(t, json, true);
}

static void deviceEntities() {
  if (!C.ha) return;
  static char x[260], cmd[170], id[8], nm[16];
  for (int i = 0; i < 2; i++) {
    if (C.inEn[i]) {
      snprintf(id, sizeof(id), "in%d", i + 1);
      snprintf(nm, sizeof(nm), "Eingang %d", i + 1);
      discovery("binary_sensor", id, id, nm, C.inTopic[i], ",\"pl_on\":\"1\",\"pl_off\":\"0\"");
    }
    if (C.outEn[i]) {
      snprintf(id, sizeof(id), "out%d", i + 1);
      snprintf(nm, sizeof(nm), "Ausgang %d", i + 1);
      jesc(cmd, sizeof(cmd), C.outCmdTopic[i]);
      snprintf(x, sizeof(x), ",\"cmd_t\":\"%s\",\"pl_on\":\"1\",\"pl_off\":\"0\",\"stat_on\":\"1\",\"stat_off\":\"0\"", cmd);
      discovery("switch", id, id, nm, C.outStateTopic[i], x);
    }
  }
}

static void sensorExtra(const FieldDef& f, char* x, size_t cap) {
  const char* unit = nullptr; const char* dc = nullptr; const char* sc = nullptr;
  switch (f.type) {
    case T_TEMP: case T_RAUM: case T_AUSSEN: case T_SOLT: case T_COLL: case T_ABGAS:
      unit = "\xC2\xB0""C"; dc = "temperature"; sc = "measurement"; break;
    case T_HOURS: unit = "h"; dc = "duration"; sc = "total_increasing"; break;
    case T_U8: sc = "measurement"; break;
    case T_HEKT: unit = "kW"; dc = "power"; sc = "measurement"; break;
    case T_PCT10: unit = "%"; sc = "measurement"; break;
    case T_UINT: if (f.flags & FL_TOTAL) sc = "total_increasing"; break;
  }
  if (f.flags & FL_PCT) unit = "%";
  size_t n = 0;
  x[0] = '\0';
  if (unit) n += snprintf(x + n, cap - n, ",\"unit_of_meas\":\"%s\"", unit);
  if (dc) n += snprintf(x + n, cap - n, ",\"dev_cla\":\"%s\"", dc);
  if (sc) n += snprintf(x + n, cap - n, ",\"stat_cla\":\"%s\"", sc);
  if (f.flags & FL_DIAG) snprintf(x + n, cap - n, ",\"ent_cat\":\"diagnostic\"");
}

static Mon* getMon(uint8_t k) {
  if (mons[k]) return mons[k];
  MonDef d;
  memcpy_P(&d, &MONS[k], sizeof(d));
  size_t kn = (d.datalen + 7) / 8;
  size_t total = sizeof(Mon) + d.datalen + kn + d.nf * sizeof(uint32_t) + d.nf;
  uint8_t* blk = (uint8_t*)calloc(1, total + 3);
  if (!blk) return nullptr;
  Mon* m = (Mon*)blk;
  uint8_t* p = blk + sizeof(Mon);
  m->datalen = d.datalen; m->nf = d.nf; m->fields = d.fields;
  memcpy(m->name, d.name, sizeof(m->name));
  m->mem = p; p += d.datalen;
  m->known = p; p += kn;
  p = (uint8_t*)(((uintptr_t)p + 3) & ~(uintptr_t)3);   // align the uint32 array
  m->last = (uint32_t*)p; p += d.nf * sizeof(uint32_t);
  m->sent = p;
  mons[k] = m;
  return m;
}

static void publishField(Mon* m, uint8_t fi, const FieldDef& f) {
  static char val[256], out[256], topic[200], node[80], x[160], disp[72];   // static: small loop() stack
  uint32_t raw;
  if (!decodeField(f, m->mem, val, sizeof(val), raw)) return;
  if (m->sent[fi] && m->last[fi] == raw) return;
  snprintf(topic, sizeof(topic), "%sdata/%s/%s", C.prefix, m->name, f.name);
  if (!m->sent[fi] && C.ha) {
    snprintf(node, sizeof(node), "%s_%s", m->name, f.name);
    size_t n = 0;
    for (const char* s = m->name; *s && n < 30; s++) disp[n++] = (*s == '_') ? ' ' : *s;
    disp[n++] = ' ';
    for (const char* s = f.name; *s && n < sizeof(disp) - 1; s++) disp[n++] = (*s == '_') ? ' ' : *s;
    disp[n] = '\0';
    sensorExtra(f, x, sizeof(x));
    if (!discovery("sensor", node, node, disp, topic, x)) return;
  }
  strlcpy(out, val, sizeof(out));
  if (strlen(out) > 250) out[250] = '\0';   // Home Assistant limits states to 255 characters
  if (pub(topic, out, true)) {
    m->last[fi] = raw;
    m->sent[fi] = 1;
  }
}

// ---- API ----------------------------------------------------------------------
void decoderInit(const DecoderConfig& c) {
  C = c;
  snprintf(haStatus, sizeof(haStatus), "%s/status", C.haPrefix);
}

const char* decoderHaStatusTopic() { return haStatus; }

void decoderRepublish() {
  for (size_t k = 0; k < NMON; k++) {
    if (mons[k]) memset(mons[k]->sent, 0, mons[k]->nf);
  }
  if (C.decode) deviceEntities();
}

void decoderEach(DecoderValueCb cb, void* ctx) {
  for (size_t k = 0; k < NMON; k++) {
    Mon* m = mons[k];
    if (!m) continue;
    for (uint8_t fi = 0; fi < m->nf; fi++) {
      FieldDef f;
      memcpy_P(&f, &m->fields[fi], sizeof(f));
      bool all = true;
      for (uint8_t p = f.idx; p < f.idx + f.nb; p++) if (!(m->known[p >> 3] & (1u << (p & 7)))) all = false;
      char val[256];
      uint32_t raw;
      if (all && decodeField(f, m->mem, val, sizeof(val), raw)) cb(ctx, m->name, f.name, val);
    }
  }
}

void decoderMqtt(const char* topic, const uint8_t* payload, unsigned int len) {
  if (strcmp(topic, haStatus) == 0 && len >= 6 && memcmp(payload, "online", 6) == 0) decoderRepublish();
}

void decoderFeed(uint32_t id, bool rtr, const uint8_t* d, uint8_t len) {
  if (rtr || len != 8) return;
  uint8_t oid = d[0];
  bool conf = !(id & 0x400);
  size_t k;
  for (k = 0; k < NMON; k++) {
    if (pgm_read_byte(&MONS[k].oid) == oid && pgm_read_byte(&MONS[k].isConf) == (conf ? 1 : 0)) break;
  }
  if (k == NMON) return;
  uint8_t dl = pgm_read_byte(&MONS[k].datalen);
  uint8_t i = d[1];
  if (i >= dl || i + 6 > dl) return;
  Mon* m = getMon(k);
  if (!m) return;
  memcpy(m->mem + i, d + 2, 6);
  for (uint8_t p = i; p < i + 6; p++) m->known[p >> 3] |= (1u << (p & 7));
  for (uint8_t fi = 0; fi < m->nf; fi++) {
    FieldDef f;
    memcpy_P(&f, &m->fields[fi], sizeof(f));
    uint8_t last = f.idx + f.nb - 1;
    if (last < i || f.idx > i + 5) continue;            // not touched by this block
    bool all = true;
    for (uint8_t p = f.idx; p <= last; p++) if (!(m->known[p >> 3] & (1u << (p & 7)))) all = false;
    if (all && C.decode) publishField(m, fi, f);
  }
}
