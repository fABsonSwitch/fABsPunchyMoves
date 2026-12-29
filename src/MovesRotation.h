#pragma once

#include "MovesBundle.h"
#include <algorithm>
#include <numbers>

namespace punchy_moves::rotation {
// Public rotations are XYZ components in degrees. Compose in ZYX order.
struct Q { double w{1.}, x{}, y{}, z{}; };
inline Q multiply(Q a, Q b) {
    return {a.w*b.w - a.x*b.x - a.y*b.y - a.z*b.z, a.w*b.x + a.x*b.w + a.y*b.z - a.z*b.y,
            a.w*b.y - a.x*b.z + a.y*b.w + a.z*b.x, a.w*b.z + a.x*b.y - a.y*b.x + a.z*b.w};
}
inline Q inverse(Q q) { return {q.w,-q.x,-q.y,-q.z}; }
inline double dot(Q a, Q b) { return a.w*b.w + a.x*b.x + a.y*b.y + a.z*b.z; }
inline Q normalize(Q q) {
    auto n = std::sqrt(dot(q,q));
    return n > 1.e-12 ? Q{q.w/n,q.x/n,q.y/n,q.z/n} : Q{};
}
inline Q quat(Vector const& e) {
    constexpr double toHalf = std::numbers::pi / 360.;
    double x=e[0]*toHalf, y=e[1]*toHalf, z=e[2]*toHalf;
    return multiply(multiply({std::cos(z),0,0,std::sin(z)}, {std::cos(y),0,std::sin(y),0}),
                    {std::cos(x),std::sin(x),0,0});
}
inline Vector angles(Q q) {
    constexpr double toDeg = 180./std::numbers::pi;
    q = normalize(q);
    double y = std::clamp(2.*(q.w*q.y - q.z*q.x), -1., 1.);
    if (std::abs(y) > 1.-1.e-12)
        return {0., std::copysign(90.,y), 2.*std::atan2(q.z,q.w)*toDeg};
    return {std::atan2(2.*(q.w*q.x + q.y*q.z),1.-2.*(q.x*q.x + q.y*q.y))*toDeg,
            std::asin(y)*toDeg,
            std::atan2(2.*(q.w*q.z + q.x*q.y),1.-2.*(q.y*q.y + q.z*q.z))*toDeg};
}
inline Vector transform(Q q, Vector const& point) {
    auto v = multiply(multiply(q, {0.,point[0],point[1],point[2]}), inverse(q));
    return {v.x,v.y,v.z};
}
inline Q slerp(Q a, Q b, double t) {
    double d = dot(a,b);
    if (d < 0.) { d = -d; b = {-b.w,-b.x,-b.y,-b.z}; }
    double x=1.-t, y=t;
    if (d < .999999) {
        auto theta=std::acos(d), factor=1./std::sin(theta);
        x=std::sin(x*theta)*factor;
        y=std::sin(y*theta)*factor;
    }
    return normalize({x*a.w+y*b.w,x*a.x+y*b.x,x*a.y+y*b.y,x*a.z+y*b.z});
}
inline Vector mix(Vector const& a, Vector const& b, double t) {
    if (t<=0. || a==b) return a;
    if (t>=1.) return b;
    return angles(slerp(quat(a),quat(b),t));
}
} // namespace punchy_moves::rotation
