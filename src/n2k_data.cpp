// NMEA2000 data decoding (MIT licence, CaseoDashboard). See n2k_data.h.

#include "n2k_data.h"
#include <N2kTypes.h>
#include <N2kMessages.h>
#include <math.h>


// ---- N2K smoothing implementation ----
namespace N2K {
  // Runtime-configurable smoothing factors (exponential moving averages)
  // Defaults match the original hard-coded values.
  float A_HDG = 0.20f;
  float A_SPD = 0.05f;
  float A_WIND = 0.05f;
  float A_RDR = 0.25f;

  void setSmoothingFactors(float aHdg, float aSpd, float aWind, float aRdr) {
    A_HDG  = aHdg;
    A_SPD  = aSpd;
    A_WIND = aWind;
    A_RDR  = aRdr;
  }
}

namespace {

tNMEA2000* gBus = nullptr;

// Runtime-configurable timeout (defaults to compile-time TIMEOUT_MS)
uint32_t gTimeoutMs = N2K::TIMEOUT_MS;

// If true, prefer calculated true wind (TWA/TWS) derived from AWA/AWS + STW (fallback SOG).
static bool gUseCalculatedTrueWind = false;


// ---------------- Helpers -----------------------------------------------------
inline bool finiteF(float v){ return isfinite(v); }
inline bool finiteD(double v){ return isfinite(v); }
inline float wrap360(float d){ if(!finiteF(d)) return d; while(d<0)d+=360; while(d>=360)d-=360; return d; }
inline bool fresh(uint32_t tlast, uint32_t now, uint32_t to){ return tlast && (uint32_t)(now - tlast) <= to; }

static const double MS_TO_KNOTS_D = 1.9438444924406046;
static const double M_TO_NM_D      = 1.0/1852.0;


// EMA for angles via sin/cos
struct AngleEMA {
  bool  init=false;
  float s=0.0f, c=0.0f;
  void reset(){ init=false; s=0; c=0; }
  void update(float deg, float a){
    if(!finiteF(deg)) return;
    float r=deg*(float)DEG_TO_RAD, sn=sinf(r), cs=cosf(r);
    if(!init){ s=sn; c=cs; init=true; } else { s+=a*(sn-s); c+=a*(cs-c); }
  }
  float valueDeg() const {
    if(!init) return NAN;
    float ang = atan2f(s,c)*(float)RAD_TO_DEG;
    if(ang<0) ang += 360.0f;
    return ang;
  }
};

// ---------------- State (EMA + sticky last-good + timestamps) -----------------
AngleEMA hdgTrueE, hdgMagE, cogE, awaE, twaE, btwE, trkE;
float sogE=NAN, stwE=NAN, awsE=NAN, twsE=NAN, rdrE=NAN, dtwE=NAN, xtcE=NAN;

float hdgTrueS=NAN, hdgMagS=NAN, cogS=NAN, sogS=NAN, stwS=NAN;
float awsS=NAN, awaS=NAN, twsS=NAN, twaS=NAN;

// Calculated-true-wind state (derived), separate from PGN true wind.
AngleEMA twaCalcE;
float    twsCalcE=NAN;
float    twsCalcS=NAN, twaCalcS=NAN;
uint32_t tTWS_CALC=0, tTWA_CALC=0;

float rdrS=NAN, dtwS=NAN, btwS=NAN, trkS=NAN, xtcS=NAN;
float magS=NAN, depthS=NAN, latS=NAN, lonS=NAN;

uint32_t tHDG_ANY=0, tHDG_TRUE=0, tHDG_MAG=0, tCOG=0, tSOG=0, tSTW=0, tAWS=0, tAWA=0, tTWS=0, tTWA=0, tRDR=0;
uint32_t tMAG=0, tDEP=0, tLAT=0, tLON=0;
uint32_t tDTW=0, tBTW=0, tTRK=0, tXTC=0, tETW=0;

// ETW (estimated time to waypoint, time-to-go)
int16_t etwDaysVal=0;
int8_t  etwHoursVal=0;
int8_t  etwMinutesVal=0;
bool    etwValid=false;


uint32_t tLastPrint=0;

// Smoothing factors are defined in the N2K namespace above.

// Select boat speed for true-wind calculation: prefer STW, fall back to SOG
// when STW is missing/invalid or stuck at 0 while SOG indicates movement.
static bool pickBoatSpeedKn(const uint32_t now, float &boatKn){
  const bool haveSTW = fresh(tSTW, now, gTimeoutMs) && finiteF(stwS);
  const bool haveSOG = fresh(tSOG, now, gTimeoutMs) && finiteF(sogS);

  if (!haveSTW && !haveSOG) return false;

  float stw = haveSTW ? stwS : NAN;
  float sog = haveSOG ? sogS : NAN;

  // Basic sanity
  if (haveSTW && stw < 0) stw = NAN;
  if (haveSOG && sog < 0) sog = NAN;

  // If STW is non-finite, negative, or "stuck" near zero while SOG shows movement,
  // treat STW as unreliable.
  bool stwOk = finiteF(stw);
  if (stwOk && stw <= 0.05f && finiteF(sog) && sog > 0.5f) stwOk = false;

  if (stwOk) {
    boatKn = stw;
    return true;
  }

  if (finiteF(sog)) {
    boatKn = sog;
    return true;
  }

  return false;
}

// Update derived TWA/TWS from apparent wind and boat speed.
// Uses AWA/AWS (kn, deg) and boat speed (kn). Stores TWA as 0..360 degrees.
static void updateCalculatedTrueWind(const uint32_t now){
  if (!fresh(tAWA, now, gTimeoutMs) || !fresh(tAWS, now, gTimeoutMs)) return;
  if (!finiteF(awaS) || !finiteF(awsS)) return;

  float boatKn;
  if (!pickBoatSpeedKn(now, boatKn)) return;
  if (!finiteF(boatKn)) return;

  // Vector math in boat frame using "wind-from" convention:
  // trueWindFrom = apparentWindFrom - boatSpeedForward.
  const float awaRad = awaS * (float)DEG_TO_RAD;
  const float x = awsS * cosf(awaRad) - boatKn;   // forward component
  const float y = awsS * sinf(awaRad);            // starboard component

  const float tws = sqrtf(x*x + y*y);
  if (finiteF(tws)) {
    if (isnan(twsCalcE)) twsCalcE = tws; else twsCalcE += N2K::A_WIND * (tws - twsCalcE);
    if (finiteF(twsCalcE)) { twsCalcS = twsCalcE; tTWS_CALC = now; }
  }

  float twa = atan2f(y, x) * (float)RAD_TO_DEG;
  if (twa < 0) twa += 360.0f;
  twa = wrap360(twa);

  twaCalcE.update(twa, N2K::A_WIND);
  const float cand = twaCalcE.init ? twaCalcE.valueDeg() : twa;
  if (finiteF(cand)) { twaCalcS = cand; tTWA_CALC = now; }
}


// ---------------- PGN list ----------------------------------------------------
const unsigned long RxPGNs[] PROGMEM = {
  127250UL, // Heading
  127258UL, // Magnetic Variation
  129026UL, // COG/SOG Rapid
  128259UL, // STW
  128267UL, // Depth
  130306UL, // Wind
  129025UL, // Position Rapid
  129029UL, // GNSS
  129283UL, // Cross Track Error
  129284UL, // Navigation info
  127245UL, // Rudder
  0
};

// ---------------- Message handler ---------------------------------------------
void HandleMsg(const tN2kMsg& m){
  const uint32_t now = millis();
  unsigned char SID;

  switch(m.PGN){

    case 127250UL: { // Heading
      double h, dev, var; tN2kHeadingReference ref;
      if (ParseN2kHeading(m, SID, h, dev, var, ref)) {
        // Update magnetic variation if present in this PGN
        if (!N2kIsNA(var) && finiteD(var)) {
          float mv = (float)(var * RAD_TO_DEG);
          if (finiteF(mv)) { magS = mv; tMAG = now; }
        }

        if (!N2kIsNA(h) && finiteD(h)) {
          // Heading value in degrees as transmitted (reference indicated by 'ref')
          const float hdIn = wrap360((float)(h * RAD_TO_DEG));

          // Variation in degrees (positive east). Needed to compute the complementary reference.
          const bool haveVar = fresh(tMAG, now, gTimeoutMs) && finiteF(magS);
          const float varDeg = haveVar ? magS : NAN;

          float hdTrue = NAN;
          float hdMag  = NAN;

          if (ref == N2khr_true) {
            hdTrue = hdIn;
            if (haveVar) hdMag = wrap360(hdTrue - varDeg);
          } else if (ref == N2khr_magnetic) {
            hdMag = hdIn;
            if (haveVar) hdTrue = wrap360(hdMag + varDeg);
          } else {
            // Unknown reference: keep behavior deterministic by updating both with the incoming value.
            // (No variation conversion attempted.)
            hdTrue = hdIn;
            hdMag  = hdIn;
          }

          if (finiteF(hdTrue)) {
            hdgTrueE.update(hdTrue, N2K::A_HDG);
            float cand = hdgTrueE.init ? hdgTrueE.valueDeg() : hdTrue;
            if (finiteF(cand)) { hdgTrueS = cand; tHDG_TRUE = now; tHDG_ANY = now; }
          }

          if (finiteF(hdMag)) {
            hdgMagE.update(hdMag, N2K::A_HDG);
            float cand = hdgMagE.init ? hdgMagE.valueDeg() : hdMag;
            if (finiteF(cand)) { hdgMagS = cand; tHDG_MAG = now; tHDG_ANY = now; }
          }
        }
      }
    } break;

    case 127258UL: { // Magnetic Variation
      tN2kMagneticVariation src; unsigned short age; double var;
      if (ParseN2kMagneticVariation(m, SID, src, age, var)) {
        if (!N2kIsNA(var) && finiteD(var)) {
          float mv = (float)(var * RAD_TO_DEG);
          if (finiteF(mv)) { magS = mv; tMAG = now; }
        }
      }
    } break;

    case 129026UL: { // COG/SOG Rapid
      tN2kHeadingReference ref; double cr, sm;
      if (ParseN2kCOGSOGRapid(m, SID, ref, cr, sm)) {
        if (!N2kIsNA(cr) && finiteD(cr)) {
          float cd = wrap360((float)(cr * RAD_TO_DEG));
          cogE.update(cd, N2K::A_SPD);
          float cand = cogE.init ? cogE.valueDeg() : cd;
          if (finiteF(cand)) { cogS = cand; tCOG = now; }
        }
        if (!N2kIsNA(sm) && finiteD(sm)) {
          float sog = (float)(sm * MS_TO_KNOTS_D);
          if (isnan(sogE)) sogE = sog; else sogE += N2K::A_SPD * (sog - sogE);
          if (finiteF(sogE)) { sogS = sogE; tSOG = now; }
          updateCalculatedTrueWind(now);
        }
      }
    } break;

    case 128259UL: { // STW
      double wmps, gmps; tN2kSpeedWaterReferenceType rt;
      if (ParseN2kBoatSpeed(m, SID, wmps, gmps, rt)) {
        if (!N2kIsNA(wmps) && finiteD(wmps)) {
          float stw = (float)(wmps * MS_TO_KNOTS_D);
          if (isnan(stwE)) stwE = stw; else stwE += N2K::A_SPD * (stw - stwE);
          if (finiteF(stwE)) { stwS = stwE; tSTW = now; }
          updateCalculatedTrueWind(now);
        }
      }
    } break;

    case 128267UL: { // Depth
      double d, off;
      if (ParseN2kWaterDepth(m, SID, d, off)) {
        if (!N2kIsNA(d) && finiteD(d)) {
          float dp = (float)d;
          if (finiteF(dp)) { depthS = dp; tDEP = now; }
        }
      }
    } break;

    case 130306UL: { // Wind
      double ws, wa; tN2kWindReference wr;
      if (ParseN2kWindSpeed(m, SID, ws, wa, wr)) {
        if (wr == N2kWind_Apparent) {
          if (!N2kIsNA(ws) && finiteD(ws)) {
            float sp = (float)(ws * MS_TO_KNOTS_D);
            if (isnan(awsE)) awsE = sp; else awsE += N2K::A_WIND * (sp - awsE);
            if (finiteF(awsE)) { awsS = awsE; tAWS = now; }
            updateCalculatedTrueWind(now);
          }
          if (!N2kIsNA(wa) && finiteD(wa)) {
            float an = wrap360((float)(wa * RAD_TO_DEG));
            awaE.update(an, N2K::A_WIND);
            float cand = awaE.init ? awaE.valueDeg() : an;
            if (finiteF(cand)) { awaS = cand; tAWA = now; }
            updateCalculatedTrueWind(now);
          }
        } else { // True wind
          if (!N2kIsNA(ws) && finiteD(ws)) {
            float sp = (float)(ws * MS_TO_KNOTS_D);
            if (isnan(twsE)) twsE = sp; else twsE += N2K::A_WIND * (sp - twsE);
            if (finiteF(twsE)) { twsS = twsE; tTWS = now; }
          }
          if (!N2kIsNA(wa) && finiteD(wa)) {
            float an = wrap360((float)(wa * RAD_TO_DEG));
            twaE.update(an, N2K::A_WIND);
            float cand = twaE.init ? twaE.valueDeg() : an;
            if (finiteF(cand)) { twaS = cand; tTWA = now; }
          }
        }
      }
    } break;

    case 129025UL: { // Position Rapid
      double la, lo;
      if (ParseN2kPositionRapid(m, la, lo)) {
        if (!N2kIsNA(la) && finiteD(la)) { latS = (double)la; tLAT = now; }
        if (!N2kIsNA(lo) && finiteD(lo)) { lonS = (double)lo; tLON = now; }
      }
    } break;

    case 129029UL: { // GNSS
      uint16_t days; double sec; tN2kGNSStype gt, rst; tN2kGNSSmethod gm; unsigned char ns, nrs;
      double hdop, pdop, geo; uint16_t rsid; double la, lo, al, age;
      if (ParseN2kGNSS(m, SID, days, sec, la, lo, al, gt, gm, ns, hdop, pdop, geo, nrs, rst, rsid, age)) {
        if (!N2kIsNA(la) && finiteD(la)) { latS = (double)la; tLAT = now; }
        if (!N2kIsNA(lo) && finiteD(lo)) { lonS = (double)lo; tLON = now; }
      }
    } break;


    case 129283UL: { // Cross Track Error
      tN2kXTEMode mode;
      bool        navTerminated;
      double      xte_m;
      if (ParseN2kXTE(m, SID, mode, navTerminated, xte_m)) {
        if (!N2kIsNA(xte_m) && finiteD(xte_m)) {
          float xte_nm = (float)(xte_m * M_TO_NM_D);
          if (finiteF(xte_nm)) {
            if (isnan(xtcE)) xtcE = xte_nm; else xtcE += N2K::A_SPD * (xte_nm - xtcE);
            if (finiteF(xtcE)) { xtcS = xtcE; tXTC = now; }
          }
        }
      }
    } break;

    case 129284UL: { // Navigation info
      double dist_m;
      tN2kHeadingReference        brgRef;
      bool                        perpCrossed, arrivalCircle;
      tN2kDistanceCalculationType calcType;
      double etaTime;
      int16_t etaDate;
      double brgOrig, brgPos;
      uint32_t wpOrig, wpDest;
      double destLat, destLon;
      double closing_ms;

      if (ParseN2kNavigationInfo(m, SID, dist_m, brgRef,
                                 perpCrossed, arrivalCircle, calcType,
                                 etaTime, etaDate,
                                 brgOrig, brgPos,
                                 wpOrig, wpDest,
                                 destLat, destLon,
                                 closing_ms)) {

        // Distance to waypoint (nm), smoothed
        if (!N2kIsNA(dist_m) && finiteD(dist_m)) {
          float dtwNm = (float)(dist_m * M_TO_NM_D);
          if (finiteF(dtwNm)) {
            if (isnan(dtwE)) dtwE = dtwNm; else dtwE += N2K::A_SPD * (dtwNm - dtwE);
            if (finiteF(dtwE)) { dtwS = dtwE; tDTW = now; }
          }
        }

        // Bearing from current position to destination waypoint (deg), smoothed as angle
        if (!N2kIsNA(brgPos) && finiteD(brgPos)) {
          float brgDeg = wrap360((float)(brgPos * RAD_TO_DEG));
          btwE.update(brgDeg, N2K::A_HDG);
          float cand = btwE.init ? btwE.valueDeg() : brgDeg;
          if (finiteF(cand)) { btwS = cand; tBTW = now; }
        }

        // Bearing from origin to destination waypoint (deg), i.e. route-leg/pre_track bearing (PGN 129284 field 9).
        // Smoothed as an angle for stable UI display.
        if (!N2kIsNA(brgOrig) && finiteD(brgOrig)) {
          float trkDeg = wrap360((float)(brgOrig * RAD_TO_DEG));
          trkE.update(trkDeg, N2K::A_HDG);
          float cand = trkE.init ? trkE.valueDeg() : trkDeg;
          if (finiteF(cand)) { trkS = cand; tTRK = now; }
        }

                // Estimated time to waypoint (time-to-go)
                // Prefer closing velocity from PGN 129284; fall back to speed-based estimate.
                bool   gotETW = false;
                double secToGo  = N2kDoubleNA;

                // Pick distance in meters (prefer current message, else last known DTW)
                double dist_m_etw = dist_m;
                if (N2kIsNA(dist_m_etw) && fresh(tDTW, now, gTimeoutMs) && finiteF(dtwS)) {
                  dist_m_etw = (double)dtwS / M_TO_NM_D; // nm -> m
                }

                // Pick bearing-to-waypoint in radians (prefer current message, else last known BTW)
                double brg_wp_rad = brgPos;
                if (N2kIsNA(brg_wp_rad) && fresh(tBTW, now, gTimeoutMs) && finiteF(btwS)) {
                  brg_wp_rad = (double)btwS * (double)DEG_TO_RAD;
                }

                // Tier 1: distance / closing velocity (best if available)
                if (!N2kIsNA(dist_m_etw) && !N2kIsNA(closing_ms) &&
                    finiteD(dist_m_etw) && finiteD(closing_ms) &&
                    fabs(closing_ms) > 0.01) {

                  secToGo  = dist_m_etw / fabs(closing_ms);
                  gotETW   = (secToGo >= 0.0);
                }

                // Tier 2: speed-based estimate (SOG preferred, STW fallback). If we also have COG and
                // bearing-to-waypoint, use VMG along the pre_track line.
                if (!gotETW &&
                    !N2kIsNA(dist_m_etw) && finiteD(dist_m_etw)) {

                  float spdKn = NAN;

                  if (fresh(tSOG, now, gTimeoutMs) && finiteF(sogS) && sogS > 0.2f) {
                    spdKn = sogS;
                  } else if (fresh(tSTW, now, gTimeoutMs) && finiteF(stwS) && stwS > 0.2f) {
                    spdKn = stwS;
                  }

                  if (finiteF(spdKn)) {
                    double spd_ms = (double)spdKn / MS_TO_KNOTS_D; // kn -> m/s

                    if (fresh(tCOG, now, gTimeoutMs) && finiteF(cogS) &&
                        !N2kIsNA(brg_wp_rad) && finiteD(brg_wp_rad)) {

                      double d = (double)cogS * (double)DEG_TO_RAD - brg_wp_rad;

                      while (d >  PI) d -= 2.0 * PI;
                      while (d < -PI) d += 2.0 * PI;

                      const double vmg_ms = spd_ms * cos(d);

                      // If VMG is reasonable and positive, use it; otherwise fall back to speed magnitude.
                      if (vmg_ms > 0.05) spd_ms = vmg_ms;
                    }

                    if (spd_ms > 0.05) {
                      secToGo = dist_m_etw / spd_ms;
                      gotETW  = (secToGo >= 0.0);
                    }
                  }
                }

                if (gotETW) {
                  uint32_t whole = (uint32_t)(secToGo + 0.5); // round to nearest second

                  int32_t  days = whole / 86400UL;
                  uint32_t rem  = whole % 86400UL;
                  int32_t  hrs  = rem / 3600UL;
                  uint32_t rem2 = rem % 3600UL;
                  int32_t  mins = rem2 / 60UL;

                  etwDaysVal    = (int16_t)days;
                  etwHoursVal   = (int8_t)hrs;
                  etwMinutesVal = (int8_t)mins;
                  etwValid      = true;
                  tETW          = now;
                } else {
                  // Don't clear a previously valid ETW on a single bad frame; let it go stale naturally.
                  if (!fresh(tETW, now, gTimeoutMs)) etwValid = false;
                }

      }
    } break;

case 127245UL: { // Rudder
      unsigned char inst; tN2kRudderDirectionOrder ord; double ao, pos;
      if (ParseN2kRudder(m, pos, inst, ord, ao)) {
        float rd = NAN;
        if (!N2kIsNA(pos) && finiteD(pos)) rd = (float)(pos * RAD_TO_DEG);
        else if (!N2kIsNA(ao) && finiteD(ao)) rd = (float)(ao * RAD_TO_DEG);
        if (finiteF(rd)) {
          if (isnan(rdrE)) rdrE = rd; else rdrE += N2K::A_RDR * (rd - rdrE);
          if (finiteF(rdrE)) { rdrS = rdrE; tRDR = now; }
        }
      }
    } break;

    default: break;
  }
}

} // namespace

