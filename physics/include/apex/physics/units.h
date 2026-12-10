// Physical constants and unit conversions (port of apexphys/units.py).
//
// The model works in SI. This is the only header where psi, km/h, knots,
// degrees Celsius, rpm, degrees, millimetres, kilowatts or percent appear.
// Each conversion keeps the Python operation order so results match exactly.
#pragma once

namespace apex::physics::units {

inline constexpr double kPi = 3.141592653589793;
inline constexpr double kG = 9.80665;  // m/s^2
inline constexpr double kPaPerPsi = 6894.757;
inline constexpr double kMsPerKnot = 1852.0 / 3600.0;
inline constexpr double kKelvinOffset = 273.15;
inline constexpr double kStandardSeaLevelPressurePa = 101325.0;
// CPython's math.radians / math.degrees multiply by these.
inline constexpr double kDegToRad = kPi / 180.0;
inline constexpr double kRadToDeg = 180.0 / kPi;

inline double PsiToPa(double psi) { return psi * kPaPerPsi; }
inline double PaToPsi(double pa) { return pa / kPaPerPsi; }
inline double GaugeToAbs(double gauge_pa, double atm_pa) { return gauge_pa + atm_pa; }
inline double AbsToGauge(double abs_pa, double atm_pa) { return abs_pa - atm_pa; }
inline double KmhToMs(double kmh) { return kmh / 3.6; }
inline double MsToKmh(double ms) { return ms * 3.6; }
inline double KnotsToMs(double knots) { return knots * kMsPerKnot; }
inline double MsToKnots(double ms) { return ms / kMsPerKnot; }
inline double CToK(double c) { return c + kKelvinOffset; }
inline double KToC(double k) { return k - kKelvinOffset; }
inline double DegToRad(double deg) { return deg * kDegToRad; }
inline double RadToDeg(double rad) { return rad * kRadToDeg; }
inline double RpmToRadS(double rpm) { return rpm * 2.0 * kPi / 60.0; }
inline double RadSToRpm(double rad_s) { return rad_s * 60.0 / (2.0 * kPi); }
inline double MmToM(double mm) { return mm / 1000.0; }
inline double MToMm(double m) { return m * 1000.0; }
inline double KwToW(double kw) { return kw * 1000.0; }
inline double WToKw(double w) { return w / 1000.0; }
inline double PctToFrac(double pct) { return pct / 100.0; }
inline double FracToPct(double frac) { return frac * 100.0; }

}  // namespace apex::physics::units
