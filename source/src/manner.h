#pragma once
namespace manner {
inline float pace(float distance, float leader) {
    if (distance > 19.f || (leader > 4.3f && distance > 8.f)) return 3.f;
    if (distance > 10.f || (leader > 2.f && distance > 5.f)) return 2.f;
    return 1.f;
}
inline float stopGap(int lane) { return 9.f + 7.5f * lane; }
inline float approach(float distance, bool urgent) {
    if (distance < 14.f) return 3.5f;
    if (distance < 32.f) return 7.f;
    if (distance < 60.f) return 12.f;
    return urgent ? 25.f : 18.f;
}
inline bool turnNeeded(float delta) {
    if (delta<0) delta=-delta;
    return delta>32.f && delta<328.f;
}
inline bool boardHidden(float d, float speed, bool seen) {
    return !seen && (d>40.f || (speed>6.f && d>14.f));
}
inline float escort(float distance,float speed) {
    const float wanted=speed+(distance>55.f?7.f:distance>30.f?3.f:0.f);
    return wanted<7.f?7.f:wanted>30.f?30.f:wanted;
}
}
