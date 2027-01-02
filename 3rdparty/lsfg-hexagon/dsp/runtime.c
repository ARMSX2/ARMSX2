// SPDX-License-Identifier: GPL-3.0-or-later
// A division some compilers call and the DSP's process is not known to provide, through the one it does: a float quotient
// rounded from the double one is the correctly rounded float quotient.
double __hexagon_divdf3(double a, double b);
float __hexagon_divsf3(float a, float b) { return (float)__hexagon_divdf3(a, b); }
