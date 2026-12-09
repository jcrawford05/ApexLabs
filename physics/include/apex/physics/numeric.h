// Small numeric helpers that reproduce Python's behaviour exactly.
//
// The C++ port must match the Python reference to a relative 1e-9 (golden
// parity, integration plan section 5.1), so the few places where Python's
// arithmetic differs from the obvious C++ are copied here:
//   * sum() of floats uses Neumaier compensated summation (Python 3.12+);
//   * % on floats takes the sign of the divisor;
//   * round() rounds halves to even.
#pragma once

#include <cmath>
#include <vector>

namespace apex::physics {

// Python's sum() over floats (CPython 3.12 Neumaier summation).
class PySum {
public:
    void Add(double x) {
        const double t = total_ + x;
        if (std::fabs(total_) >= std::fabs(x)) {
            c_ += (total_ - t) + x;
        } else {
            c_ += (x - t) + total_;
        }
        total_ = t;
    }
    double Result() const {
        if (c_ != 0.0 && std::isfinite(c_)) return total_ + c_;
        return total_;
    }

private:
    double total_ = 0.0;
    double c_ = 0.0;
};

inline double PySumOf(const std::vector<double>& values) {
    PySum s;
    for (double v : values) s.Add(v);
    return s.Result();
}

// Python's float modulo: the result has the sign of the divisor.
inline double PyMod(double a, double b) {
    double mod = std::fmod(a, b);
    if (mod != 0.0) {
        if ((b < 0.0) != (mod < 0.0)) mod += b;
    } else {
        mod = std::copysign(0.0, b);
    }
    return mod;
}

// Python's integer modulo (always non-negative for a positive divisor).
inline long long PyIMod(long long a, long long b) {
    long long m = a % b;
    if (m != 0 && ((m < 0) != (b < 0))) m += b;
    return m;
}

// Python's math.hypot(x, y). CPython computes it with its own extended
// precision algorithm (vector_norm in Modules/mathmodule.c), which can differ
// from the C library's hypot in the last bit; the outline resampling sums
// thousands of these, so the port copies it.
inline double PyHypot(double x, double y) {
    x = std::fabs(x);
    y = std::fabs(y);
    if (std::isinf(x) || std::isinf(y)) return HUGE_VAL;
    if (std::isnan(x) || std::isnan(y)) return std::nan("");
    const double max = x > y ? x : y;
    if (max == 0.0) return max;
    int max_e = 0;
    std::frexp(max, &max_e);
    if (max_e < -1023) {
        // Subnormal: scale up first, as CPython does.
        return PyHypot(x / 2.2250738585072014e-308, y / 2.2250738585072014e-308) *
            2.2250738585072014e-308;
    }
    const double scale = std::ldexp(1.0, -max_e);
    double csum = 1.0, frac1 = 0.0, frac2 = 0.0;
    auto add_square = [&](double v) {
        v *= scale;
        const double hi = v * v;
        const double lo = std::fma(v, v, -hi);  // exact product (dl_mul)
        const double s = csum + hi;              // dl_fast_sum(csum, hi)
        const double s_lo = (csum - s) + hi;
        csum = s;
        frac1 += lo;
        frac2 += s_lo;
    };
    add_square(x);
    add_square(y);
    double h = std::sqrt(csum - 1.0 + (frac1 + frac2));
    {
        const double hi = -h * h;
        const double lo = std::fma(-h, h, -hi);
        const double s = csum + hi;
        const double s_lo = (csum - s) + hi;
        csum = s;
        frac1 += lo;
        frac2 += s_lo;
    }
    const double r = csum - 1.0 + (frac1 + frac2);
    h += r / (2.0 * h);
    return h / scale;
}

// Python's round() to an integer: halves go to the even neighbour.
inline long long PyRound(double x) {
    return static_cast<long long>(std::nearbyint(x));
}

}  // namespace apex::physics