// ---------------- Public API --------------------------------------------------
namespace N2K {

void begin(tNMEA2000 &bus){
  gBus = &bus;
  bus.SetN2kCANReceiveFrameBufSize(200);
  bus.SetN2kCANMsgBufSize(32);

  bus.SetProductInformation("00000001", 100, "ESP32-S3 N2K (sticky last-good, RT timeout)", "0.9.4", "A");
  bus.SetDeviceInformation(1, 130, 120, 2046, 4);

  bus.SetMode(tNMEA2000::N2km_ListenOnly);
  bus.EnableForward(false);
  bus.ExtendReceiveMessages(RxPGNs);
  bus.SetMsgHandler(HandleMsg);
  bus.Open();
}
void attach(tNMEA2000 &bus){
  gBus = &bus;
  bus.ExtendReceiveMessages(RxPGNs);
  bus.SetMsgHandler(HandleMsg);
}

void process(tNMEA2000 &bus){ bus.ParseMessages(); }

// Runtime timeout control
void setTimeoutMs(uint32_t ms){ gTimeoutMs = ms; }
uint32_t getTimeoutMs(){ return gTimeoutMs; }

// True wind source selection
void setUseCalculatedTrueWind(bool enable){ gUseCalculatedTrueWind = enable; }
bool getUseCalculatedTrueWind(){ return gUseCalculatedTrueWind; }

// Single source of truth for freshness
inline bool freshNow(uint32_t t){ return t && (uint32_t)(millis() - t) <= gTimeoutMs; }

// Smoothed getters (sticky last-good while fresh)
float hdgTrueSmoothed(){ return freshNow(tHDG_TRUE) ? hdgTrueS : NAN; }
float hdgMagSmoothed(){ return freshNow(tHDG_MAG) ? hdgMagS : NAN; }
float cogSmoothed(){ return freshNow(tCOG) ? cogS : NAN; }
float sogSmoothed(){ return freshNow(tSOG) ? sogS : NAN; }
float stwSmoothed(){ return freshNow(tSTW) ? stwS : NAN; }
float awsSmoothed(){ return freshNow(tAWS) ? awsS : NAN; }
float awaSmoothed(){ return freshNow(tAWA) ? awaS : NAN; }
float twsSmoothed(){
  if (gUseCalculatedTrueWind && freshNow(tTWS_CALC)) return twsCalcS;
  return freshNow(tTWS) ? twsS : NAN;
}
float twaSmoothed(){
  if (gUseCalculatedTrueWind && freshNow(tTWA_CALC)) return twaCalcS;
  return freshNow(tTWA) ? twaS : NAN;
}
float rdrSmoothed(){ return freshNow(tRDR) ? rdrS : NAN; }

float dtwNmSmoothed(){ return freshNow(tDTW) ? dtwS : NAN; }
float btwSmoothed()  { return freshNow(tBTW) ? btwS  : NAN; }
float xtcNmSmoothed(){ return freshNow(tXTC) ? xtcS : NAN; }

// Essentials (sticky)
float magVar()   { return freshNow(tMAG) ? magS   : NAN; }
float depth()    { return freshNow(tDEP) ? depthS : NAN; }
double latitude() { return freshNow(tLAT) ? latS   : NAN; }
double longitude(){ return freshNow(tLON) ? lonS   : NAN; }

// Estimated time to waypoint (time-to-go)
int16_t etwDays() {
  return (etwValid && freshNow(tETW)) ? etwDaysVal : (int16_t)-1;
}
int8_t etwHours() {
  return (etwValid && freshNow(tETW)) ? etwHoursVal : (int8_t)-1;
}
int8_t etwMinutes() {
  return (etwValid && freshNow(tETW)) ? etwMinutesVal : (int8_t)-1;
}

// Freshness helpers
bool hasFreshHDG(){ return freshNow(tHDG_ANY); }
bool hasFreshCOG(){ return freshNow(tCOG); }
bool hasFreshSOG(){ return freshNow(tSOG); }
bool hasFreshSTW(){ return freshNow(tSTW); }
bool hasFreshAWS(){ return freshNow(tAWS); }
bool hasFreshAWA(){ return freshNow(tAWA); }
bool hasFreshTWS(){
  if (gUseCalculatedTrueWind && freshNow(tTWS_CALC)) return true;
  return freshNow(tTWS);
}
bool hasFreshTWA(){
  if (gUseCalculatedTrueWind && freshNow(tTWA_CALC)) return true;
  return freshNow(tTWA);
}
bool hasFreshDepth(){ return freshNow(tDEP); }
bool hasFreshLatitude(){ return freshNow(tLAT); }
bool hasFreshLongitude(){ return freshNow(tLON); }
bool hasFreshRDR(){ return freshNow(tRDR); }
bool hasFreshMagVar(){ return freshNow(tMAG); }
bool hasFreshDTW(){ return freshNow(tDTW); }
bool hasFreshBTW(){ return freshNow(tBTW); }
bool hasFreshXTC(){ return freshNow(tXTC); }
bool hasFreshETW(){ return etwValid && freshNow(tETW); }
// Compact log
void printEMA(){
  static uint32_t tLast = 0;
  const uint32_t now = millis();
  if ((uint32_t)(now - tLast) < PRINT_INTERVAL_MS) return;
  tLast = now;

  Serial.print(F("N2K timeout(ms): ")); Serial.println(gTimeoutMs);

  Serial.println(F("----- N2K snapshot (sticky last-good) -----"));
  Serial.print(F("hdg true: ")); { float v=hdgTrueSmoothed(); if (finiteF(v)) { Serial.print(v,1); Serial.println(F(" deg")); } else Serial.println(F("NA")); }
  Serial.print(F("hdg mag: "));  { float v=hdgMagSmoothed();  if (finiteF(v)) { Serial.print(v,1); Serial.println(F(" deg")); } else Serial.println(F("NA")); }
  Serial.print(F("mag var: ")); { float v=magVar(); if (finiteF(v)) { Serial.print(v,1); Serial.println(F(" deg")); } else Serial.println(F("NA")); }
  Serial.print(F("cog/sog: ")); { float c=cogSmoothed(), s=sogSmoothed();
    if (finiteF(c)) { Serial.print(c,1); Serial.print(F(" deg, ")); } else { Serial.print(F("NA deg, ")); }
    if (finiteF(s)) { Serial.print(s,2); Serial.println(F(" kn")); } else Serial.println(F("NA kn")); }
  Serial.print(F("stw: ")); { float v=stwSmoothed(); if (finiteF(v)) { Serial.print(v,2); Serial.println(F(" kn")); } else Serial.println(F("NA")); }
  Serial.print(F("aws/awa: ")); { float s=awsSmoothed(), a=awaSmoothed();
    if (finiteF(s)) { Serial.print(s,2); Serial.print(F(" kn, ")); } else { Serial.print(F("NA kn, ")); }
    if (finiteF(a)) { Serial.print(a,1); Serial.println(F(" deg")); } else Serial.println(F("NA deg")); }
  Serial.print(F("tws/twa: ")); { float s=twsSmoothed(), a=twaSmoothed();
    if (finiteF(s)) { Serial.print(s,2); Serial.print(F(" kn, ")); } else { Serial.print(F("NA kn, ")); }
    if (finiteF(a)) { Serial.print(a,1); Serial.println(F(" deg")); } else Serial.println(F("NA deg")); }
  Serial.print(F("depth: ")); { float v=depth(); if (finiteF(v)) { Serial.print(v,2); Serial.println(F(" m")); } else Serial.println(F("NA")); }
  Serial.print(F("position: ")); {
    double la=latitude(), lo=longitude();
    if (finiteF(la)) Serial.print(la,4); else Serial.print(F("NA"));
    Serial.print(F(", "));
    if (finiteF(lo)) Serial.println(lo,4); else Serial.println(F("NA"));
  }
  Serial.print(F("rdr: ")); { float v=rdrSmoothed(); if (finiteF(v)) { Serial.print(v,1); Serial.println(F(" deg")); } else Serial.println(F("NA")); }
  Serial.println();
}

} // namespace N2K